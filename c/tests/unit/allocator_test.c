#include "internal.h"

#include <limits.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct TestAllocatorState
{
    size_t allocation_calls;
    size_t deallocation_calls;
    size_t outstanding;
    size_t fail_after;
} TestAllocatorState;

static void *test_allocate(void *user_data, size_t size, size_t alignment)
{
    TestAllocatorState *state = (TestAllocatorState *)user_data;
    void *pointer;

    if (state->allocation_calls >= state->fail_after)
    {
        ++state->allocation_calls;
        return NULL;
    }
    ++state->allocation_calls;
    if (alignment > alignof(max_align_t))
    {
        return NULL;
    }
    pointer = malloc(size);
    if (pointer != NULL)
    {
        ++state->outstanding;
    }
    return pointer;
}

static void *test_reallocate(void *user_data,
                             void *pointer,
                             size_t old_size,
                             size_t new_size,
                             size_t alignment)
{
    TestAllocatorState *state = (TestAllocatorState *)user_data;
    void *replacement;

    (void)old_size;
    if (alignment > alignof(max_align_t) ||
        state->allocation_calls >= state->fail_after)
    {
        ++state->allocation_calls;
        return NULL;
    }
    ++state->allocation_calls;
    replacement = realloc(pointer, new_size);
    if (replacement != NULL && pointer == NULL)
    {
        ++state->outstanding;
    }
    return replacement;
}

static void test_deallocate(void *user_data,
                            void *pointer,
                            size_t size,
                            size_t alignment)
{
    TestAllocatorState *state = (TestAllocatorState *)user_data;

    (void)size;
    (void)alignment;
    if (pointer != NULL)
    {
        free(pointer);
        if (state->outstanding != 0u)
        {
            --state->outstanding;
        }
        ++state->deallocation_calls;
    }
}

static Tlps_Allocator make_allocator(TestAllocatorState *state)
{
    Tlps_Allocator allocator;

    allocator.struct_size = (uint32_t)sizeof(allocator);
    allocator.reserved = 0u;
    allocator.user_data = state;
    allocator.allocate = test_allocate;
    allocator.reallocate = test_reallocate;
    allocator.deallocate = test_deallocate;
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

int main(void)
{
    TestAllocatorState state = {0u, 0u, 0u, SIZE_MAX};
    TestAllocatorState alternate_state = {0u, 0u, 0u, SIZE_MAX};
    Tlps_Allocator allocator = make_allocator(&state);
    Tlps_Allocator alternate = make_allocator(&alternate_state);
    Tlps_Arena arena;
    Tlps_OwnedBuffer buffer = {NULL, 0u};
    Tlps_OwnedBuffer stale = {NULL, 0u};
    void *pointer = NULL;
    Tlps_Context *context = NULL;
    Tlps_ContextOptions options;
    size_t value;

    CHECK(tlps_size_add(SIZE_MAX, 1u, &value) == TLPS_STATUS_OVERFLOW);
    CHECK(tlps_size_mul(SIZE_MAX, 2u, &value) == TLPS_STATUS_OVERFLOW);
    CHECK(tlps_align_up(SIZE_MAX, alignof(max_align_t), &value) ==
          (SIZE_MAX % alignof(max_align_t) == 0u ? TLPS_STATUS_OK
                                                 : TLPS_STATUS_OVERFLOW));
    CHECK(Tlps_Allocator_Validate(&allocator) == TLPS_STATUS_OK);
    CHECK(tlps_arena_init(&arena, &allocator) == TLPS_STATUS_OK);
    CHECK(tlps_arena_alloc(&arena, 0u, 0u, &pointer) == TLPS_STATUS_OK);
    CHECK(pointer == NULL);
    CHECK(state.allocation_calls == 0u);
    CHECK(tlps_arena_alloc(&arena,
                           sizeof(uint64_t),
                           alignof(max_align_t),
                           &pointer) == TLPS_STATUS_OK);
    CHECK(pointer != NULL);
    CHECK(((uintptr_t)pointer % alignof(max_align_t)) == 0u);
    tlps_arena_destroy(&arena);
    CHECK(state.outstanding == 0u);

    CHECK(tlps_owned_alloc(&allocator, 0u, &buffer) == TLPS_STATUS_OK);
    CHECK(buffer.data == NULL && buffer.length == 0u);
    CHECK(tlps_owned_alloc(&allocator, 17u, &buffer) == TLPS_STATUS_OK);
    CHECK(buffer.data != NULL && buffer.length == 17u);
    stale = buffer;
    CHECK(tlps_owned_release(&alternate, &buffer) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(buffer.data != NULL);
    CHECK(tlps_owned_release(&allocator, &buffer) == TLPS_STATUS_OK);
    CHECK(buffer.data == NULL && buffer.length == 0u);
    CHECK(tlps_owned_release(&allocator, &stale) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(state.outstanding == 0u);

    state.fail_after = 0u;
    options.struct_size = (uint32_t)sizeof(options);
    options.reserved = 0u;
    options.allocator = &allocator;
    options.limits = NULL;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OUT_OF_MEMORY);
    CHECK(context == NULL);
    CHECK(state.outstanding == 0u);
    CHECK(Tlps_Context_Release(NULL) == TLPS_STATUS_INVALID_ARGUMENT);
    CHECK(Tlps_Allocator_ReleaseBuffer(NULL, NULL) == TLPS_STATUS_INVALID_ARGUMENT);
    return 0;
}
