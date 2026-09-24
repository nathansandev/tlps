#ifndef TLPS_DOCUMENT_H
#define TLPS_DOCUMENT_H

#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/diagnostic.h"

TLPS_EXTERN_C_BEGIN

typedef struct Tlps_Limits
{
    uint32_t struct_size;
    uint32_t reserved;
    uint64_t max_input_bytes;
    uint64_t max_output_bytes;
    uint64_t max_tokens;
    uint64_t max_depth;
    uint64_t max_type_depth;
    uint64_t max_type_nodes;
    uint64_t max_declarations;
    uint64_t max_identifier_bytes;
    uint64_t max_struct_fields;
    uint64_t max_map_entries;
    uint64_t max_array_entries;
    uint64_t max_string_bytes;
    uint64_t max_key_bytes;
    uint64_t max_value_nodes;
    uint64_t max_enum_members;
    uint64_t max_union_branches;
    uint64_t max_total_struct_fields;
    uint64_t max_total_enum_members;
    uint64_t max_total_union_branches;
    uint64_t max_total_array_entries;
    uint64_t max_total_map_entries;
    uint64_t max_const_reference_work;
    uint64_t max_reference_work;
    uint64_t max_validation_work;
    uint64_t max_union_work;
    uint64_t max_diagnostics;
    uint64_t max_diagnostic_records;
    uint64_t max_related_spans;
    uint64_t max_conversion_nodes;
    uint64_t max_number_digits;
    int64_t max_number_exponent;
} Tlps_Limits;

typedef struct Tlps_ContextOptions
{
    uint32_t struct_size;
    uint32_t reserved;
    const Tlps_Allocator *allocator;
    const Tlps_Limits *limits;
} Tlps_ContextOptions;

typedef struct Tlps_ParseOptions
{
    uint32_t struct_size;
    uint32_t reserved;
    const Tlps_Limits *limits;
} Tlps_ParseOptions;

typedef Tlps_Status (*Tlps_InputReadFunction)(void *user_data,
                                              uint8_t *destination,
                                              size_t capacity,
                                              size_t *out_length,
                                              Tlps_Bool *out_end);

TLPS_API Tlps_Status Tlps_Limits_Init(Tlps_Limits *limits);
TLPS_API Tlps_Status Tlps_ContextOptions_Init(Tlps_ContextOptions *options);
TLPS_API Tlps_Status Tlps_ParseOptions_Init(Tlps_ParseOptions *options);
TLPS_API Tlps_Status Tlps_Context_Create(const Tlps_ContextOptions *options,
                                         Tlps_Context **out_context);
TLPS_API Tlps_Status Tlps_Context_GetLimits(const Tlps_Context *context,
                                            Tlps_Limits *out_limits);
TLPS_API Tlps_Status Tlps_Context_Release(Tlps_Context *context);

TLPS_API Tlps_Status Tlps_Document_ParseMemory(Tlps_Context *context,
                                               Tlps_ByteView input,
                                               const Tlps_ParseOptions *options,
                                               Tlps_Document **out_document,
                                               Tlps_DiagnosticList **out_diagnostics);
TLPS_API Tlps_Status Tlps_Document_ParseCallback(Tlps_Context *context,
                                                 Tlps_InputReadFunction read,
                                                 void *user_data,
                                                 const Tlps_ParseOptions *options,
                                                 Tlps_Document **out_document,
                                                 Tlps_DiagnosticList **out_diagnostics);
TLPS_API Tlps_Status Tlps_Document_Release(Tlps_Document *document);

TLPS_API Tlps_Status Tlps_Document_Source(const Tlps_Document *document,
                                          Tlps_ByteView *out_source);
TLPS_API Tlps_Status Tlps_Document_Limits(const Tlps_Document *document,
                                          Tlps_Limits *out_limits);
TLPS_API Tlps_Status Tlps_Document_Root(const Tlps_Document *document,
                                        const Tlps_Value **out_value);
TLPS_API Tlps_Status Tlps_Document_Schema(const Tlps_Document *document,
                                          const Tlps_Schema **out_schema);
TLPS_API Tlps_Status Tlps_Document_Value(const Tlps_Document *document,
                                         Tlps_TextView name,
                                         const Tlps_Value **out_value);
TLPS_API Tlps_Status Tlps_Document_Default(const Tlps_Document *document,
                                           const Tlps_Value **out_value);
TLPS_API Tlps_Status Tlps_Document_DefaultName(const Tlps_Document *document,
                                               Tlps_TextView *out_name,
                                               Tlps_Bool *out_present);
TLPS_API Tlps_Status Tlps_Document_NameCount(const Tlps_Document *document,
                                             size_t *out_count);
TLPS_API Tlps_Status Tlps_Document_NameAt(const Tlps_Document *document,
                                          size_t index,
                                          Tlps_TextView *out_name);
TLPS_API Tlps_Status Tlps_Document_NamesBegin(const Tlps_Document *document,
                                              Tlps_Iterator **out_iterator);
TLPS_API Tlps_Status Tlps_Document_DeclarationCount(const Tlps_Document *document,
                                                    size_t *out_count);
TLPS_API Tlps_Status Tlps_Document_DeclarationAt(const Tlps_Document *document,
                                                 size_t index,
                                                 const Tlps_Declaration **out_declaration);
TLPS_API Tlps_Status Tlps_Document_DeclarationsBegin(const Tlps_Document *document,
                                                     Tlps_Iterator **out_iterator);

/*
 * A successful document owns a private copy of all input bytes and immutable
 * semantic storage. All document, value, schema, type, declaration, field,
 * enum-member, and iterator handles obtained from it are borrowed and are
 * valid until the document is released. A failed parse never returns a
 * document. Callback input is copied before the read callback returns; the
 * callback may not retain the destination, must report a nonzero read or end,
 * and is called only on the parsing thread. Context and document release are
 * idempotence-free ownership operations: a null handle is invalid and a
 * released handle must not be reused.
 */

TLPS_EXTERN_C_END

#endif
