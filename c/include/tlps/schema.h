#ifndef TLPS_SCHEMA_H
#define TLPS_SCHEMA_H

#include "tlps/abi.h"

TLPS_EXTERN_C_BEGIN

typedef int32_t Tlps_DeclarationKind;
#define TLPS_DECLARATION_CONST ((Tlps_DeclarationKind)1)
#define TLPS_DECLARATION_STRUCT ((Tlps_DeclarationKind)2)
#define TLPS_DECLARATION_TYPE ((Tlps_DeclarationKind)3)
#define TLPS_DECLARATION_ENUM ((Tlps_DeclarationKind)4)
#define TLPS_DECLARATION_DEFAULT ((Tlps_DeclarationKind)5)

typedef int32_t Tlps_TypeKind;
#define TLPS_TYPE_ANY ((Tlps_TypeKind)1)
#define TLPS_TYPE_NULL ((Tlps_TypeKind)2)
#define TLPS_TYPE_BOOL ((Tlps_TypeKind)3)
#define TLPS_TYPE_STRING ((Tlps_TypeKind)4)
#define TLPS_TYPE_NUMBER ((Tlps_TypeKind)5)
#define TLPS_TYPE_INT8 ((Tlps_TypeKind)6)
#define TLPS_TYPE_INT16 ((Tlps_TypeKind)7)
#define TLPS_TYPE_INT32 ((Tlps_TypeKind)8)
#define TLPS_TYPE_INT64 ((Tlps_TypeKind)9)
#define TLPS_TYPE_UINT8 ((Tlps_TypeKind)10)
#define TLPS_TYPE_UINT16 ((Tlps_TypeKind)11)
#define TLPS_TYPE_UINT32 ((Tlps_TypeKind)12)
#define TLPS_TYPE_UINT64 ((Tlps_TypeKind)13)
#define TLPS_TYPE_FLOAT32 ((Tlps_TypeKind)14)
#define TLPS_TYPE_FLOAT64 ((Tlps_TypeKind)15)
#define TLPS_TYPE_ARRAY ((Tlps_TypeKind)16)
#define TLPS_TYPE_MAP ((Tlps_TypeKind)17)
#define TLPS_TYPE_TUPLE ((Tlps_TypeKind)18)
#define TLPS_TYPE_OPTIONAL ((Tlps_TypeKind)19)
#define TLPS_TYPE_ALIAS ((Tlps_TypeKind)20)
#define TLPS_TYPE_ENUM ((Tlps_TypeKind)21)
#define TLPS_TYPE_STRUCT ((Tlps_TypeKind)22)
#define TLPS_TYPE_UNION ((Tlps_TypeKind)23)

typedef struct Tlps_TypeInfo
{
    uint32_t struct_size;
    Tlps_TypeKind kind;
    uint32_t flags;
    Tlps_TextView name;
    Tlps_TextView identity;
    Tlps_TextView canonical;
    const Tlps_Type *underlying;
    size_t argument_count;
    size_t branch_count;
    Tlps_Bool requires_discriminator;
    Tlps_TextView discriminator_key;
} Tlps_TypeInfo;

#define TLPS_TYPE_FLAG_MIXED ((uint32_t)1u << 0)
#define TLPS_TYPE_FLAG_NAMED ((uint32_t)1u << 1)
#define TLPS_TYPE_FLAG_DISCRIMINATED ((uint32_t)1u << 2)

typedef struct Tlps_DeclarationInfo
{
    uint32_t struct_size;
    Tlps_DeclarationKind kind;
    size_t index;
    Tlps_TextView name;
    Tlps_SourceSpan span;
    const Tlps_Type *declared_type;
    const Tlps_Type *resolved_type;
    const Tlps_Value *value;
    Tlps_TextView reference;
    size_t dependency_count;
} Tlps_DeclarationInfo;

typedef struct Tlps_FieldInfo
{
    uint32_t struct_size;
    uint32_t flags;
    Tlps_TextView name;
    const Tlps_Type *type;
    Tlps_Bool required;
    Tlps_Bool optional;
    Tlps_Bool has_default;
    const Tlps_Value *default_value;
} Tlps_FieldInfo;

#define TLPS_FIELD_FLAG_REQUIRED ((uint32_t)1u << 0)
#define TLPS_FIELD_FLAG_OPTIONAL ((uint32_t)1u << 1)
#define TLPS_FIELD_FLAG_DEFAULT ((uint32_t)1u << 2)

