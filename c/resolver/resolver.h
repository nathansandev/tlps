#ifndef TLPS_RESOLVER_RESOLVER_H
#define TLPS_RESOLVER_RESOLVER_H

#include "ast/ast.h"
#include "tlps/schema.h"
#include "tlps/value.h"

struct Tlps_Arena;
typedef struct Tlps_Arena Tlps_Arena;

typedef struct Tlps_SemanticType Tlps_SemanticType;
typedef struct Tlps_SemanticValue Tlps_SemanticValue;
typedef struct Tlps_SemanticEntry Tlps_SemanticEntry;
typedef struct Tlps_SemanticField Tlps_SemanticField;
typedef struct Tlps_SemanticStruct Tlps_SemanticStruct;
typedef struct Tlps_SemanticEnum Tlps_SemanticEnum;
typedef struct Tlps_SemanticEnumMember Tlps_SemanticEnumMember;
typedef struct Tlps_SemanticDeclaration Tlps_SemanticDeclaration;

struct Tlps_SemanticType
{
    Tlps_TypeKind kind;
    uint32_t flags;
    Tlps_TextView name;
    Tlps_TextView identity;
    Tlps_TextView canonical;
    Tlps_SemanticType *underlying;
    Tlps_SemanticType *alias;
    Tlps_SemanticType **arguments;
    size_t argument_count;
    Tlps_SemanticType **branches;
    size_t branch_count;
    Tlps_SemanticStruct *structure;
    Tlps_SemanticEnum *enumeration;
    Tlps_Bool mixed;
    Tlps_Bool requires_discriminator;
    Tlps_Bool recursive;
    Tlps_Bool guarded_recursion;
    Tlps_Document *document;
};

struct Tlps_SemanticField
{
    Tlps_TextView name;
    Tlps_SourceSpan span;
    Tlps_SourceSpan name_span;
    Tlps_SemanticType *type;
    Tlps_SemanticValue *default_value;
    Tlps_Bool required;
    Tlps_Bool optional;
    Tlps_Bool has_default;
    Tlps_Bool explicit_type;
};

struct Tlps_SemanticStruct
{
    Tlps_TextView name;
    Tlps_SourceSpan span;
    Tlps_SemanticField **fields;
    size_t field_count;
};

struct Tlps_SemanticEnumMember
{
    Tlps_TextView name;
    Tlps_SourceSpan span;
    Tlps_SourceSpan name_span;
    Tlps_SemanticValue *value;
};

struct Tlps_SemanticEnum
{
    Tlps_TextView name;
    Tlps_SourceSpan span;
    Tlps_SemanticType *underlying;
    Tlps_SemanticEnumMember **members;
    size_t member_count;
};

typedef enum Tlps_SemanticValueState
{
    TLPS_SEMANTIC_EXPLICIT = 0,
    TLPS_SEMANTIC_DEFAULT,
    TLPS_SEMANTIC_FORCED,
    TLPS_SEMANTIC_EXTRA,
    TLPS_SEMANTIC_ABSENT
} Tlps_SemanticValueState;

struct Tlps_SemanticEntry
{
    Tlps_TextView key;
    Tlps_TextView raw_key;
    Tlps_TextView cooked_key;
    Tlps_Bool quoted;
    Tlps_SourceSpan span;
    Tlps_SourceSpan key_span;
    Tlps_SemanticValue *value;
    Tlps_SemanticValueState state;
};

