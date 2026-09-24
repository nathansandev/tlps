#ifndef TLPS_INTERNAL_CONVERT_H
#define TLPS_INTERNAL_CONVERT_H

/*
 * Optional C-only conversion convenience API. This header is not installed,
 * is not part of the stable ABI manifest, and must not be exported by bindings.
 */

#include "tlps/document.h"
#include "tlps/value.h"

TLPS_EXTERN_C_BEGIN

typedef struct Tlps_ConvertCallbacks
{
    uint32_t struct_size;
    uint32_t reserved;
    void *user_data;
    Tlps_Status (*begin)(void *user_data,
                         const Tlps_Value *value,
                         const Tlps_ValueInfo *info,
                         void **out_node);
    Tlps_Status (*assign_null)(void *user_data, void *node);
    Tlps_Status (*assign_bool)(void *user_data, void *node, Tlps_Bool value);
    Tlps_Status (*assign_string)(void *user_data,
                                 void *node,
                                 Tlps_TextView text);
    Tlps_Status (*assign_number)(void *user_data,
                                 void *node,
                                 Tlps_TextView lexeme);
    Tlps_Status (*begin_array)(void *user_data, void *node, size_t length);
    Tlps_Status (*begin_object)(void *user_data, void *node, size_t count);
    Tlps_Status (*enter_index)(void *user_data,
                               void *parent,
                               size_t index,
                               void **out_child);
    Tlps_Status (*enter_key)(void *user_data,
                             void *parent,
                             Tlps_TextView key,
                             void **out_child);
    Tlps_Status (*commit)(void *user_data, void *node);
    void (*abort)(void *user_data, void *node);
} Tlps_ConvertCallbacks;

typedef struct Tlps_ConvertOptions
{
    uint32_t struct_size;
    uint32_t reserved;
    const Tlps_Limits *limits;
} Tlps_ConvertOptions;

Tlps_Status Tlps_ConvertOptions_Init(Tlps_ConvertOptions *options);
Tlps_Status Tlps_Convert_Value(const Tlps_Value *value,
                               const Tlps_ConvertCallbacks *callbacks,
                               const Tlps_ConvertOptions *options,
                               void **out_root);

/*
 * Conversion is transactional. begin creates a caller-owned node handle.
 * Nested containers call enter_* for each child, then convert that child.
 * commit finalizes a node only after all children succeed. On any failure the
 * library calls abort for every open node from the innermost outward and leaves
 * out_root null. The library never computes caller field offsets, writes
 * arbitrary object layouts, or publishes a partially committed destination.
 */

TLPS_EXTERN_C_END

#endif
