#ifndef TLPS_INTERNAL_H
#define TLPS_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "tlps/allocator.h"
#include "tlps/diagnostic.h"
#include "tlps/document.h"
#include "tlps/encode.h"
#include "lexer/lexer.h"
#include "parser/cst.h"
#include "ast/ast.h"
#include "resolver/resolver.h"

#define TLPS_CONTEXT_MAGIC UINT64_C(0x544c505343545831)
#define TLPS_DOCUMENT_MAGIC UINT64_C(0x544c5053444f4331)
#define TLPS_ARENA_MAGIC UINT64_C(0x544c505341524e31)
#define TLPS_ITERATOR_MAGIC UINT64_C(0x544c505349544531)
#define TLPS_DIAGNOSTIC_LIST_MAGIC UINT64_C(0x544c5053444c5331)
#define TLPS_DIAGNOSTIC_MAGIC UINT64_C(0x544c505344494131)
#define TLPS_ALLOCATION_MAGIC UINT64_C(0x544c5053414c4c31)
#define TLPS_ENCODED_BUFFER_MAGIC UINT64_C(0x544c5053454e4331)

#define TLPS_DIAGNOSTIC_TEXT_LIMIT ((size_t)4096u)

typedef struct Tlps_AllocationHeader Tlps_AllocationHeader;
typedef struct Tlps_ArenaBlock Tlps_ArenaBlock;
typedef struct Tlps_Arena Tlps_Arena;

struct Tlps_Context
{
    uint64_t magic;
    Tlps_Context *registry_next;
    Tlps_Allocator allocator;
    Tlps_Limits limits;
};

struct Tlps_ArenaBlock
{
    Tlps_ArenaBlock *next;
    uint8_t *data;
    size_t capacity;
    size_t used;
    size_t alignment;
};

struct Tlps_Arena
{
    uint64_t magic;
    Tlps_Allocator allocator;
    Tlps_ArenaBlock *first;
    Tlps_ArenaBlock *last;
    size_t next_capacity;
};

struct Tlps_Document
{
    uint64_t magic;
    Tlps_Document *registry_next;
    Tlps_Allocator allocator;
    Tlps_Limits limits;
    Tlps_Arena arena;
    Tlps_ByteView source;
    Tlps_Lexer lexer;
    Tlps_Bool lexer_initialized;
    Tlps_SemanticResult *semantic;
    Tlps_SemanticValue *root;
};

struct Tlps_Iterator
{
    uint64_t magic;
    Tlps_Iterator *registry_next;
    Tlps_IteratorKind kind;
    size_t index;
    size_t count;
    const void *owner;
    const Tlps_Document *document;
    Tlps_Allocator allocator;
};

struct Tlps_EncodedBuffer
{
    uint64_t magic;
    Tlps_EncodedBuffer *registry_next;
    Tlps_Allocator allocator;
    Tlps_OwnedBuffer payload;
};

struct Tlps_Diagnostic
{
    uint64_t magic;
    Tlps_DiagnosticList *owner;
    Tlps_DiagnosticInfo info;
    char *message;
    size_t message_size;
    char *path;
    size_t path_size;
    char *origin;
    size_t origin_size;
    Tlps_RelatedSpan *related;
    size_t related_capacity;
};

struct Tlps_DiagnosticList
{
    uint64_t magic;
    Tlps_DiagnosticList *registry_next;
    Tlps_Allocator allocator;
    Tlps_Limits limits;
    Tlps_Diagnostic *records;
    size_t count;
    size_t capacity;
    Tlps_Bool truncated;
};

struct Tlps_AllocationHeader
{
    uint64_t magic;
    Tlps_AllocationHeader *registry_next;
    Tlps_Allocator allocator;
    size_t payload_size;
    size_t total_size;
};

size_t tlps_default_alignment(void);
void tlps_registry_lock(void);
void tlps_registry_unlock(void);
Tlps_Status tlps_size_add(size_t left, size_t right, size_t *out_value);
Tlps_Status tlps_size_mul(size_t left, size_t right, size_t *out_value);
Tlps_Status tlps_align_up(size_t value, size_t alignment, size_t *out_value);

Tlps_Status tlps_allocator_copy(const Tlps_Allocator *source,
                                Tlps_Allocator *out_allocator);
Tlps_Bool tlps_allocator_equal(const Tlps_Allocator *left,
                               const Tlps_Allocator *right);
void *tlps_alloc_raw(const Tlps_Allocator *allocator,
                     size_t size,
                     size_t alignment);
void tlps_dealloc_raw(const Tlps_Allocator *allocator,
                      void *pointer,
                      size_t size,
                      size_t alignment);
void *tlps_realloc_raw(const Tlps_Allocator *allocator,
                       void *pointer,
                       size_t old_size,
                       size_t new_size,
                       size_t alignment);
