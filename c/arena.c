#include "internal.h"

#include <stdint.h>
#include <string.h>

static size_t arena_block_alignment(size_t requested)
{
    size_t alignment = requested == 0u ? tlps_default_alignment() : requested;

    if (alignment < tlps_default_alignment())
    {
        alignment = tlps_default_alignment();
    }
    return alignment;
}

static Tlps_Status arena_new_block(Tlps_Arena *arena,
                                   size_t required,
                                   size_t alignment)
{
    Tlps_ArenaBlock *block;
    size_t capacity;
    size_t doubled;
    size_t block_alignment;

    if (required == 0u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    capacity = arena->next_capacity;
    if (capacity < required)
    {
        capacity = required;
    }
    block_alignment = arena_block_alignment(alignment);
    block = (Tlps_ArenaBlock *)tlps_alloc_raw(&arena->allocator,
                                              sizeof(*block),
                                              tlps_default_alignment());
    if (block == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    block->data = (uint8_t *)tlps_alloc_raw(&arena->allocator,
                                            capacity,
                                            block_alignment);
    if (block->data == NULL)
    {
        tlps_dealloc_raw(&arena->allocator,
                         block,
                         sizeof(*block),
                         tlps_default_alignment());
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    block->next = NULL;
    block->capacity = capacity;
    block->used = 0u;
    block->alignment = block_alignment;
    if (arena->last == NULL)
    {
        arena->first = block;
    }
    else
    {
        arena->last->next = block;
    }
    arena->last = block;
    if (capacity > SIZE_MAX / 2u)
    {
        arena->next_capacity = SIZE_MAX;
    }
    else
    {
        doubled = capacity * 2u;
        arena->next_capacity = doubled > capacity ? doubled : SIZE_MAX;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_arena_init(Tlps_Arena *arena,
                            const Tlps_Allocator *allocator)
{
    Tlps_Status status;

    if (arena == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(arena, 0, sizeof(*arena));
    status = tlps_allocator_copy(allocator, &arena->allocator);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    arena->magic = TLPS_ARENA_MAGIC;
    arena->next_capacity = 4096u;
    return TLPS_STATUS_OK;
}

void tlps_arena_destroy(Tlps_Arena *arena)
{
    Tlps_ArenaBlock *block;
    Tlps_ArenaBlock *next;

    if (arena == NULL || arena->magic != TLPS_ARENA_MAGIC)
    {
        return;
    }
    block = arena->first;
    while (block != NULL)
    {
        next = block->next;
        tlps_dealloc_raw(&arena->allocator,
                         block->data,
                         block->capacity,
                         block->alignment);
        tlps_dealloc_raw(&arena->allocator,
                         block,
                         sizeof(*block),
                         tlps_default_alignment());
        block = next;
    }
    arena->magic = 0u;
    arena->first = NULL;
    arena->last = NULL;
    arena->next_capacity = 0u;
}

Tlps_Status tlps_arena_alloc(Tlps_Arena *arena,
                             size_t size,
                             size_t alignment,
                             void **out_pointer)
{
    Tlps_ArenaBlock *block;
    size_t normalized;
    size_t required;
    uintptr_t cursor;
    size_t padding;
    size_t available;
    Tlps_Status status;

    if (out_pointer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_pointer = NULL;
    if (arena == NULL || arena->magic != TLPS_ARENA_MAGIC)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (size == 0u)
    {
        return TLPS_STATUS_OK;
    }
    normalized = alignment == 0u ? tlps_default_alignment() : alignment;
    if (normalized == 0u || (normalized & (normalized - 1u)) != 0u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_size_add(size, normalized - 1u, &required) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    block = arena->last;
    if (block != NULL && normalized <= block->alignment)
    {
        cursor = (uintptr_t)(block->data + block->used);
        padding = (size_t)((normalized - (cursor & (normalized - 1u))) &
                           (normalized - 1u));
        available = block->capacity - block->used;
        if (padding <= available && size <= available - padding)
        {
            *out_pointer = block->data + block->used + padding;
            block->used += padding + size;
            return TLPS_STATUS_OK;
        }
    }
    status = arena_new_block(arena, required, normalized);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    block = arena->last;
    cursor = (uintptr_t)block->data;
    padding = (size_t)((normalized - (cursor & (normalized - 1u))) &
                       (normalized - 1u));
    if (padding > block->capacity || size > block->capacity - padding)
    {
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    *out_pointer = block->data + padding;
    block->used = padding + size;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_arena_copy(Tlps_Arena *arena,
                            Tlps_ByteView source,
                            Tlps_ByteView *out_copy)
{
    void *destination;
    Tlps_Status status;

    if (out_copy == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_copy->data = NULL;
    out_copy->length = 0u;
    if (arena == NULL || arena->magic != TLPS_ARENA_MAGIC)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (source.length != 0u && source.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (source.length == 0u)
    {
        return TLPS_STATUS_OK;
    }
    status = tlps_arena_alloc(arena,
                              source.length,
                              tlps_default_alignment(),
                              &destination);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    memcpy(destination, source.data, source.length);
    out_copy->data = (const uint8_t *)destination;
    out_copy->length = source.length;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_arena_copy_text(Tlps_Arena *arena,
                                 Tlps_TextView source,
                                 Tlps_TextView *out_copy)
{
    Tlps_ByteView bytes;
    Tlps_ByteView copied;
    Tlps_Status status;

    if (out_copy == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_copy->data = NULL;
    out_copy->length = 0u;
    bytes.data = (const uint8_t *)source.data;
    bytes.length = source.length;
    status = tlps_arena_copy(arena, bytes, &copied);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    out_copy->data = (const char *)copied.data;
    out_copy->length = copied.length;
    return TLPS_STATUS_OK;
}
