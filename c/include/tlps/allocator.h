#ifndef TLPS_ALLOCATOR_H
#define TLPS_ALLOCATOR_H

#include "tlps/abi.h"

TLPS_EXTERN_C_BEGIN

typedef void *(*Tlps_AllocateFunction)(void *user_data, size_t size, size_t alignment);
typedef void *(*Tlps_ReallocateFunction)(void *user_data,
                                         void *pointer,
                                         size_t old_size,
                                         size_t new_size,
                                         size_t alignment);
typedef void (*Tlps_DeallocateFunction)(void *user_data,
                                        void *pointer,
                                        size_t size,
                                        size_t alignment);

typedef struct Tlps_Allocator
{
    uint32_t struct_size;
    uint32_t reserved;
    void *user_data;
    Tlps_AllocateFunction allocate;
    Tlps_ReallocateFunction reallocate;
    Tlps_DeallocateFunction deallocate;
} Tlps_Allocator;

typedef struct Tlps_AllocatorOptions
{
    uint32_t struct_size;
    uint32_t reserved;
    const Tlps_Allocator *allocator;
} Tlps_AllocatorOptions;

TLPS_API Tlps_Status Tlps_Allocator_Init(Tlps_Allocator *allocator);
TLPS_API Tlps_Status Tlps_AllocatorOptions_Init(Tlps_AllocatorOptions *options);
TLPS_API const Tlps_Allocator *Tlps_Allocator_Default(void);
TLPS_API Tlps_Status Tlps_Allocator_Validate(const Tlps_Allocator *allocator);
TLPS_API Tlps_Status Tlps_Allocator_ReleaseBuffer(const Tlps_Allocator *allocator,
                                                   Tlps_OwnedBuffer *buffer);

/*
 * A configured allocator is copied into every owning context and object. The
 * callbacks must remain callable until all objects created by that context are
 * released. Allocation with size zero returns either NULL or a deallocatable
 * unique pointer according to the callback contract; the library never treats
 * a zero-size allocation as an owned output. Reallocation failure preserves
 * the original pointer. A pointer allocated by one allocator is released only
 * through that same allocator. Callbacks are invoked synchronously on the
 * calling thread and must provide their own synchronization for shared state.
 */

TLPS_EXTERN_C_END

#endif
