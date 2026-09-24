#include "internal.h"

#include <limits.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static size_t normalize_alignment(size_t alignment)
{
    size_t minimum = alignof(void *);

    if (alignment == 0u)
    {
        alignment = tlps_default_alignment();
    }
    if (alignment < minimum)
    {
        alignment = minimum;
    }
    if ((alignment & (alignment - 1u)) != 0u)
    {
        return 0u;
    }
    return alignment;
}

static void *default_allocate(void *user_data, size_t size, size_t alignment)
{
    size_t normalized;
    size_t rounded;

    (void)user_data;
    if (size == 0u)
    {
        return NULL;
    }
    normalized = normalize_alignment(alignment);
    if (normalized == 0u)
    {
        return NULL;
    }
    if (normalized <= alignof(max_align_t))
    {
        return malloc(size);
    }
    if (tlps_align_up(size, normalized, &rounded) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    return aligned_alloc(normalized, rounded);
}

static void *default_reallocate(void *user_data,
                                void *pointer,
                                size_t old_size,
                                size_t new_size,
                                size_t alignment)
{
    size_t normalized;
    void *replacement;
    size_t copy_size;

    (void)user_data;
    if (new_size == 0u)
    {
        free(pointer);
        return NULL;
    }
    normalized = normalize_alignment(alignment);
    if (normalized == 0u)
    {
        return NULL;
    }
    if (normalized <= alignof(max_align_t))
    {
        return realloc(pointer, new_size);
    }
    replacement = default_allocate(NULL, new_size, normalized);
    if (replacement == NULL)
    {
        return NULL;
    }
    copy_size = old_size < new_size ? old_size : new_size;
    if (pointer != NULL && copy_size != 0u)
    {
        memcpy(replacement, pointer, copy_size);
    }
    free(pointer);
    return replacement;
}

static void default_deallocate(void *user_data,
                               void *pointer,
                               size_t size,
                               size_t alignment)
{
    (void)user_data;
    (void)size;
    (void)alignment;
    free(pointer);
}

static const Tlps_Allocator default_allocator = {
    sizeof(Tlps_Allocator),
    0u,
    NULL,
    default_allocate,
    default_reallocate,
    default_deallocate};

static Tlps_AllocationHeader *owned_allocations;

size_t tlps_default_alignment(void)
{
    return alignof(max_align_t);
}

Tlps_Status tlps_size_add(size_t left, size_t right, size_t *out_value)
{
    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (right > SIZE_MAX - left)
    {
        *out_value = 0u;
        return TLPS_STATUS_OVERFLOW;
    }
    *out_value = left + right;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_size_mul(size_t left, size_t right, size_t *out_value)
{
    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (left != 0u && right > SIZE_MAX / left)
    {
        *out_value = 0u;
        return TLPS_STATUS_OVERFLOW;
    }
    *out_value = left * right;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_align_up(size_t value, size_t alignment, size_t *out_value)
{
    size_t normalized;
    size_t remainder;
    size_t padding;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    normalized = normalize_alignment(alignment);
    if (normalized == 0u)
    {
        *out_value = 0u;
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    remainder = value & (normalized - 1u);
    padding = remainder == 0u ? 0u : normalized - remainder;
    return tlps_size_add(value, padding, out_value);
}

Tlps_Status Tlps_Allocator_Init(Tlps_Allocator *allocator)
{
    if (allocator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *allocator = default_allocator;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_AllocatorOptions_Init(Tlps_AllocatorOptions *options)
{
    if (options == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = (uint32_t)sizeof(*options);
    return TLPS_STATUS_OK;
}

const Tlps_Allocator *Tlps_Allocator_Default(void)
{
    return &default_allocator;
}

Tlps_Status Tlps_Allocator_Validate(const Tlps_Allocator *allocator)
{
    size_t minimum_size = offsetof(Tlps_Allocator, deallocate) +
                          sizeof(allocator->deallocate);

    if (allocator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (allocator->struct_size != 0u && allocator->struct_size < minimum_size)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (allocator->allocate == NULL || allocator->reallocate == NULL ||
        allocator->deallocate == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_allocator_copy(const Tlps_Allocator *source,
                                Tlps_Allocator *out_allocator)
{
    size_t copy_size;

    if (out_allocator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (source == NULL)
    {
        *out_allocator = default_allocator;
        return TLPS_STATUS_OK;
    }
    if (Tlps_Allocator_Validate(source) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_allocator, 0, sizeof(*out_allocator));
    copy_size = source->struct_size == 0u ? sizeof(*source) : source->struct_size;
    if (copy_size > sizeof(*out_allocator))
    {
        copy_size = sizeof(*out_allocator);
    }
    memcpy(out_allocator, source, copy_size);
    out_allocator->struct_size = (uint32_t)sizeof(*out_allocator);
    return TLPS_STATUS_OK;
}

Tlps_Bool tlps_allocator_equal(const Tlps_Allocator *left,
                               const Tlps_Allocator *right)
{
    if (left == NULL || right == NULL)
    {
        return TLPS_FALSE;
    }
    return left->user_data == right->user_data &&
                   left->allocate == right->allocate &&
                   left->reallocate == right->reallocate &&
                   left->deallocate == right->deallocate
               ? TLPS_TRUE
               : TLPS_FALSE;
}

void *tlps_alloc_raw(const Tlps_Allocator *allocator,
                     size_t size,
                     size_t alignment)
{
    size_t normalized;
    void *pointer;

    if (allocator == NULL || size == 0u)
    {
        return NULL;
    }
    normalized = normalize_alignment(alignment);
    if (normalized == 0u ||
        Tlps_Allocator_Validate(allocator) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    pointer = allocator->allocate(allocator->user_data, size, normalized);
    if (pointer == NULL)
    {
        return NULL;
    }
    if (((uintptr_t)pointer & (normalized - 1u)) != 0u)
    {
        allocator->deallocate(allocator->user_data, pointer, size, normalized);
        return NULL;
    }
    return pointer;
}

void tlps_dealloc_raw(const Tlps_Allocator *allocator,
                      void *pointer,
                      size_t size,
                      size_t alignment)
{
    size_t normalized;

    if (allocator == NULL || pointer == NULL ||
        Tlps_Allocator_Validate(allocator) != TLPS_STATUS_OK)
    {
        return;
    }
    normalized = normalize_alignment(alignment);
    if (normalized == 0u)
    {
        return;
    }
    allocator->deallocate(allocator->user_data, pointer, size, normalized);
}

void *tlps_realloc_raw(const Tlps_Allocator *allocator,
                       void *pointer,
                       size_t old_size,
                       size_t new_size,
                       size_t alignment)
{
    size_t normalized;

    if (allocator == NULL || Tlps_Allocator_Validate(allocator) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    normalized = normalize_alignment(alignment);
    if (normalized == 0u)
    {
        return NULL;
    }
    if (new_size == 0u)
    {
        if (pointer != NULL)
        {
            allocator->deallocate(allocator->user_data,
                                  pointer,
                                  old_size,
                                  normalized);
        }
        return NULL;
    }
    if (pointer == NULL)
    {
        return tlps_alloc_raw(allocator, new_size, normalized);
    }
    return allocator->reallocate(allocator->user_data,
                                 pointer,
                                 old_size,
                                 new_size,
                                 normalized);
}

Tlps_Status tlps_owned_alloc(const Tlps_Allocator *allocator,
                             size_t size,
                             Tlps_OwnedBuffer *out_buffer)
{
    size_t total_size;
    void *raw;
    Tlps_AllocationHeader *header;

    if (out_buffer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_buffer->data = NULL;
    out_buffer->length = 0u;
    if (size == 0u)
    {
        return TLPS_STATUS_OK;
    }
    if (allocator == NULL ||
        Tlps_Allocator_Validate(allocator) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_size_add(sizeof(Tlps_AllocationHeader), size, &total_size) !=
        TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    raw = tlps_alloc_raw(allocator, total_size, tlps_default_alignment());
    if (raw == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    header = (Tlps_AllocationHeader *)raw;
    header->magic = TLPS_ALLOCATION_MAGIC;
    header->allocator = *allocator;
    header->payload_size = size;
    header->total_size = total_size;
    tlps_registry_lock();
    header->registry_next = owned_allocations;
    owned_allocations = header;
    tlps_registry_unlock();
    out_buffer->data = (uint8_t *)(header + 1);
    out_buffer->length = size;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_owned_release(const Tlps_Allocator *allocator,
                               Tlps_OwnedBuffer *buffer)
{
    Tlps_AllocationHeader *header;
    Tlps_AllocationHeader *previous = NULL;
    Tlps_AllocationHeader *current;

    if (buffer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (allocator == NULL ||
        Tlps_Allocator_Validate(allocator) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (buffer->data == NULL && buffer->length == 0u)
    {
        return TLPS_STATUS_OK;
    }
    if (buffer->data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    tlps_registry_lock();
    current = owned_allocations;
    while (current != NULL && (void *)(current + 1) != buffer->data)
    {
        previous = current;
        current = current->registry_next;
    }
    if (current == NULL)
    {
        tlps_registry_unlock();
        return TLPS_STATUS_INVALID_HANDLE;
    }
    header = current;
    if (header->magic != TLPS_ALLOCATION_MAGIC ||
        header->payload_size != buffer->length ||
        !tlps_allocator_equal(allocator, &header->allocator))
    {
        tlps_registry_unlock();
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (previous == NULL)
    {
        owned_allocations = header->registry_next;
    }
    else
    {
        previous->registry_next = header->registry_next;
    }
    header->magic = 0u;
    tlps_registry_unlock();
    tlps_dealloc_raw(&header->allocator,
                     header,
                     header->total_size,
                     tlps_default_alignment());
    buffer->data = NULL;
    buffer->length = 0u;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Allocator_ReleaseBuffer(const Tlps_Allocator *allocator,
                                         Tlps_OwnedBuffer *buffer)
{
    return tlps_owned_release(allocator, buffer);
}
