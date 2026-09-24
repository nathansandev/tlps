#ifndef TLPS_RESOLVER_INTERNAL_H
#define TLPS_RESOLVER_INTERNAL_H

#include "internal.h"
#include "resolver/resolver.h"

typedef struct Tlps_ResolverSymbol
{
    Tlps_TextView name;
    Tlps_AstDeclarationKind kind;
    Tlps_SourceSpan span;
    Tlps_SemanticType *type;
    Tlps_SemanticValue *value;
} Tlps_ResolverSymbol;

typedef struct Tlps_Resolver
{
    Tlps_Arena *arena;
    Tlps_ByteView source;
    Tlps_Limits limits;
    Tlps_SemanticResult *result;
    Tlps_ResolverSymbol *symbols;
    size_t symbol_count;
    size_t symbol_capacity;
    size_t value_nodes;
    size_t value_depth;
    size_t type_nodes;
    size_t type_depth;
    size_t validation_work;
    size_t union_work;
    size_t reference_work;
    size_t total_struct_fields;
    size_t total_enum_members;
    size_t total_union_branches;
    size_t total_array_entries;
    size_t total_map_entries;
    size_t declaration_count;
    size_t current_index;
    Tlps_SemanticDeclaration *current;
    Tlps_SourceSpan next_declaration_span;
} Tlps_Resolver;

void *tlps_semantic_alloc(Tlps_Resolver *resolver, size_t size);
Tlps_Status tlps_semantic_append_pointer(Tlps_Resolver *resolver,
                                         void ***items,
                                         size_t *count,
                                         size_t *capacity,
                                         void *item);
Tlps_Status tlps_semantic_append_view(Tlps_Resolver *resolver,
                                      Tlps_TextView **items,
                                      size_t *count,
                                      Tlps_TextView item);
Tlps_TextView tlps_semantic_format(Tlps_Resolver *resolver,
                                   const char *format,
                                   Tlps_TextView argument);
Tlps_TextView tlps_semantic_path_append(Tlps_Resolver *resolver,
                                        Tlps_TextView path,
                                        Tlps_TextView segment);
Tlps_Bool tlps_semantic_text_equal(Tlps_TextView left,
                                   Tlps_TextView right);
Tlps_TextView tlps_semantic_named_identity(Tlps_Resolver *resolver,
                                           const char *prefix,
                                           Tlps_TextView name);
Tlps_TextView tlps_semantic_composite_identity(Tlps_Resolver *resolver,
                                               Tlps_TypeKind kind,
                                               Tlps_SemanticType **arguments,
                                               size_t argument_count);

Tlps_SemanticType *tlps_semantic_lookup_type(Tlps_Resolver *resolver,
                                             Tlps_TextView name);
Tlps_SemanticValue *tlps_semantic_lookup_value(Tlps_Resolver *resolver,
                                               Tlps_TextView name);
Tlps_Status tlps_semantic_add_type(Tlps_Resolver *resolver,
                                   Tlps_TextView name,
                                   Tlps_SemanticType *type);
Tlps_Status tlps_semantic_add_value(Tlps_Resolver *resolver,
                                    Tlps_TextView name,
                                    Tlps_SemanticValue *value);
Tlps_Status tlps_semantic_add_name(Tlps_Resolver *resolver,
                                   Tlps_TextView name);

Tlps_Status tlps_semantic_add_diagnostic(Tlps_Resolver *resolver,
                                         Tlps_DiagnosticCode code,
                                         Tlps_DiagnosticPhase phase,
                                         Tlps_SourceSpan span,
                                         Tlps_TextView path,
                                         Tlps_TextView message,
                                         Tlps_TextView origin,
                                         Tlps_SemanticDiagnostic **out_diagnostic);
Tlps_Status tlps_semantic_add_related(Tlps_Resolver *resolver,
                                      Tlps_SemanticDiagnostic *diagnostic,
                                      Tlps_SourceSpan span,
                                      Tlps_TextView label);
Tlps_Status tlps_semantic_problem(Tlps_Resolver *resolver,
                                  Tlps_DiagnosticCode code,
                                  Tlps_DiagnosticPhase phase,
                                  Tlps_SourceSpan span,
                                  Tlps_TextView path,
                                  Tlps_TextView message);

Tlps_Status tlps_resolve_type_expr(Tlps_Resolver *resolver,
                                   const Tlps_AstTypeExpr *expression,
                                   Tlps_TextView self_name,
                                   Tlps_SemanticType **out_type);
Tlps_Status tlps_resolve_value(Tlps_Resolver *resolver,
                               const Tlps_AstValue *node,
                               Tlps_SemanticType *expected,
                               Tlps_TextView path,
                               Tlps_SemanticValue **out_value);
Tlps_Status tlps_infer_value(Tlps_Resolver *resolver,
                             Tlps_SemanticValue *value,
                             Tlps_TextView path);
Tlps_Status tlps_validate_value(Tlps_Resolver *resolver,
                                Tlps_SemanticValue *value,
                                Tlps_SemanticType *expected,
                                Tlps_TextView path);

Tlps_SemanticType *tlps_unwrap_alias(Tlps_SemanticType *type);
Tlps_Bool tlps_effective_optional(Tlps_SemanticType *type);
Tlps_Bool tlps_invalid_optional_nested(Tlps_SemanticType *type);
Tlps_Bool tlps_unguarded_self_reference(Tlps_SemanticType *type,
                                        Tlps_TextView self_name);
Tlps_Bool tlps_contains_struct(Tlps_SemanticType *type,
                               Tlps_TextView name);
Tlps_SemanticField *tlps_find_field(Tlps_SemanticStruct *structure,
                                    Tlps_TextView name);

#endif
