#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/diagnostic.h"
#include "tlps/document.h"
#include "tlps/encode.h"
#include "tlps/schema.h"
#include "tlps/value.h"

#include <stdalign.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct SafetyAllocatorState
{
    size_t allocations;
    size_t deallocations;
    size_t outstanding;
} SafetyAllocatorState;

typedef struct CallbackInput
{
    const uint8_t *data;
    size_t length;
    size_t offset;
} CallbackInput;

static void *safety_allocate(void *user_data, size_t size, size_t alignment)
{
    SafetyAllocatorState *state = (SafetyAllocatorState *)user_data;
    void *pointer;

    if (size == 0u || alignment > alignof(max_align_t))
    {
        return NULL;
    }
    pointer = malloc(size);
    if (pointer != NULL)
    {
        ++state->allocations;
        ++state->outstanding;
    }
    return pointer;
}

static void *safety_reallocate(void *user_data,
                               void *pointer,
                               size_t old_size,
                               size_t new_size,
                               size_t alignment)
{
    SafetyAllocatorState *state = (SafetyAllocatorState *)user_data;
    void *replacement;

    (void)old_size;
    if (alignment > alignof(max_align_t))
    {
        return NULL;
    }
    if (new_size == 0u)
    {
        if (pointer != NULL)
        {
            free(pointer);
            ++state->deallocations;
            if (state->outstanding != 0u)
            {
                --state->outstanding;
            }
        }
        return NULL;
    }
    replacement = realloc(pointer, new_size);
    if (replacement != NULL && pointer == NULL)
    {
        ++state->allocations;
        ++state->outstanding;
    }
    return replacement;
}

static void safety_deallocate(void *user_data,
                              void *pointer,
                              size_t size,
                              size_t alignment)
{
    SafetyAllocatorState *state = (SafetyAllocatorState *)user_data;

    (void)size;
    (void)alignment;
    if (pointer != NULL)
    {
        free(pointer);
        ++state->deallocations;
        if (state->outstanding != 0u)
        {
            --state->outstanding;
        }
    }
}

static Tlps_Allocator make_allocator(SafetyAllocatorState *state)
{
    Tlps_Allocator allocator;

    allocator.struct_size = (uint32_t)sizeof(allocator);
    allocator.reserved = 0u;
    allocator.user_data = state;
    allocator.allocate = safety_allocate;
    allocator.reallocate = safety_reallocate;
    allocator.deallocate = safety_deallocate;
    return allocator;
}

