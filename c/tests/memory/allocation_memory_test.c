#include "internal.h"

#include <limits.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct MemoryAllocatorState
{
    size_t calls;
    size_t outstanding;
    size_t fail_after;
} MemoryAllocatorState;

static void *memory_allocate(void *user_data, size_t size, size_t alignment)
{
    MemoryAllocatorState *state = (MemoryAllocatorState *)user_data;
    void *pointer;

    if (state->calls >= state->fail_after || alignment > alignof(max_align_t))
    {
        ++state->calls;
        return NULL;
    }
    ++state->calls;
    pointer = malloc(size);
    if (pointer != NULL)
    {
        ++state->outstanding;
    }
    return pointer;
}

static void *memory_reallocate(void *user_data,
                               void *pointer,
                               size_t old_size,
                               size_t new_size,
                               size_t alignment)
{
    MemoryAllocatorState *state = (MemoryAllocatorState *)user_data;

    (void)old_size;
    if (state->calls >= state->fail_after || alignment > alignof(max_align_t))
    {
        ++state->calls;
        return NULL;
    }
    ++state->calls;
    return realloc(pointer, new_size);
}

static void memory_deallocate(void *user_data,
                              void *pointer,
                              size_t size,
                              size_t alignment)
{
    MemoryAllocatorState *state = (MemoryAllocatorState *)user_data;

    (void)size;
    (void)alignment;
    if (pointer != NULL)
    {
        free(pointer);
        if (state->outstanding != 0u)
        {
            --state->outstanding;
        }
    }
}

static Tlps_Allocator memory_allocator(MemoryAllocatorState *state)
{
    Tlps_Allocator allocator;

    allocator.struct_size = (uint32_t)sizeof(allocator);
    allocator.reserved = 0u;
    allocator.user_data = state;
    allocator.allocate = memory_allocate;
    allocator.reallocate = memory_reallocate;
    allocator.deallocate = memory_deallocate;
    return allocator;
}

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static int test_document_copy(void)
{
    MemoryAllocatorState state = {0u, 0u, SIZE_MAX};
    Tlps_Allocator allocator = memory_allocator(&state);
    Tlps_Limits limits;
    Tlps_Document *document = NULL;
    Tlps_ByteView source;
    uint8_t input[] = {'c', 'o', 'p', 'y'};

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    source.data = input;
    source.length = sizeof(input);
    CHECK(tlps_document_create_storage(&allocator,
                                      &limits,
                                      source,
                                      &document) == TLPS_STATUS_OK);
    input[0] = 'x';
    CHECK(Tlps_Document_Source(document, &source) == TLPS_STATUS_OK);
    CHECK(source.length == sizeof(input));
    CHECK(source.data[0] == 'c');
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(state.outstanding == 0u);
    return 0;
}

static int test_partial_construction(void)
{
    size_t failure_point;

    for (failure_point = 0u; failure_point <= 3u; ++failure_point)
    {
        MemoryAllocatorState state = {0u, 0u, failure_point};
        Tlps_Allocator allocator = memory_allocator(&state);
        Tlps_Limits limits;
        Tlps_Document *document = NULL;
        Tlps_ByteView source = {(const uint8_t *)"source", 6u};
        Tlps_Status status;

        CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
        status = tlps_document_create_storage(&allocator,
                                              &limits,
                                              source,
                                              &document);
        if (failure_point < 3u)
        {
            CHECK(status == TLPS_STATUS_OUT_OF_MEMORY);
            CHECK(document == NULL);
        }
        else
        {
            CHECK(status == TLPS_STATUS_OK);
            CHECK(document != NULL);
            CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
        }
        CHECK(state.outstanding == 0u);
    }
    return 0;
}

static int test_views_and_owned_outputs(void)
{
    MemoryAllocatorState state = {0u, 0u, SIZE_MAX};
    Tlps_Allocator allocator = memory_allocator(&state);
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *value = NULL;
    const Tlps_Value *number_value = NULL;
    const Tlps_Schema *schema = NULL;
    Tlps_EncodedBuffer *encoded = NULL;
    Tlps_ByteView encoded_view = {0};
    Tlps_OwnedBuffer number = {0};
    Tlps_ValueInfo info = {0};
    Tlps_Iterator *iterator = NULL;
    size_t count = 0u;
    const char *source = "const value = {number: 42, text: \"ok\"};\n";

    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"value", 5u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Schema(document, &schema) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_ChildrenBegin(value, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_CopyNumber(value, &number) == TLPS_STATUS_TYPE_MISMATCH);
    CHECK(number.data == NULL && number.length == 0u);
    CHECK(Tlps_Value_Field(value,
                           (Tlps_TextView){"number", 6u},
                           &number_value) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_CopyNumber(number_value, &number) == TLPS_STATUS_OK);
    CHECK(number.length == 2u && number.data[0] == (uint8_t)'4' &&
          number.data[1] == (uint8_t)'2');
    CHECK(Tlps_Allocator_ReleaseBuffer(&allocator, &number) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_EncodeOwned(document, &encode_options, &encoded) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_EncodedBuffer_Data(encoded, &encoded_view) == TLPS_STATUS_OK);
    CHECK(encoded_view.length != 0u);
    CHECK(Tlps_EncodedBuffer_Release(encoded) == TLPS_STATUS_OK);
    encoded = NULL;
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_GetInfo(value, &info) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Schema_TypeCount(schema, &count) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_STALE_VIEW);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    CHECK(state.outstanding == 0u);
    return 0;
}

int main(void)
{
    Tlps_Arena arena;
    void *pointer = NULL;

    CHECK(test_document_copy() == 0);
    CHECK(test_partial_construction() == 0);
    CHECK(test_views_and_owned_outputs() == 0);
    CHECK(tlps_arena_init(&arena, NULL) == TLPS_STATUS_OK);
    CHECK(tlps_arena_alloc(&arena,
                           32u,
                           alignof(max_align_t),
                           &pointer) == TLPS_STATUS_OK);
    CHECK(pointer != NULL);
    CHECK(((uintptr_t)pointer % alignof(max_align_t)) == 0u);
    tlps_dealloc_raw(NULL, NULL, 0u, 0u);
    tlps_arena_destroy(&arena);
    return 0;
}