struct Tlps_SemanticValue
{
    Tlps_ValueCategory category;
    Tlps_SourceSpan span;
    Tlps_TextView raw_number;
    Tlps_TextView string_value;
    Tlps_TextView raw_string;
    Tlps_Bool boolean;
    Tlps_SemanticType *type;
    Tlps_SemanticType *declared_type;
    Tlps_SemanticType *dynamic_type;
    Tlps_SemanticValue **children;
    size_t child_count;
    Tlps_SemanticEntry **entries;
    size_t entry_count;
    Tlps_TextView *keys;
    size_t key_count;
    Tlps_Bool *quoted_keys;
    Tlps_SourceSpan *key_spans;
    Tlps_TextView struct_name;
    Tlps_TextView enum_name;
    Tlps_TextView enum_member;
    Tlps_TextView union_branch;
    Tlps_TextView *union_path;
    size_t union_path_count;
    Tlps_TextView discriminator;
    Tlps_SourceSpan discriminator_span;
    Tlps_Bool forced;
    Tlps_Bool extra;
    Tlps_Bool absent;
    Tlps_TextView *absent_fields;
    size_t absent_field_count;
    Tlps_TextView *supplied_fields;
    size_t supplied_field_count;
    Tlps_SemanticEntry **default_entries;
    size_t default_entry_count;
    Tlps_SemanticValueState state;
    Tlps_TextView origin;
    Tlps_TextView reference;
    Tlps_SemanticValue *reference_target;
    Tlps_TextView path;
    Tlps_Document *document;
};

struct Tlps_SemanticDeclaration
{
    size_t index;
    Tlps_DeclarationKind kind;
    Tlps_TextView name;
    Tlps_SourceSpan span;
    Tlps_SourceSpan name_span;
    Tlps_TextView *dependencies;
    size_t dependency_count;
    Tlps_SemanticType *declared_type;
    Tlps_SemanticType *inferred_type;
    Tlps_SemanticValue *value;
    Tlps_SemanticType *alias;
    Tlps_SemanticStruct *structure;
    Tlps_SemanticEnum *enumeration;
    Tlps_SourcePosition reference_position;
};

typedef struct Tlps_SemanticDiagnostic
{
    Tlps_DiagnosticCode code;
    Tlps_DiagnosticPhase phase;
    Tlps_SourceSpan span;
    Tlps_TextView message;
    Tlps_TextView path;
    Tlps_TextView origin;
    Tlps_SourceSpan *related_spans;
    Tlps_TextView *related_labels;
    size_t related_count;
} Tlps_SemanticDiagnostic;

typedef struct Tlps_SemanticResult
{
    Tlps_Document *document;
    Tlps_SemanticDeclaration **declarations;
    size_t declaration_count;
    size_t declaration_capacity;
    Tlps_TextView *names;
    size_t name_count;
    size_t name_capacity;
    Tlps_SemanticType **types;
    Tlps_TextView *type_names;
    size_t type_count;
    size_t type_capacity;
    Tlps_SemanticValue **values;
    Tlps_TextView *value_names;
    size_t value_count;
    size_t value_capacity;
    Tlps_TextView default_name;
    Tlps_SemanticValue *default_value;
    Tlps_SemanticValue *root;
    Tlps_SemanticDiagnostic *diagnostics;
    size_t diagnostic_count;
    size_t diagnostic_capacity;
    Tlps_Bool diagnostics_truncated;
} Tlps_SemanticResult;

Tlps_Status tlps_semantic_resolve(Tlps_Arena *arena,
                                  const Tlps_AstDocument *document,
                                  const Tlps_Limits *limits,
                                  Tlps_SemanticResult *out_result);

Tlps_TextView tlps_semantic_text(const char *value);

const Tlps_SemanticType *tlps_semantic_find_type(
    const Tlps_SemanticResult *result,
    Tlps_TextView name);
const Tlps_SemanticValue *tlps_semantic_find_value(
    const Tlps_SemanticResult *result,
    Tlps_TextView name);

Tlps_SemanticType *tlps_semantic_type_new(Tlps_Arena *arena,
                                          Tlps_TypeKind kind,
                                          Tlps_TextView name,
                                          Tlps_TextView identity);
Tlps_SemanticValue *tlps_semantic_value_new(Tlps_Arena *arena,
                                            Tlps_ValueCategory category);
Tlps_SemanticValue *tlps_semantic_value_clone(Tlps_Arena *arena,
                                              const Tlps_SemanticValue *source);
Tlps_Status tlps_semantic_bind_document(Tlps_SemanticResult *result,
                                        Tlps_Document *document);
void tlps_semantic_unbind_document(Tlps_Document *document);

#endif