Tlps_Status tlps_owned_alloc(const Tlps_Allocator *allocator,
                             size_t size,
                             Tlps_OwnedBuffer *out_buffer);
Tlps_Status tlps_owned_release(const Tlps_Allocator *allocator,
                               Tlps_OwnedBuffer *buffer);

Tlps_Status tlps_arena_init(Tlps_Arena *arena,
                            const Tlps_Allocator *allocator);
void tlps_arena_destroy(Tlps_Arena *arena);
Tlps_Status tlps_arena_alloc(Tlps_Arena *arena,
                             size_t size,
                             size_t alignment,
                             void **out_pointer);
Tlps_Status tlps_arena_copy(Tlps_Arena *arena,
                            Tlps_ByteView source,
                            Tlps_ByteView *out_copy);
Tlps_Status tlps_arena_copy_text(Tlps_Arena *arena,
                                 Tlps_TextView source,
                                 Tlps_TextView *out_copy);

Tlps_Status tlps_limits_normalize(const Tlps_Limits *input,
                                  Tlps_Limits *out_limits);
Tlps_Status tlps_limits_write(const Tlps_Limits *limits,
                             Tlps_Limits *out_limits);

Tlps_Bool tlps_context_valid(const Tlps_Context *context);
Tlps_Bool tlps_document_valid(const Tlps_Document *document);
Tlps_Bool tlps_iterator_valid(const Tlps_Iterator *iterator);
Tlps_Bool tlps_diagnostic_list_valid(const Tlps_DiagnosticList *list);
Tlps_Bool tlps_diagnostic_valid(const Tlps_Diagnostic *diagnostic);

Tlps_Status tlps_diagnostic_list_create(const Tlps_Allocator *allocator,
                                        const Tlps_Limits *limits,
                                        Tlps_DiagnosticList **out_list);
Tlps_Status tlps_diagnostic_add(Tlps_DiagnosticList *list,
                                Tlps_DiagnosticCode code,
                                Tlps_DiagnosticSeverity severity,
                                Tlps_DiagnosticPhase phase,
                                Tlps_SourceSpan span,
                                Tlps_TextView message,
                                Tlps_TextView path,
                                Tlps_TextView origin,
                                Tlps_Diagnostic **out_diagnostic);
Tlps_Status tlps_diagnostic_add_related(Tlps_Diagnostic *diagnostic,
                                        Tlps_SourceSpan span,
                                        Tlps_TextView label);

Tlps_Status tlps_document_create_storage(const Tlps_Allocator *allocator,
                                           const Tlps_Limits *limits,
                                           Tlps_ByteView source,
                                           Tlps_Document **out_document);

Tlps_Status tlps_iterator_create(const Tlps_Allocator *allocator,
                                 Tlps_IteratorKind kind,
                                 const void *owner,
                                 const Tlps_Document *document,
                                 size_t count,
                                 Tlps_Iterator **out_iterator);

const Tlps_Document *tlps_value_document(const Tlps_SemanticValue *value);
const Tlps_Document *tlps_type_document(const Tlps_SemanticType *type);
const Tlps_SemanticValue *tlps_value_semantic(const Tlps_Value *value);
const Tlps_SemanticType *tlps_type_semantic(const Tlps_Type *type);
const Tlps_SemanticDeclaration *tlps_declaration_semantic(
    const Tlps_Declaration *declaration);
const Tlps_SemanticField *tlps_field_semantic(const Tlps_Field *field);
const Tlps_SemanticEnumMember *tlps_enum_member_semantic(
    const Tlps_EnumMember *member);
const Tlps_SemanticResult *tlps_schema_semantic(const Tlps_Schema *schema);
Tlps_Value *tlps_value_public(Tlps_SemanticValue *value);
Tlps_Type *tlps_type_public(Tlps_SemanticType *type);
Tlps_Declaration *tlps_declaration_public(Tlps_SemanticDeclaration *declaration);
Tlps_Field *tlps_field_public(Tlps_SemanticField *field);
Tlps_EnumMember *tlps_enum_member_public(Tlps_SemanticEnumMember *member);
Tlps_Schema *tlps_schema_public(Tlps_SemanticResult *result);

Tlps_Status tlps_copy_info(void *out_info,
                           size_t out_size,
                           const void *source,
                           size_t source_size);
Tlps_Status tlps_prepare_record(void *record, size_t complete_size);

#include "number.h"

void tlps_version_fill_abi(Tlps_Version *out_version);
void tlps_version_fill_language_contract(Tlps_Version *out_version);
void tlps_version_fill_public_baseline(Tlps_Version *out_version);
void tlps_version_fill_canonical_format(Tlps_Version *out_version);
const char *tlps_version_language_contract_text(void);
const char *tlps_version_public_baseline_text(void);
const char *tlps_version_canonical_format_text(void);
#endif
