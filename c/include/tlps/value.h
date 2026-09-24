#ifndef TLPS_VALUE_H
#define TLPS_VALUE_H

#include "tlps/abi.h"

TLPS_EXTERN_C_BEGIN

typedef int32_t Tlps_ValueCategory;
#define TLPS_VALUE_NULL ((Tlps_ValueCategory)1)
#define TLPS_VALUE_BOOL ((Tlps_ValueCategory)2)
#define TLPS_VALUE_STRING ((Tlps_ValueCategory)3)
#define TLPS_VALUE_NUMBER ((Tlps_ValueCategory)4)
#define TLPS_VALUE_ARRAY ((Tlps_ValueCategory)5)
#define TLPS_VALUE_OBJECT ((Tlps_ValueCategory)6)

typedef uint32_t Tlps_ValueFlags;
#define TLPS_VALUE_FLAG_NULL ((Tlps_ValueFlags)1u << 0)
#define TLPS_VALUE_FLAG_DEFAULTED ((Tlps_ValueFlags)1u << 1)
#define TLPS_VALUE_FLAG_FORCED ((Tlps_ValueFlags)1u << 2)
#define TLPS_VALUE_FLAG_EXTRA ((Tlps_ValueFlags)1u << 3)
#define TLPS_VALUE_FLAG_CONVERTED ((Tlps_ValueFlags)1u << 4)
#define TLPS_VALUE_FLAG_ALIAS ((Tlps_ValueFlags)1u << 5)
#define TLPS_VALUE_FLAG_ENUM ((Tlps_ValueFlags)1u << 6)
#define TLPS_VALUE_FLAG_UNION ((Tlps_ValueFlags)1u << 7)
#define TLPS_VALUE_FLAG_DISCRIMINATED ((Tlps_ValueFlags)1u << 8)

typedef struct Tlps_ValueInfo
{
    uint32_t struct_size;
    Tlps_ValueCategory category;
    Tlps_ValueFlags flags;
    Tlps_SourceSpan span;
    const Tlps_Type *declared_type;
    const Tlps_Type *resolved_type;
    const Tlps_Type *dynamic_type;
    Tlps_TextView number_lexeme;
    Tlps_TextView enum_name;
    Tlps_TextView enum_member;
    Tlps_TextView struct_name;
    Tlps_TextView union_branch;
    size_t union_path_count;
    Tlps_TextView union_discriminator;
    Tlps_TextView union_discriminator_key;
    Tlps_SourceSpan union_discriminator_span;
    Tlps_TextView reference;
    Tlps_TextView origin;
} Tlps_ValueInfo;

typedef struct Tlps_ValueEntry
{
    uint32_t struct_size;
    Tlps_TextView key;
    const Tlps_Value *value;
} Tlps_ValueEntry;

TLPS_API Tlps_Status Tlps_Value_GetInfo(const Tlps_Value *value,
                                        Tlps_ValueInfo *out_info);
TLPS_API Tlps_Status Tlps_Value_GetBool(const Tlps_Value *value, Tlps_Bool *out_value);
TLPS_API Tlps_Status Tlps_Value_GetString(const Tlps_Value *value,
                                          Tlps_TextView *out_value);
TLPS_API Tlps_Status Tlps_Value_GetNumber(const Tlps_Value *value,
                                          Tlps_TextView *out_lexeme);
TLPS_API Tlps_Status Tlps_Value_IsFieldAbsent(const Tlps_Value *value,
                                              Tlps_TextView name,
                                              Tlps_Bool *out_absent);
TLPS_API Tlps_Status Tlps_Value_AbsentFieldCount(const Tlps_Value *value,
                                                 size_t *out_count);
TLPS_API Tlps_Status Tlps_Value_AbsentFieldAt(const Tlps_Value *value,
                                              size_t index,
                                              Tlps_TextView *out_name);
TLPS_API Tlps_Status Tlps_Value_Length(const Tlps_Value *value, size_t *out_length);
TLPS_API Tlps_Status Tlps_Value_At(const Tlps_Value *value,
                                   size_t index,
                                   const Tlps_Value **out_child);
TLPS_API Tlps_Status Tlps_Value_Field(const Tlps_Value *value,
                                      Tlps_TextView name,
                                      const Tlps_Value **out_child);
TLPS_API Tlps_Status Tlps_Value_FieldPresent(const Tlps_Value *value,
                                             Tlps_TextView name,
                                             Tlps_Bool *out_present);
TLPS_API Tlps_Status Tlps_Value_KeyAt(const Tlps_Value *value,
                                      size_t index,
                                      Tlps_TextView *out_key);
TLPS_API Tlps_Status Tlps_Value_CopyNumber(const Tlps_Value *value,
                                           Tlps_OwnedBuffer *out_number);
TLPS_API Tlps_Status Tlps_Value_UnionPathAt(const Tlps_Value *value,
                                            size_t index,
                                            Tlps_TextView *out_branch);

TLPS_API Tlps_Status Tlps_Value_ChildrenBegin(const Tlps_Value *value,
                                              Tlps_Iterator **out_iterator);
TLPS_API Tlps_Status Tlps_Iterator_Next(Tlps_Iterator *iterator);
TLPS_API Tlps_Status Tlps_Iterator_GetKind(const Tlps_Iterator *iterator,
                                           Tlps_IteratorKind *out_kind);
TLPS_API Tlps_Status Tlps_Iterator_GetName(const Tlps_Iterator *iterator,
                                           Tlps_TextView *out_name);
TLPS_API Tlps_Status Tlps_Iterator_GetValue(const Tlps_Iterator *iterator,
                                            const Tlps_Value **out_value);
TLPS_API Tlps_Status Tlps_Iterator_GetEntry(const Tlps_Iterator *iterator,
                                            Tlps_ValueEntry *out_entry);
TLPS_API Tlps_Status Tlps_Iterator_GetType(const Tlps_Iterator *iterator,
                                           const Tlps_Type **out_type);
TLPS_API Tlps_Status Tlps_Iterator_GetDeclaration(const Tlps_Iterator *iterator,
                                                  const Tlps_Declaration **out_declaration);
TLPS_API Tlps_Status Tlps_Iterator_GetField(const Tlps_Iterator *iterator,
                                            const Tlps_Field **out_field);
TLPS_API Tlps_Status Tlps_Iterator_GetEnumMember(const Tlps_Iterator *iterator,
                                                 const Tlps_EnumMember **out_member);
TLPS_API Tlps_Status Tlps_Iterator_GetDiagnostic(const Tlps_Iterator *iterator,
                                                 const Tlps_Diagnostic **out_diagnostic);
TLPS_API Tlps_Status Tlps_Iterator_Release(Tlps_Iterator *iterator);

/*
 * A value is immutable and borrowed from its document. Object iteration uses
 * source insertion order, array iteration uses numeric order, and iterators
 * are invalidated only by releasing their document. Missing optional fields
 * have no child handle and are reported by Tlps_Value_IsFieldAbsent; an
 * explicit null is a present child whose category is TLPS_VALUE_NULL. Number
 * views preserve the exact source lexeme. Tlps_Value_CopyNumber allocates a
 * NUL-free byte sequence with the document allocator and transfers ownership
 * to the caller, who releases it with Tlps_Allocator_ReleaseBuffer.
 */

TLPS_EXTERN_C_END

#endif