typedef struct Tlps_EnumMemberInfo
{
    uint32_t struct_size;
    size_t index;
    Tlps_TextView name;
    const Tlps_Value *value;
} Tlps_EnumMemberInfo;

typedef struct Tlps_UnionInfo
{
    uint32_t struct_size;
    uint32_t flags;
    size_t branch_count;
    Tlps_TextView discriminator_key;
} Tlps_UnionInfo;

#define TLPS_UNION_FLAG_DISCRIMINATOR_REQUIRED ((uint32_t)1u << 0)

TLPS_API Tlps_Status Tlps_Schema_TypeCount(const Tlps_Schema *schema,
                                           size_t *out_count);
TLPS_API Tlps_Status Tlps_Schema_TypeAt(const Tlps_Schema *schema,
                                        size_t index,
                                        const Tlps_Type **out_type);
TLPS_API Tlps_Status Tlps_Schema_TypesBegin(const Tlps_Schema *schema,
                                            Tlps_Iterator **out_iterator);
TLPS_API Tlps_Status Tlps_Schema_FindType(const Tlps_Schema *schema,
                                          Tlps_TextView name,
                                          const Tlps_Type **out_type);
TLPS_API Tlps_Status Tlps_Schema_DeclarationCount(const Tlps_Schema *schema,
                                                  size_t *out_count);
TLPS_API Tlps_Status Tlps_Schema_DeclarationAt(const Tlps_Schema *schema,
                                               size_t index,
                                               const Tlps_Declaration **out_declaration);
TLPS_API Tlps_Status Tlps_Schema_DeclarationsBegin(const Tlps_Schema *schema,
                                                   Tlps_Iterator **out_iterator);

TLPS_API Tlps_Status Tlps_Declaration_GetInfo(const Tlps_Declaration *declaration,
                                              Tlps_DeclarationInfo *out_info);
TLPS_API Tlps_Status Tlps_Declaration_DependencyAt(const Tlps_Declaration *declaration,
                                                   size_t index,
                                                   Tlps_TextView *out_name);

TLPS_API Tlps_Status Tlps_Type_GetInfo(const Tlps_Type *type, Tlps_TypeInfo *out_info);
TLPS_API Tlps_Status Tlps_Type_ArgumentAt(const Tlps_Type *type,
                                          size_t index,
                                          const Tlps_Type **out_argument);
TLPS_API Tlps_Status Tlps_Type_BranchAt(const Tlps_Type *type,
                                        size_t index,
                                        const Tlps_Type **out_branch);
TLPS_API Tlps_Status Tlps_Type_FieldCount(const Tlps_Type *type, size_t *out_count);
TLPS_API Tlps_Status Tlps_Type_FieldAt(const Tlps_Type *type,
                                       size_t index,
                                       const Tlps_Field **out_field);
TLPS_API Tlps_Status Tlps_Type_FieldsBegin(const Tlps_Type *type,
                                           Tlps_Iterator **out_iterator);
TLPS_API Tlps_Status Tlps_Field_GetInfo(const Tlps_Field *field, Tlps_FieldInfo *out_info);
TLPS_API Tlps_Status Tlps_Type_EnumMemberCount(const Tlps_Type *type, size_t *out_count);
TLPS_API Tlps_Status Tlps_Type_EnumMemberAt(const Tlps_Type *type,
                                            size_t index,
                                            const Tlps_EnumMember **out_member);
TLPS_API Tlps_Status Tlps_Type_EnumMembersBegin(const Tlps_Type *type,
                                                Tlps_Iterator **out_iterator);
TLPS_API Tlps_Status Tlps_EnumMember_GetInfo(const Tlps_EnumMember *member,
                                             Tlps_EnumMemberInfo *out_info);
TLPS_API Tlps_Status Tlps_Type_GetUnionInfo(const Tlps_Type *type,
                                            Tlps_UnionInfo *out_info);
TLPS_API Tlps_Status Tlps_Type_UnionBranchesBegin(const Tlps_Type *type,
                                                  Tlps_Iterator **out_iterator);

/*
 * Schema handles expose stable semantic identity, not parser or storage
 * layouts. Type, declaration, field, and enum-member order is source order,
 * and all returned handles borrow the document. Identity strings are stable
 * for the lifetime of that document. A named union branch is identified by its
 * resolved type identity, while an unnamed branch has an empty name view.
 */

TLPS_EXTERN_C_END

#endif