static Tlps_Status read_callback(void *user_data,
                                uint8_t *destination,
                                size_t capacity,
                                size_t *out_length,
                                Tlps_Bool *out_end)
{
    CallbackInput *input = (CallbackInput *)user_data;
    size_t remaining;
    size_t amount;

    if (destination == NULL || out_length == NULL || out_end == NULL ||
        capacity == 0u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    remaining = input->length - input->offset;
    amount = remaining < capacity ? remaining : capacity;
    if (amount != 0u)
    {
        memcpy(destination, input->data + input->offset, amount);
        input->offset += amount;
    }
    *out_length = amount;
    *out_end = input->offset == input->length ? TLPS_TRUE : TLPS_FALSE;
    return TLPS_STATUS_OK;
}

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static int test_owned_results_and_lifetimes(void)
{
    SafetyAllocatorState state = {0u, 0u, 0u};
    SafetyAllocatorState alternate_state = {0u, 0u, 0u};
    Tlps_Allocator allocator = make_allocator(&state);
    Tlps_Allocator alternate = make_allocator(&alternate_state);
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Context *released_context;
    Tlps_Document *document = NULL;
    Tlps_Document *released_document;
    const Tlps_Value *value = NULL;
    const Tlps_Value *number = NULL;
    const Tlps_Schema *schema = NULL;
    Tlps_Iterator *iterator = NULL;
    Tlps_EncodedBuffer *encoded = NULL;
    Tlps_EncodedBuffer *released_encoded;
    Tlps_OwnedBuffer copied_number = {0};
    Tlps_ByteView source_view = {0};
    Tlps_ByteView encoded_view = {0};
    Tlps_ValueInfo value_info = {0};
    size_t count = 0u;
    char input[] = "const value = {number: 42, text: \"ok\"};\n";

    CHECK(Tlps_Allocator_Validate(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_Allocator_Validate(&alternate) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    context_options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)input, strlen(input)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    input[0] = 'x';
    CHECK(Tlps_Document_Source(document, &source_view) == TLPS_STATUS_OK);
    CHECK(source_view.length == strlen(input) && source_view.data[0] == 'c');
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"value", 5u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_Field(value,
                           (Tlps_TextView){"number", 6u},
                           &number) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_CopyNumber(number, &copied_number) == TLPS_STATUS_OK);
    CHECK(copied_number.length == 2u && copied_number.data[0] == (uint8_t)'4' &&
          copied_number.data[1] == (uint8_t)'2');
    CHECK(Tlps_Allocator_ReleaseBuffer(&alternate, &copied_number) ==
          TLPS_STATUS_INVALID_HANDLE);
    CHECK(copied_number.data != NULL && copied_number.length == 2u);
    CHECK(Tlps_Allocator_ReleaseBuffer(&allocator, &copied_number) ==
          TLPS_STATUS_OK);
    CHECK(copied_number.data == NULL && copied_number.length == 0u);
    CHECK(Tlps_Value_ChildrenBegin(value, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Schema(document, &schema) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_EncodeOwned(document, &encode_options, &encoded) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_EncodedBuffer_Data(encoded, &encoded_view) == TLPS_STATUS_OK);
    CHECK(encoded_view.length != 0u);
    released_encoded = encoded;
    CHECK(Tlps_EncodedBuffer_Release(encoded) == TLPS_STATUS_OK);
    encoded = NULL;
    CHECK(Tlps_EncodedBuffer_Release(released_encoded) ==
          TLPS_STATUS_INVALID_HANDLE);

    released_document = document;
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    document = NULL;
    CHECK(Tlps_Value_GetInfo(value, &value_info) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Schema_TypeCount(schema, &count) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(count == 0u);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_STALE_VIEW);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    iterator = NULL;
    CHECK(Tlps_Document_Value(released_document,
                              (Tlps_TextView){"value", 5u},
                              &value) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(value == NULL);
    CHECK(Tlps_Document_EncodeOwned(released_document,
                                    &encode_options,
                                    &encoded) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(encoded == NULL);
    CHECK(Tlps_Document_Release(released_document) == TLPS_STATUS_INVALID_HANDLE);
    released_context = context;
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    context = NULL;
    CHECK(Tlps_Context_Release(released_context) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_INVALID_ARGUMENT);
    CHECK(state.outstanding == 0u && state.allocations == state.deallocations);
    CHECK(alternate_state.outstanding == 0u &&
          alternate_state.allocations == alternate_state.deallocations);
    return 0;
}

static int test_callback_copy_and_diagnostics(void)
{
    SafetyAllocatorState state = {0u, 0u, 0u};
    Tlps_Allocator allocator = make_allocator(&state);
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    Tlps_DiagnosticList *released_diagnostics;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo diagnostic_info = {0};
    Tlps_Iterator *diagnostic_iterator = NULL;
    Tlps_ByteView source_view = {0};
    size_t diagnostic_count = 0u;
    char callback_source[] = "const callback = \"ok\";\n";
    CallbackInput callback_input = {
        (const uint8_t *)callback_source,
        sizeof(callback_source) - 1u,
        0u};
    const uint8_t invalid_input[] = {
        'c', 'o', 'n', 's', 't', ' ', 'x', ' ', '=', 0xffu};

    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    context_options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseCallback(context,
                                      read_callback,
                                      &callback_input,
                                      &parse_options,
                                      &document,
                                      NULL) == TLPS_STATUS_OK);
    callback_source[0] = 'x';
    CHECK(Tlps_Document_Source(document, &source_view) == TLPS_STATUS_OK);
    CHECK(source_view.length == sizeof(callback_source) - 1u &&
          source_view.data[0] == 'c');
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    document = NULL;
    CHECK(Tlps_Document_ParseMemory(context,
                                    (Tlps_ByteView){invalid_input,
                                                    sizeof(invalid_input)},
                                    &parse_options,
                                    &document,
                                    &diagnostics) != TLPS_STATUS_OK);
    CHECK(document == NULL && diagnostics != NULL);
    CHECK(Tlps_DiagnosticList_Count(diagnostics, &diagnostic_count) ==
          TLPS_STATUS_OK);
    CHECK(diagnostic_count != 0u);
    CHECK(Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic) ==
          TLPS_STATUS_OK);
    diagnostic_info.struct_size = (uint32_t)sizeof(diagnostic_info);
    CHECK(Tlps_Diagnostic_GetInfo(diagnostic, &diagnostic_info) ==
          TLPS_STATUS_OK);
    CHECK(diagnostic_info.primary_span.start.byte_offset != UINT64_MAX);
    CHECK(Tlps_DiagnosticList_Begin(diagnostics, &diagnostic_iterator) ==
          TLPS_STATUS_OK);
    released_diagnostics = diagnostics;
    CHECK(Tlps_DiagnosticList_Release(diagnostics) == TLPS_STATUS_OK);
    diagnostics = NULL;
    CHECK(Tlps_Diagnostic_GetInfo(diagnostic, &diagnostic_info) ==
          TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Iterator_Next(diagnostic_iterator) == TLPS_STATUS_STALE_VIEW);
    CHECK(Tlps_Iterator_Release(diagnostic_iterator) == TLPS_STATUS_OK);
    diagnostic_iterator = NULL;
    CHECK(Tlps_DiagnosticList_Release(released_diagnostics) ==
          TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_DiagnosticList_Release(diagnostics) == TLPS_STATUS_INVALID_ARGUMENT);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    context = NULL;
    CHECK(state.outstanding == 0u && state.allocations == state.deallocations);
    return 0;
}

int main(void)
{
    CHECK(test_owned_results_and_lifetimes() == 0);
    CHECK(test_callback_copy_and_diagnostics() == 0);
    return 0;
}
