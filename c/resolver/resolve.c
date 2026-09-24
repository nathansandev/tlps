#include "resolver/resolver_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_SourcePosition position_at(const Tlps_Resolver *resolver,
                                       uint64_t offset)
{
    Tlps_SourcePosition position = {0u, 1u, 1u};
    size_t bounded = offset > (uint64_t)resolver->source.length
                         ? resolver->source.length
                         : (size_t)offset;

    (void)Tlps_Source_PositionAt(resolver->source, bounded, &position);
    return position;
}

static Tlps_SourceSpan span_at_byte(const Tlps_Resolver *resolver,
                                    uint64_t offset)
{
    Tlps_SourceSpan span;

    span.start = position_at(resolver, offset);
    span.end = position_at(resolver,
                           offset < (uint64_t)resolver->source.length
                               ? offset + 1u
                               : offset);
    return span;
}

static Tlps_SourceSpan last_byte_span(const Tlps_Resolver *resolver,
                                      Tlps_SourceSpan span)
{
    if (span.end.byte_offset <= span.start.byte_offset)
    {
        return span;
    }
    return span_at_byte(resolver, span.end.byte_offset - 1u);
}

static Tlps_SourceSpan duplicate_union_span(const Tlps_Resolver *resolver,
                                            Tlps_SourceSpan fallback)
{
    return resolver->current != NULL &&
                   resolver->current->kind == TLPS_DECLARATION_TYPE
               ? resolver->current->name_span
               : fallback;
}

static Tlps_Status ensure_type_nodes(Tlps_Resolver *resolver,
                                     Tlps_SourceSpan span,
                                     size_t count)
{
    uint64_t used;
    uint64_t maximum;

    if (resolver == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    used = (uint64_t)resolver->type_nodes;
    maximum = resolver->limits.max_type_nodes;
    if ((uint64_t)count > maximum - used)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            span,
            (Tlps_TextView){NULL, 0u},
            tlps_semantic_text("type node limit exceeded"));
    }
    return TLPS_STATUS_OK;
}

Tlps_TextView tlps_semantic_path_append(Tlps_Resolver *resolver,
                                        Tlps_TextView path,
                                        Tlps_TextView segment)
{
    static const char hex_digits[] = "0123456789abcdef";
    size_t segment_length = segment.length == 0u ? 1u : 0u;
    size_t total_length;
    char *buffer;
    size_t cursor;

    if (resolver == NULL || (path.length != 0u && path.data == NULL) ||
        (segment.length != 0u && segment.data == NULL))
    {
        return (Tlps_TextView){NULL, 0u};
    }
    for (size_t index = 0u; index < segment.length; ++index)
    {
        unsigned char byte = (unsigned char)segment.data[index];
        size_t addition = byte == '~' || byte == '/' ? 2u
                          : byte < 0x20u           ? 6u
                                                   : 1u;

        if (segment_length > SIZE_MAX - addition)
        {
            return (Tlps_TextView){NULL, 0u};
        }
        segment_length += addition;
    }
    if (segment_length > SIZE_MAX - 1u ||
        path.length > SIZE_MAX - segment_length - 1u)
    {
        return (Tlps_TextView){NULL, 0u};
    }
    total_length = path.length + segment_length + 1u;
    if (total_length == SIZE_MAX)
    {
        return (Tlps_TextView){NULL, 0u};
    }
    buffer = (char *)tlps_semantic_alloc(resolver, total_length + 1u);
    if (buffer == NULL)
    {
        return (Tlps_TextView){NULL, 0u};
    }
    if (path.length != 0u)
    {
        memcpy(buffer, path.data, path.length);
    }
    cursor = path.length;
    buffer[cursor++] = '/';
    if (segment.length == 0u)
    {
        buffer[cursor++] = '_';
    }
    else
    {
        for (size_t index = 0u; index < segment.length; ++index)
        {
            unsigned char byte = (unsigned char)segment.data[index];

            if (byte == '~' || byte == '/')
            {
                buffer[cursor++] = '~';
                buffer[cursor++] = byte == '~' ? '0' : '1';
            }
            else if (byte < 0x20u)
            {
                buffer[cursor++] = '\\';
                buffer[cursor++] = 'u';
                buffer[cursor++] = '0';
                buffer[cursor++] = '0';
                buffer[cursor++] = hex_digits[byte >> 4u];
                buffer[cursor++] = hex_digits[byte & 0x0fu];
            }
            else
            {
                buffer[cursor++] = (char)byte;
            }
        }
    }
    buffer[cursor] = '\0';
    return (Tlps_TextView){buffer, cursor};
}

static Tlps_Bool type_identity_equal(const Tlps_SemanticType *left,
                                     const Tlps_SemanticType *right)
{
    return left != NULL && right != NULL &&
                   tlps_semantic_text_equal(left->identity, right->identity) ==
                       TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Status append_semantic_declaration(
    Tlps_Resolver *resolver,
    Tlps_SemanticDeclaration *declaration)
{
    Tlps_SemanticResult *result = resolver->result;
    Tlps_Status status;

    status = tlps_semantic_append_pointer(
        resolver,
        (void ***)&result->declarations,
        &result->declaration_count,
        &result->declaration_capacity,
        declaration);
    return status;
}

static Tlps_Status append_symbol(Tlps_Resolver *resolver,
                                 Tlps_ResolverSymbol symbol)
{
    size_t capacity;
    Tlps_ResolverSymbol *replacement;

    if (resolver->symbol_count == resolver->symbol_capacity)
    {
        capacity = resolver->symbol_capacity == 0u ? 16u : resolver->symbol_capacity;
        if (capacity > SIZE_MAX / 2u ||
            capacity * 2u > SIZE_MAX / sizeof(*replacement))
        {
            return TLPS_STATUS_OVERFLOW;
        }
        capacity *= 2u;
        replacement = (Tlps_ResolverSymbol *)tlps_semantic_alloc(
            resolver, capacity * sizeof(*replacement));
        if (replacement == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (resolver->symbol_count != 0u)
        {
            memcpy(replacement,
                   resolver->symbols,
                   resolver->symbol_count * sizeof(*replacement));
        }
        resolver->symbols = replacement;
        resolver->symbol_capacity = capacity;
    }
    resolver->symbols[resolver->symbol_count] = symbol;
    ++resolver->symbol_count;
    return TLPS_STATUS_OK;
}

static Tlps_ResolverSymbol *find_symbol(Tlps_Resolver *resolver,
                                        Tlps_TextView name)
{
    for (size_t index = 0u; index < resolver->symbol_count; ++index)
    {
        if (tlps_semantic_text_equal(resolver->symbols[index].name, name) ==
            TLPS_TRUE)
        {
            return &resolver->symbols[index];
        }
    }
    return NULL;
}

static Tlps_Bool is_builtin_or_constructor(Tlps_TextView name)
{
    static const char *const names[] = {
        "any", "null", "bool", "string", "number", "int8", "int16",
        "int32", "int64", "uint8", "uint16", "uint32", "uint64",
        "float32", "float64", "array", "map", "tuple", "optional"};

    for (size_t index = 0u; index < sizeof(names) / sizeof(names[0]); ++index)
    {
        Tlps_TextView candidate = tlps_semantic_text(names[index]);
        if (tlps_semantic_text_equal(candidate, name) == TLPS_TRUE)
        {
            return TLPS_TRUE;
        }
    }
    return TLPS_FALSE;
}

Tlps_Status tlps_semantic_add_diagnostic(Tlps_Resolver *resolver,
                                         Tlps_DiagnosticCode code,
                                         Tlps_DiagnosticPhase phase,
                                         Tlps_SourceSpan span,
                                         Tlps_TextView path,
                                         Tlps_TextView message,
                                         Tlps_TextView origin,
                                         Tlps_SemanticDiagnostic **out_diagnostic)
{
    Tlps_SemanticResult *result;
    Tlps_SemanticDiagnostic diagnostic;
    Tlps_SemanticDiagnostic *records;
    size_t capacity;

    if (out_diagnostic != NULL)
    {
        *out_diagnostic = NULL;
    }
    if (resolver == NULL || message.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    result = resolver->result;
    if (result->diagnostics_truncated == TLPS_TRUE)
    {
        return TLPS_STATUS_OK;
    }
    memset(&diagnostic, 0, sizeof(diagnostic));
    diagnostic.code = code;
    diagnostic.phase = phase;
    diagnostic.span = span;
    diagnostic.path = path;
    diagnostic.message = message;
    diagnostic.origin = origin;
    if (result->diagnostic_count >= resolver->limits.max_diagnostics)
    {
        diagnostic.code = TLPS_DIAGNOSTIC_TRUNCATED;
        diagnostic.phase = TLPS_DIAGNOSTIC_PHASE_VALIDATION;
        diagnostic.path = (Tlps_TextView){NULL, 0u};
        diagnostic.message = tlps_semantic_text(
            "diagnostic limit reached; further diagnostics suppressed");
        diagnostic.origin = tlps_semantic_text("diagnostic-limit");
        result->diagnostics_truncated = TLPS_TRUE;
    }
    if (result->diagnostic_count == result->diagnostic_capacity)
    {
        capacity = result->diagnostic_capacity == 0u ? 8u : result->diagnostic_capacity;
        if (capacity > SIZE_MAX / 2u ||
            capacity * 2u > SIZE_MAX / sizeof(*records))
        {
            return TLPS_STATUS_OVERFLOW;
        }
        capacity *= 2u;
        records = (Tlps_SemanticDiagnostic *)tlps_semantic_alloc(
            resolver, capacity * sizeof(*records));
        if (records == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (result->diagnostics != NULL)
        {
            memcpy(records,
                   result->diagnostics,
                   result->diagnostic_count * sizeof(*records));
        }
        result->diagnostics = records;
        result->diagnostic_capacity = capacity;
    }
    result->diagnostics[result->diagnostic_count] = diagnostic;
    if (out_diagnostic != NULL)
    {
        *out_diagnostic = &result->diagnostics[result->diagnostic_count];
    }
    ++result->diagnostic_count;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_add_related(Tlps_Resolver *resolver,
                                      Tlps_SemanticDiagnostic *diagnostic,
                                      Tlps_SourceSpan span,
                                      Tlps_TextView label)
{
    size_t new_count;
    Tlps_SourceSpan *spans;
    Tlps_TextView *labels;

    if (resolver == NULL || diagnostic == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (diagnostic->related_count >= resolver->limits.max_related_spans)
    {
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    new_count = diagnostic->related_count + 1u;
    spans = (Tlps_SourceSpan *)tlps_semantic_alloc(
        resolver, new_count * sizeof(*spans));
    labels = (Tlps_TextView *)tlps_semantic_alloc(
        resolver, new_count * sizeof(*labels));
    if (spans == NULL || labels == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (diagnostic->related_count != 0u)
    {
        memcpy(spans,
               diagnostic->related_spans,
               diagnostic->related_count * sizeof(*spans));
        memcpy(labels,
               diagnostic->related_labels,
               diagnostic->related_count * sizeof(*labels));
    }
    spans[diagnostic->related_count] = span;
    labels[diagnostic->related_count] = label;
    diagnostic->related_spans = spans;
    diagnostic->related_labels = labels;
    diagnostic->related_count = new_count;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_problem(Tlps_Resolver *resolver,
                                  Tlps_DiagnosticCode code,
                                  Tlps_DiagnosticPhase phase,
                                  Tlps_SourceSpan span,
                                  Tlps_TextView path,
                                  Tlps_TextView message)
{
    Tlps_Status status = tlps_semantic_add_diagnostic(resolver,
                                                      code,
                                                      phase,
                                                      span,
                                                      path,
                                                      message,
                                                      tlps_semantic_text("resolver"),
                                                      NULL);
    return status == TLPS_STATUS_OK ? TLPS_STATUS_PARSE_ERROR : status;
}

static Tlps_Status problem_name(Tlps_Resolver *resolver,
                                Tlps_DiagnosticCode code,
                                Tlps_DiagnosticPhase phase,
                                Tlps_SourceSpan span,
                                Tlps_TextView name,
                                const char *message)
{
    (void)name;
    return tlps_semantic_problem(resolver,
                                 code,
                                 phase,
                                 span,
                                 (Tlps_TextView){NULL, 0u},
                                 tlps_semantic_text(message));
}

static Tlps_Status reserve_name(Tlps_Resolver *resolver,
                                Tlps_TextView name,
                                Tlps_AstDeclarationKind kind,
                                Tlps_SourceSpan span)
{
    Tlps_ResolverSymbol *old;
    Tlps_SemanticDiagnostic *diagnostic;
    Tlps_Status status;

    if (name.length == 0u)
    {
        return problem_name(resolver,
                            TLPS_DIAGNOSTIC_INVALID_DECLARATION,
                            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                            span,
                            name,
                            "declaration name is missing");
    }
    if (is_builtin_or_constructor(name) == TLPS_TRUE)
    {
        return problem_name(resolver,
                            kind == TLPS_AST_DECL_TYPE
                                ? TLPS_DIAGNOSTIC_UNKNOWN_TYPE
                                : TLPS_DIAGNOSTIC_RESERVED_NAME,
                            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                            span,
                            name,
                            "declaration name is reserved");
    }
    old = find_symbol(resolver, name);
    if (old != NULL)
    {
        if ((old->kind == TLPS_AST_DECL_STRUCT && kind == TLPS_AST_DECL_CONST) ||
            (old->kind == TLPS_AST_DECL_CONST && kind == TLPS_AST_DECL_STRUCT))
        {
            status = tlps_semantic_add_diagnostic(
                resolver,
                TLPS_DIAGNOSTIC_STRUCT_CONST_CONFLICT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("struct and const names conflict"),
                tlps_semantic_text("resolver"),
                &diagnostic);
        }
        else
        {
            status = tlps_semantic_add_diagnostic(
                resolver,
                TLPS_DIAGNOSTIC_DUPLICATE_DECLARATION,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("duplicate declaration"),
                tlps_semantic_text("resolver"),
                &diagnostic);
        }
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        (void)tlps_semantic_add_related(resolver,
                                        diagnostic,
                                        old->span,
                                        tlps_semantic_text("first declaration"));
        return TLPS_STATUS_PARSE_ERROR;
    }
    return append_symbol(resolver,
                         (Tlps_ResolverSymbol){name, kind, span, NULL, NULL});
}

static Tlps_Status append_field(Tlps_Resolver *resolver,
                                Tlps_SemanticStruct *structure,
                                Tlps_SemanticField *field)
{
    size_t capacity = structure->field_count + 1u;
    Tlps_SemanticField **fields = (Tlps_SemanticField **)tlps_semantic_alloc(
        resolver, capacity * sizeof(*fields));

    if (fields == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (structure->field_count != 0u)
    {
        memcpy(fields,
               structure->fields,
               structure->field_count * sizeof(*fields));
    }
    fields[structure->field_count] = field;
    structure->fields = fields;
    ++structure->field_count;
    return TLPS_STATUS_OK;
}

static Tlps_Status append_member(Tlps_Resolver *resolver,
                                 Tlps_SemanticEnum *enumeration,
                                 Tlps_SemanticEnumMember *member)
{
    size_t capacity = enumeration->member_count + 1u;
    Tlps_SemanticEnumMember **members =
        (Tlps_SemanticEnumMember **)tlps_semantic_alloc(
            resolver, capacity * sizeof(*members));

    if (members == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (enumeration->member_count != 0u)
    {
        memcpy(members,
               enumeration->members,
               enumeration->member_count * sizeof(*members));
    }
    members[enumeration->member_count] = member;
    enumeration->members = members;
    ++enumeration->member_count;
    return TLPS_STATUS_OK;
}

static Tlps_Bool is_union_expression(const Tlps_AstTypeExpr *expression)
{
    return expression != NULL && expression->kind == TLPS_AST_TYPE_UNION
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Status collect_object_leaves(Tlps_Resolver *resolver,
                                         Tlps_SemanticType *type,
                                         Tlps_SemanticType ***leaves,
                                         size_t *count,
                                         size_t *capacity)
{
    if (type == NULL)
    {
        return TLPS_STATUS_OK;
    }
    if (type->kind == TLPS_TYPE_ALIAS)
    {
        Tlps_SemanticType *base = tlps_unwrap_alias(type);
        if (base != NULL && base->kind == TLPS_TYPE_UNION)
        {
            for (size_t index = 0u; index < base->branch_count; ++index)
            {
                Tlps_Status status = collect_object_leaves(
                    resolver,
                    base->branches[index],
                    leaves,
                    count,
                    capacity);
                if (status != TLPS_STATUS_OK) return status;
            }
            return TLPS_STATUS_OK;
        }
    }
    if (type->kind == TLPS_TYPE_UNION)
    {
        for (size_t index = 0u; index < type->branch_count; ++index)
        {
            Tlps_Status status = collect_object_leaves(
                resolver, type->branches[index], leaves, count, capacity);
            if (status != TLPS_STATUS_OK) return status;
        }
        return TLPS_STATUS_OK;
    }
    {
        Tlps_SemanticType *base = tlps_unwrap_alias(type);
        if (base == NULL ||
            (base->kind != TLPS_TYPE_MAP && base->kind != TLPS_TYPE_STRUCT))
        {
            return TLPS_STATUS_OK;
        }
    }
    if (*count == *capacity)
    {
        size_t new_capacity = *capacity == 0u ? 8u : *capacity * 2u;
        Tlps_SemanticType **replacement;
        if (new_capacity < *capacity)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        replacement = (Tlps_SemanticType **)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*replacement));
        if (replacement == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (*count != 0u)
        {
            memcpy(replacement,
                   *leaves,
                   *count * sizeof(*replacement));
        }
        *leaves = replacement;
        *capacity = new_capacity;
    }
    (*leaves)[*count] = type;
    ++*count;
    return TLPS_STATUS_OK;
}

static Tlps_Bool object_overlap(Tlps_SemanticType *left,
                                Tlps_SemanticType *right)
{
    Tlps_SemanticType *a = tlps_unwrap_alias(left);
    Tlps_SemanticType *b = tlps_unwrap_alias(right);

    if (a == NULL || b == NULL)
    {
        return TLPS_FALSE;
    }
    if (a->kind == TLPS_TYPE_MAP && b->kind == TLPS_TYPE_MAP)
    {
        return TLPS_TRUE;
    }
    return a->kind == TLPS_TYPE_STRUCT && b->kind == TLPS_TYPE_STRUCT &&
                   tlps_semantic_text_equal(a->name, b->name) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Status validate_union_shape(Tlps_Resolver *resolver,
                                        Tlps_SemanticType *type,
                                        Tlps_SourceSpan span)
{
    if (type == NULL)
    {
        return TLPS_STATUS_OK;
    }
    if (type->kind == TLPS_TYPE_UNION)
    {
        size_t count = 0u;
        size_t capacity = 0u;
        Tlps_SemanticType **leaves = NULL;
        Tlps_Status leaf_status = collect_object_leaves(resolver,
                                                         type,
                                                         &leaves,
                                                         &count,
                                                         &capacity);
        if (leaf_status != TLPS_STATUS_OK)
        {
            return leaf_status;
        }
        for (size_t left = 0u; left < count; ++left)
        {
            for (size_t right = left + 1u; right < count; ++right)
            {
                if (leaves[left]->name.length != 0u &&
                    leaves[right]->name.length != 0u &&
                    tlps_semantic_text_equal(leaves[left]->name,
                                             leaves[right]->name) == TLPS_TRUE)
                {
                    return tlps_semantic_problem(
                        resolver,
                        TLPS_DIAGNOSTIC_DUPLICATE_UNION_BRANCH,
                        TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                        duplicate_union_span(resolver, span),
                        (Tlps_TextView){NULL, 0u},
                        tlps_semantic_text("duplicate union branch"));
                }
                if (object_overlap(leaves[left], leaves[right]) == TLPS_TRUE)
                {
                    type->requires_discriminator = TLPS_TRUE;
                }
            }
        }
        if (type->requires_discriminator == TLPS_TRUE)
        {
            for (size_t index = 0u; index < count; ++index)
            {
                if (leaves[index]->name.length == 0u)
                {
                    return tlps_semantic_problem(
                        resolver,
                        TLPS_DIAGNOSTIC_DISCRIMINATOR,
                        TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                        span,
                        (Tlps_TextView){NULL, 0u},
                        tlps_semantic_text(
                            "overlapping object union requires named branches"));
                }
            }
        }
    }
    for (size_t index = 0u; index < type->argument_count; ++index)
    {
        Tlps_Status status = validate_union_shape(resolver,
                                                  type->arguments[index],
                                                  span);
        if (status != TLPS_STATUS_OK) return status;
    }
    for (size_t index = 0u; index < type->branch_count; ++index)
    {
        Tlps_Status status = validate_union_shape(resolver,
                                                  type->branches[index],
                                                  span);
        if (status != TLPS_STATUS_OK) return status;
    }
    return TLPS_STATUS_OK;
}

static Tlps_SemanticType *make_named_type(Tlps_Resolver *resolver,
                                          Tlps_TypeKind kind,
                                          Tlps_TextView name)
{
    Tlps_TextView identity = tlps_semantic_named_identity(
        resolver, kind == TLPS_TYPE_STRUCT ? "struct:" :
                 kind == TLPS_TYPE_ENUM ? "enum:" :
                 kind == TLPS_TYPE_ALIAS ? "alias:" : "union:",
        name);
    return tlps_semantic_type_new(resolver->arena, kind, name, identity);
}

Tlps_SemanticType *tlps_unwrap_alias(Tlps_SemanticType *type)
{
    size_t guard = 0u;
    while (type != NULL && type->kind == TLPS_TYPE_ALIAS &&
           type->underlying != NULL && guard++ < 100000u)
    {
        type = type->underlying;
    }
    return type;
}

Tlps_Bool tlps_effective_optional(Tlps_SemanticType *type)
{
    Tlps_SemanticType *base = tlps_unwrap_alias(type);
    return base != NULL && base->kind == TLPS_TYPE_OPTIONAL ? TLPS_TRUE
                                                             : TLPS_FALSE;
}

Tlps_Bool tlps_invalid_optional_nested(Tlps_SemanticType *type)
{
    if (type == NULL) return TLPS_FALSE;
    if (type->kind == TLPS_TYPE_ALIAS)
    {
        return tlps_invalid_optional_nested(type->underlying);
    }
    if (type->kind == TLPS_TYPE_OPTIONAL)
    {
        if (type->argument_count == 0u) return TLPS_FALSE;
        return tlps_effective_optional(type->arguments[0]) == TLPS_TRUE ||
                       tlps_invalid_optional_nested(type->arguments[0]) == TLPS_TRUE
                   ? TLPS_TRUE
                   : TLPS_FALSE;
    }
    for (size_t index = 0u; index < type->argument_count; ++index)
    {
        if (tlps_effective_optional(type->arguments[index]) == TLPS_TRUE ||
            tlps_invalid_optional_nested(type->arguments[index]) == TLPS_TRUE)
        {
            return TLPS_TRUE;
        }
    }
    for (size_t index = 0u; index < type->branch_count; ++index)
    {
        if (tlps_effective_optional(type->branches[index]) == TLPS_TRUE ||
            tlps_invalid_optional_nested(type->branches[index]) == TLPS_TRUE)
        {
            return TLPS_TRUE;
        }
    }
    return TLPS_FALSE;
}

Tlps_Bool tlps_contains_struct(Tlps_SemanticType *type,
                               Tlps_TextView name)
{
    if (type == NULL) return TLPS_FALSE;
    if (type->kind == TLPS_TYPE_ALIAS &&
        tlps_contains_struct(type->underlying, name) == TLPS_TRUE)
    {
        return TLPS_TRUE;
    }
    if (type->kind == TLPS_TYPE_STRUCT &&
        tlps_semantic_text_equal(type->name, name) == TLPS_TRUE)
    {
        return TLPS_TRUE;
    }
    for (size_t index = 0u; index < type->argument_count; ++index)
    {
        if (tlps_contains_struct(type->arguments[index], name) == TLPS_TRUE)
            return TLPS_TRUE;
    }
    for (size_t index = 0u; index < type->branch_count; ++index)
    {
        if (tlps_contains_struct(type->branches[index], name) == TLPS_TRUE)
            return TLPS_TRUE;
    }
    return TLPS_FALSE;
}

static Tlps_Bool unguarded_visit(Tlps_SemanticType *type,
                                 Tlps_TextView name,
                                 Tlps_Bool guarded)
{
    if (type == NULL) return TLPS_FALSE;
    if (type->kind == TLPS_TYPE_ALIAS)
    {
        return unguarded_visit(type->underlying, name, guarded);
    }
    if (type->kind == TLPS_TYPE_STRUCT &&
        tlps_semantic_text_equal(type->name, name) == TLPS_TRUE)
    {
        return guarded == TLPS_FALSE ? TLPS_TRUE : TLPS_FALSE;
    }
    if (type->kind == TLPS_TYPE_ARRAY || type->kind == TLPS_TYPE_MAP ||
        type->kind == TLPS_TYPE_OPTIONAL)
    {
        for (size_t index = 0u; index < type->argument_count; ++index)
        {
            if (unguarded_visit(type->arguments[index], name, TLPS_TRUE) == TLPS_TRUE)
                return TLPS_TRUE;
        }
        return TLPS_FALSE;
    }
    if (type->kind == TLPS_TYPE_UNION)
    {
        Tlps_Bool has_null = TLPS_FALSE;
        for (size_t index = 0u; index < type->branch_count; ++index)
        {
            if (tlps_unwrap_alias(type->branches[index]) != NULL &&
                tlps_unwrap_alias(type->branches[index])->kind == TLPS_TYPE_NULL)
            {
                has_null = TLPS_TRUE;
            }
        }
        for (size_t index = 0u; index < type->branch_count; ++index)
        {
            if (unguarded_visit(type->branches[index],
                                name,
                                guarded == TLPS_TRUE || has_null == TLPS_TRUE) ==
                TLPS_TRUE)
            {
                return TLPS_TRUE;
            }
        }
        return TLPS_FALSE;
    }
    for (size_t index = 0u; index < type->argument_count; ++index)
    {
        if (unguarded_visit(type->arguments[index], name, guarded) == TLPS_TRUE)
            return TLPS_TRUE;
    }
    return TLPS_FALSE;
}

Tlps_Bool tlps_unguarded_self_reference(Tlps_SemanticType *type,
                                        Tlps_TextView self_name)
{
    return unguarded_visit(type, self_name, TLPS_FALSE);
}

Tlps_SemanticField *tlps_find_field(Tlps_SemanticStruct *structure,
                                    Tlps_TextView name)
{
    if (structure == NULL) return NULL;
    for (size_t index = 0u; index < structure->field_count; ++index)
    {
        if (tlps_semantic_text_equal(structure->fields[index]->name, name) ==
            TLPS_TRUE)
        {
            return structure->fields[index];
        }
    }
    return NULL;
}

Tlps_Status tlps_resolve_type_expr(Tlps_Resolver *resolver,
                                   const Tlps_AstTypeExpr *expression,
                                   Tlps_TextView self_name,
                                   Tlps_SemanticType **out_type)
{
    Tlps_SemanticType *result = NULL;
    Tlps_Status status;

    if (out_type == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_type = NULL;
    if (expression == NULL)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_UNKNOWN_TYPE,
                                     TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                                     (Tlps_SourceSpan){{0u, 1u, 1u}, {0u, 1u, 1u}},
                                     (Tlps_TextView){NULL, 0u},
                                     tlps_semantic_text("missing type expression"));
    }
    if (expression->kind == TLPS_AST_TYPE_ERROR || expression->error.data != NULL)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     expression->span,
                                     (Tlps_TextView){NULL, 0u},
                                     expression->error.data == NULL
                                         ? tlps_semantic_text("malformed type expression")
                                         : expression->error);
    }
    ++resolver->type_nodes;
    if (resolver->type_nodes > resolver->limits.max_type_nodes)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_LIMIT,
                                     TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                                     expression->span,
                                     (Tlps_TextView){NULL, 0u},
                                     tlps_semantic_text("type node limit exceeded"));
    }
    ++resolver->type_depth;
    if (resolver->type_depth > resolver->limits.max_type_depth)
    {
        --resolver->type_depth;
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            expression->span,
            (Tlps_TextView){NULL, 0u},
            tlps_semantic_text("maximum type expression depth exceeded"));
    }
    if (expression->kind == TLPS_AST_TYPE_NAME)
    {
        result = tlps_semantic_lookup_type(resolver, expression->name);
        if (result == NULL)
        {
            --resolver->type_depth;
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_UNKNOWN_TYPE,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                expression->name_span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("unknown type"));
        }
    }
    else if (expression->kind == TLPS_AST_TYPE_UNION)
    {
        size_t branch_count = 0u;
        Tlps_SemanticType **branches = NULL;
        size_t branch_capacity = 0u;
        status = ensure_type_nodes(resolver,
                                   expression->span,
                                   expression->branch_count);
        if (status != TLPS_STATUS_OK)
        {
            --resolver->type_depth;
            return status;
        }
        for (size_t index = 0u; index < expression->branch_count; ++index)
        {
            Tlps_SemanticType *branch = NULL;
            status = tlps_resolve_type_expr(resolver,
                                            expression->branches[index],
                                            self_name,
                                            &branch);
            if (status != TLPS_STATUS_OK)
            {
                --resolver->type_depth;
                return status;
            }
            if (branch != NULL && branch->kind == TLPS_TYPE_UNION &&
                branch->name.length == 0u)
            {
                for (size_t child = 0u; child < branch->branch_count; ++child)
                {
                    status = tlps_semantic_append_pointer(
                        resolver,
                        (void ***)&branches,
                        &branch_count,
                        &branch_capacity,
                        branch->branches[child]);
                    if (status != TLPS_STATUS_OK)
                    {
                        --resolver->type_depth;
                        return status;
                    }
                }
            }
            else
            {
                status = tlps_semantic_append_pointer(
                    resolver,
                    (void ***)&branches,
                    &branch_count,
                    &branch_capacity,
                    branch);
                if (status != TLPS_STATUS_OK)
                {
                    --resolver->type_depth;
                    return status;
                }
            }
        }
        if (branch_count == 0u)
        {
            --resolver->type_depth;
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_UNKNOWN_TYPE,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                expression->span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("union has no branches"));
        }
        if (branch_count == 1u)
        {
            result = branches[0];
        }
        else
        {
            if (branch_count > resolver->limits.max_union_branches)
            {
                Tlps_SourceSpan overflow_span = expression->span;
                if (expression->branches != NULL &&
                    resolver->limits.max_union_branches <
                        (uint64_t)expression->branch_count &&
                    expression->branches[resolver->limits.max_union_branches] !=
                        NULL)
                {
                    overflow_span =
                        expression->branches[resolver->limits.max_union_branches]
                            ->span;
                }
                --resolver->type_depth;
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_LIMIT,
                    TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                    overflow_span,
                    (Tlps_TextView){NULL, 0u},
                    tlps_semantic_text("union branch limit exceeded"));
            }
            result = tlps_semantic_type_new(
                resolver->arena,
                TLPS_TYPE_UNION,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_composite_identity(resolver,
                                                 TLPS_TYPE_UNION,
                                                 branches,
                                                 branch_count));
            if (result == NULL) status = TLPS_STATUS_OUT_OF_MEMORY;
            if (result == NULL)
            {
                --resolver->type_depth;
                return status;
            }
            result->branches = branches;
            result->branch_count = branch_count;
            resolver->total_union_branches += branch_count;
            if (resolver->total_union_branches >
                resolver->limits.max_total_union_branches)
            {
                --resolver->type_depth;
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_LIMIT,
                    TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                    expression->span,
                    (Tlps_TextView){NULL, 0u},
                    tlps_semantic_text("total union branch limit exceeded"));
            }
            for (size_t left = 0u; left < branch_count; ++left)
            {
                for (size_t right = left + 1u; right < branch_count; ++right)
                {
                    if (type_identity_equal(branches[left], branches[right]) == TLPS_TRUE)
                    {
                        --resolver->type_depth;
                        return tlps_semantic_problem(
                            resolver,
                            TLPS_DIAGNOSTIC_DUPLICATE_UNION_BRANCH,
                            TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                            duplicate_union_span(resolver, expression->span),
                            (Tlps_TextView){NULL, 0u},
                            tlps_semantic_text("duplicate union branch"));
                    }
                }
            }
            status = validate_union_shape(resolver, result, expression->span);
            if (status != TLPS_STATUS_OK)
            {
                --resolver->type_depth;
                return status;
            }
        }
    }
    else if (expression->kind == TLPS_AST_TYPE_CONSTRUCTOR)
    {
        Tlps_TypeKind kind;
        if (tlps_semantic_text_equal(expression->name, tlps_semantic_text("array")) == TLPS_TRUE)
            kind = TLPS_TYPE_ARRAY;
        else if (tlps_semantic_text_equal(expression->name, tlps_semantic_text("map")) == TLPS_TRUE)
            kind = TLPS_TYPE_MAP;
        else if (tlps_semantic_text_equal(expression->name, tlps_semantic_text("tuple")) == TLPS_TRUE)
            kind = TLPS_TYPE_TUPLE;
        else if (tlps_semantic_text_equal(expression->name, tlps_semantic_text("optional")) == TLPS_TRUE)
            kind = TLPS_TYPE_OPTIONAL;
        else
        {
            --resolver->type_depth;
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_UNKNOWN_TYPE,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                expression->name_span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("unknown type constructor"));
        }
        if ((kind != TLPS_TYPE_TUPLE && expression->arg_count != 1u) ||
            (kind == TLPS_TYPE_TUPLE && expression->arg_count == 0u))
        {
            --resolver->type_depth;
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_TYPE_ARITY,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                last_byte_span(resolver, expression->span),
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("invalid type constructor arity"));
        }
        status = ensure_type_nodes(resolver,
                                   expression->span,
                                   expression->arg_count);
        if (status != TLPS_STATUS_OK)
        {
            --resolver->type_depth;
            return status;
        }
        result = tlps_semantic_type_new(
            resolver->arena,
            kind,
            (Tlps_TextView){NULL, 0u},
            (Tlps_TextView){NULL, 0u});
        if (result == NULL)
        {
            --resolver->type_depth;
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        result->argument_count = expression->arg_count;
        result->arguments = (Tlps_SemanticType **)tlps_semantic_alloc(
            resolver, result->argument_count * sizeof(*result->arguments));
        if (result->arguments == NULL)
        {
            --resolver->type_depth;
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        for (size_t index = 0u; index < result->argument_count; ++index)
        {
            status = tlps_resolve_type_expr(resolver,
                                            expression->args[index],
                                            self_name,
                                            &result->arguments[index]);
            if (status != TLPS_STATUS_OK)
            {
                --resolver->type_depth;
                return status;
            }
        }
        if (kind == TLPS_TYPE_OPTIONAL &&
            tlps_effective_optional(result->arguments[0]) == TLPS_TRUE)
        {
            --resolver->type_depth;
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_INVALID_OPTIONAL,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                expression->args != NULL && expression->args[0] != NULL
                    ? last_byte_span(resolver, expression->args[0]->span)
                    : expression->span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("optional cannot contain optional"));
        }
        result->identity = tlps_semantic_composite_identity(
            resolver, kind, result->arguments, result->argument_count);
        result->canonical = result->identity;
    }
    else
    {
        --resolver->type_depth;
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_UNKNOWN_TYPE,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            expression->span,
            (Tlps_TextView){NULL, 0u},
            tlps_semantic_text("unknown type expression"));
    }
    --resolver->type_depth;
    (void)self_name;
    *out_type = result;
    return TLPS_STATUS_OK;
}

static Tlps_Status add_type_dependency(Tlps_Resolver *resolver,
                                       Tlps_SemanticDeclaration *declaration,
                                       Tlps_SemanticType *type)
{
    if (type == NULL)
    {
        return TLPS_STATUS_OK;
    }
    if (type->name.length != 0u &&
        is_builtin_or_constructor(type->name) == TLPS_FALSE)
    {
        Tlps_Bool seen = TLPS_FALSE;

        for (size_t index = 0u; index < declaration->dependency_count; ++index)
        {
            if (tlps_semantic_text_equal(declaration->dependencies[index],
                                         type->name) == TLPS_TRUE)
            {
                seen = TLPS_TRUE;
                break;
            }
        }
        if (seen == TLPS_FALSE)
        {
            Tlps_Status status = tlps_semantic_append_view(
                resolver,
                &declaration->dependencies,
                &declaration->dependency_count,
                type->name);
            if (status != TLPS_STATUS_OK) return status;
        }
    }
    for (size_t index = 0u; index < type->argument_count; ++index)
    {
        Tlps_Status status = add_type_dependency(resolver,
                                                 declaration,
                                                 type->arguments[index]);
        if (status != TLPS_STATUS_OK) return status;
    }
    for (size_t index = 0u; index < type->branch_count; ++index)
    {
        Tlps_Status status = add_type_dependency(resolver,
                                                 declaration,
                                                 type->branches[index]);
        if (status != TLPS_STATUS_OK) return status;
    }
    return add_type_dependency(resolver, declaration, type->underlying);
}

static Tlps_Status resolve_struct_field(Tlps_Resolver *resolver,
                                        Tlps_SemanticType *struct_type,
                                        Tlps_SemanticStruct *structure,
                                        const Tlps_AstStructField *source)
{
    Tlps_SemanticType *field_type = NULL;
    Tlps_SemanticValue *default_value = NULL;
    Tlps_SemanticField *field;
    Tlps_TextView field_path;
    Tlps_Status status;

    if (source == NULL)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_INVALID_DECLARATION,
            TLPS_DIAGNOSTIC_PHASE_SYNTAX,
            structure->span,
            (Tlps_TextView){NULL, 0u},
            tlps_semantic_text("nil struct field"));
    }
    if (source->error.data != NULL)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     source->span,
                                     source->name,
                                     source->error);
    }
    field_path = tlps_semantic_path_append(
        resolver, tlps_semantic_text("/types"), structure->name);
    if (field_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    field_path = tlps_semantic_path_append(
        resolver, field_path, tlps_semantic_text("fields"));
    if (field_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    field_path = tlps_semantic_path_append(resolver, field_path, source->name);
    if (field_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    if (source->name.length > resolver->limits.max_identifier_bytes)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            source->name_span,
            field_path,
            tlps_semantic_text("struct field name length exceeds configured limit"));
    }
    if (tlps_find_field(structure, source->name) != NULL)
    {
        Tlps_SemanticDiagnostic *diagnostic = NULL;
        status = tlps_semantic_add_diagnostic(
            resolver,
            TLPS_DIAGNOSTIC_DUPLICATE_FIELD,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            source->name_span,
            field_path,
            tlps_semantic_text("duplicate struct field"),
            tlps_semantic_text("resolver"),
            &diagnostic);
        if (status != TLPS_STATUS_OK) return status;
        (void)diagnostic;
        return TLPS_STATUS_PARSE_ERROR;
    }
    if (structure->field_count >= resolver->limits.max_struct_fields)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            source->span,
            field_path,
            tlps_semantic_text("struct field limit exceeded"));
    }
    ++resolver->total_struct_fields;
    if (resolver->total_struct_fields > resolver->limits.max_total_struct_fields)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            source->span,
            field_path,
            tlps_semantic_text("total struct field limit exceeded"));
    }
    if (source->has_explicit_type == TLPS_TRUE)
    {
        status = tlps_resolve_type_expr(resolver,
                                        source->type,
                                        structure->name,
                                        &field_type);
        if (status != TLPS_STATUS_OK) return status;
        if (tlps_invalid_optional_nested(field_type) == TLPS_TRUE)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_INVALID_OPTIONAL,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                source->name_span,
                field_path,
                tlps_semantic_text(
                    "optional may only be the outermost type of a struct field"));
        }
    }
    if (source->default_value != NULL &&
        field_type != NULL && tlps_effective_optional(field_type) == TLPS_TRUE)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_INVALID_OPTIONAL,
            TLPS_DIAGNOSTIC_PHASE_VALIDATION,
            source->name_span,
            field_path,
            tlps_semantic_text("optional field cannot have a default"));
    }
    if (source->default_value != NULL)
    {
        status = tlps_resolve_value(resolver,
                                    source->default_value,
                                    field_type,
                                    field_path,
                                    &default_value);
        if (status != TLPS_STATUS_OK) return status;
        if (field_type == NULL)
        {
            field_type = default_value == NULL ? NULL : default_value->type;
        }
    }
    if (field_type == NULL)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_STRUCT_FIELD_STATE,
            TLPS_DIAGNOSTIC_PHASE_VALIDATION,
            source->name_span,
            field_path,
            tlps_semantic_text("struct field must have a type or default"));
    }
    if (tlps_unguarded_self_reference(field_type, structure->name) == TLPS_TRUE)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_RECURSION,
            TLPS_DIAGNOSTIC_PHASE_VALIDATION,
            source->name_span,
            field_path,
            tlps_semantic_text("unguarded self-reference in struct field"));
    }
    if (tlps_contains_struct(field_type, structure->name) == TLPS_TRUE)
    {
        struct_type->recursive = TLPS_TRUE;
        struct_type->guarded_recursion = TLPS_TRUE;
    }
    field = (Tlps_SemanticField *)tlps_semantic_alloc(resolver, sizeof(*field));
    if (field == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    field->name = source->name;
    field->span = source->span;
    field->name_span = source->name_span;
    field->type = field_type;
    field->default_value = default_value;
    field->has_default = default_value != NULL ? TLPS_TRUE : TLPS_FALSE;
    field->optional = tlps_effective_optional(field_type);
    field->required = default_value == NULL && field->optional == TLPS_FALSE
                          ? TLPS_TRUE
                          : TLPS_FALSE;
    field->explicit_type = source->has_explicit_type;
    return append_field(resolver, structure, field);
}

static Tlps_Bool semantic_values_equal(Tlps_Resolver *resolver,
                                       const Tlps_SemanticValue *left,
                                       const Tlps_SemanticValue *right)
{
    Tlps_Bool equal = TLPS_FALSE;

    if (left == NULL || right == NULL || left->category != right->category)
    {
        return TLPS_FALSE;
    }
    switch (left->category)
    {
    case TLPS_VALUE_NULL:
        return TLPS_TRUE;
    case TLPS_VALUE_BOOL:
        return left->boolean == right->boolean ? TLPS_TRUE : TLPS_FALSE;
    case TLPS_VALUE_STRING:
        return tlps_semantic_text_equal(left->string_value,
                                        right->string_value);
    case TLPS_VALUE_NUMBER:
        if (Tlps_Number_EqualWithLimits(left->raw_number,
                                        right->raw_number,
                                        &resolver->limits,
                                        &equal) != TLPS_STATUS_OK)
        {
            return TLPS_FALSE;
        }
        return equal;
    default:
        return TLPS_FALSE;
    }
}

static Tlps_Status resolve_enum_member(Tlps_Resolver *resolver,
                                       Tlps_SemanticEnum *enumeration,
                                       const Tlps_AstEnumMember *source)
{
    Tlps_SemanticValue *value = NULL;
    Tlps_SemanticEnumMember *member;
    Tlps_TextView member_path;
    Tlps_Status status;

    if (source == NULL || source->value == NULL || source->error.data != NULL)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     source == NULL ? enumeration->span : source->span,
                                     (Tlps_TextView){NULL, 0u},
                                     tlps_semantic_text("malformed enum member"));
    }
    member_path = tlps_semantic_path_append(
        resolver, tlps_semantic_text("/types"), enumeration->name);
    if (member_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    member_path = tlps_semantic_path_append(
        resolver, member_path, tlps_semantic_text("members"));
    if (member_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    member_path = tlps_semantic_path_append(resolver, member_path, source->name);
    if (member_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    if (enumeration->member_count >= resolver->limits.max_enum_members)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            source->span,
            member_path,
            tlps_semantic_text("enum member limit exceeded"));
    }
    for (size_t index = 0u; index < enumeration->member_count; ++index)
    {
        if (tlps_semantic_text_equal(enumeration->members[index]->name,
                                     source->name) == TLPS_TRUE)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_DUPLICATE_ENUM_MEMBER,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                source->name_span,
                member_path,
                tlps_semantic_text("duplicate enum member"));
        }
    }
    status = tlps_resolve_value(resolver,
                                source->value,
                                enumeration->underlying,
                                member_path,
                                &value);
    if (status != TLPS_STATUS_OK) return status;
    /* Enum member literals do not retain inherited validation declared_type. */
    if (value != NULL)
    {
        value->declared_type = NULL;
    }
    for (size_t index = 0u; index < enumeration->member_count; ++index)
    {
        if (semantic_values_equal(resolver,
                                  enumeration->members[index]->value,
                                  value) == TLPS_TRUE)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_ENUM,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                source->name_span,
                member_path,
                tlps_semantic_text("duplicate enum value"));
        }
    }
    member = (Tlps_SemanticEnumMember *)tlps_semantic_alloc(resolver,
                                                            sizeof(*member));
    if (member == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    member->name = source->name;
    member->span = source->span;
    member->name_span = source->name_span;
    member->value = value;
    return append_member(resolver, enumeration, member);
}

static Tlps_Status resolve_declaration(Tlps_Resolver *resolver,
                                       size_t index,
                                       const Tlps_AstDeclaration *source)
{
    Tlps_SemanticDeclaration *declaration;
    Tlps_Status status;

    declaration = (Tlps_SemanticDeclaration *)tlps_semantic_alloc(
        resolver, sizeof(*declaration));
    if (declaration == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    declaration->index = index;
    declaration->name = source->name;
    declaration->span = source->span;
    declaration->name_span = source->name_span;
    declaration->kind = (Tlps_DeclarationKind)(source->kind + 1);
    status = append_semantic_declaration(resolver, declaration);
    if (status != TLPS_STATUS_OK) return status;
    resolver->current = declaration;
    resolver->current_index = index;
    if (source->error.data != NULL || source->kind == TLPS_AST_DECL_ERROR)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     source->span,
                                     source->name,
                                     source->error.data == NULL
                                         ? tlps_semantic_text("malformed declaration")
                                         : source->error);
    }
    switch (source->kind)
    {
    case TLPS_AST_DECL_TYPE:
    {
        Tlps_SemanticType *underlying = NULL;
        Tlps_SemanticType *named;
        status = reserve_name(resolver,
                              source->name,
                              source->kind,
                              source->name_span);
        if (status != TLPS_STATUS_OK) return status;
        status = tlps_resolve_type_expr(resolver,
                                        source->alias,
                                        (Tlps_TextView){NULL, 0u},
                                        &underlying);
        if (status != TLPS_STATUS_OK) return status;
        if (is_union_expression(source->alias) == TLPS_TRUE)
        {
            named = make_named_type(resolver, TLPS_TYPE_UNION, source->name);
            if (named == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            named->branch_count = underlying->branch_count;
            named->branches = underlying->branches;
            status = validate_union_shape(resolver, named, source->span);
            if (status != TLPS_STATUS_OK) return status;
        }
        else
        {
            named = make_named_type(resolver, TLPS_TYPE_ALIAS, source->name);
            if (named == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            named->underlying = underlying;
            named->alias = underlying;
            named->requires_discriminator = underlying->requires_discriminator;
        }
        declaration->declared_type = underlying;
        declaration->inferred_type = named;
        declaration->alias = named;
        status = tlps_semantic_add_type(resolver, source->name, named);
        if (status != TLPS_STATUS_OK) return status;
        return add_type_dependency(resolver, declaration, underlying);
    }
    case TLPS_AST_DECL_STRUCT:
    {
        Tlps_SemanticType *type;
        Tlps_SemanticStruct *structure;
        status = reserve_name(resolver,
                              source->name,
                              source->kind,
                              source->name_span);
        if (status != TLPS_STATUS_OK) return status;
        type = make_named_type(resolver, TLPS_TYPE_STRUCT, source->name);
        structure = (Tlps_SemanticStruct *)tlps_semantic_alloc(resolver,
                                                               sizeof(*structure));
        if (type == NULL || structure == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        structure->name = source->name;
        structure->span = source->span;
        type->structure = structure;
        declaration->structure = structure;
        declaration->inferred_type = type;
        status = tlps_semantic_add_type(resolver, source->name, type);
        if (status != TLPS_STATUS_OK) return status;
        for (size_t field = 0u; field < source->field_count; ++field)
        {
            status = resolve_struct_field(resolver,
                                          type,
                                          structure,
                                          source->fields[field]);
            if (status != TLPS_STATUS_OK) return status;
        }
        return TLPS_STATUS_OK;
    }
    case TLPS_AST_DECL_ENUM:
    {
        Tlps_SemanticType *underlying = NULL;
        Tlps_SemanticType *type;
        Tlps_SemanticEnum *enumeration;
        Tlps_SemanticType *base;
        status = reserve_name(resolver,
                              source->name,
                              source->kind,
                              source->name_span);
        if (status != TLPS_STATUS_OK) return status;
        status = tlps_resolve_type_expr(resolver,
                                        source->enum_base,
                                        (Tlps_TextView){NULL, 0u},
                                        &underlying);
        if (status != TLPS_STATUS_OK) return status;
        base = tlps_unwrap_alias(underlying);
        if (base == NULL ||
            (base->kind != TLPS_TYPE_STRING && base->kind != TLPS_TYPE_INT8 &&
             base->kind != TLPS_TYPE_INT16 && base->kind != TLPS_TYPE_INT32 &&
             base->kind != TLPS_TYPE_INT64 && base->kind != TLPS_TYPE_UINT8 &&
             base->kind != TLPS_TYPE_UINT16 && base->kind != TLPS_TYPE_UINT32 &&
             base->kind != TLPS_TYPE_UINT64))
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_ENUM,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                source->name_span,
                source->name,
                tlps_semantic_text("invalid enum underlying type"));
        }
        type = make_named_type(resolver, TLPS_TYPE_ENUM, source->name);
        enumeration = (Tlps_SemanticEnum *)tlps_semantic_alloc(resolver,
                                                               sizeof(*enumeration));
        if (type == NULL || enumeration == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        enumeration->name = source->name;
        enumeration->span = source->span;
        enumeration->underlying = underlying;
        type->underlying = underlying;
        type->enumeration = enumeration;
        declaration->enumeration = enumeration;
        declaration->declared_type = underlying;
        declaration->inferred_type = type;
        resolver->total_enum_members += source->enum_member_count;
        if (resolver->total_enum_members > resolver->limits.max_total_enum_members)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                source->span,
                source->name,
                tlps_semantic_text("total enum member limit exceeded"));
        }
        status = tlps_semantic_add_type(resolver, source->name, type);
        if (status != TLPS_STATUS_OK) return status;
        for (size_t member = 0u; member < source->enum_member_count; ++member)
        {
            status = resolve_enum_member(resolver,
                                         enumeration,
                                         source->enum_members[member]);
            if (status != TLPS_STATUS_OK) return status;
        }
        return TLPS_STATUS_OK;
    }
    case TLPS_AST_DECL_CONST:
    {
        Tlps_SemanticType *declared = NULL;
        Tlps_SemanticValue *value = NULL;
        Tlps_TextView value_path;
        status = reserve_name(resolver,
                              source->name,
                              source->kind,
                              source->name_span);
        if (status != TLPS_STATUS_OK) return status;
        value_path = tlps_semantic_path_append(
            resolver, tlps_semantic_text("/values"), source->name);
        if (value_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        if (source->has_explicit_type == TLPS_TRUE)
        {
            status = tlps_resolve_type_expr(resolver,
                                            source->type,
                                            (Tlps_TextView){NULL, 0u},
                                            &declared);
            if (status != TLPS_STATUS_OK) return status;
            if (tlps_effective_optional(declared) == TLPS_TRUE ||
                tlps_invalid_optional_nested(declared) == TLPS_TRUE)
            {
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_INVALID_OPTIONAL,
                    TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                    source->name_span,
                    source->name,
                    tlps_semantic_text(
                        "optional type is only valid for an outer struct field"));
            }
        }
        declaration->declared_type = declared;
        status = tlps_resolve_value(resolver,
                                    source->value,
                                    declared,
                                    value_path,
                                    &value);
        if (status != TLPS_STATUS_OK) return status;
        declaration->value = value;
        declaration->inferred_type = value == NULL ? NULL : value->type;
        status = tlps_semantic_add_value(resolver, source->name, value);
        if (status != TLPS_STATUS_OK) return status;
        status = tlps_semantic_add_name(resolver, source->name);
        if (status != TLPS_STATUS_OK) return status;
        if (value != NULL && value->reference.length != 0u)
        {
            declaration->reference_position = position_at(
                resolver, value->span.start.byte_offset);
            /* Direct const references retain origin on the declaration value. */
            value->origin = tlps_semantic_text("const reference");
        }
        /* Explicit const type annotations are not declaration dependencies. */
        return TLPS_STATUS_OK;
    }
    case TLPS_AST_DECL_DEFAULT:
    {
        Tlps_SemanticValue *target;
        declaration->kind = TLPS_DECLARATION_DEFAULT;
        if (index + 1u != resolver->declaration_count)
        {
            Tlps_SourceSpan span = resolver->next_declaration_span;
            if (span.start.byte_offset == 0u && span.end.byte_offset == 0u)
                span = source->span;
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_DEFAULT_TARGET,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                span,
                source->name,
                tlps_semantic_text("default declaration must be final"));
        }
        target = tlps_semantic_lookup_value(resolver, source->name);
        if (target == NULL)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_DEFAULT_TARGET,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                source->name_span,
                source->name,
                tlps_semantic_text("default target must refer to an earlier const"));
        }
        declaration->dependencies = NULL;
        declaration->dependency_count = 0u;
        status = tlps_semantic_append_view(resolver,
                                           &declaration->dependencies,
                                           &declaration->dependency_count,
                                           source->name);
        if (status != TLPS_STATUS_OK) return status;
        resolver->result->default_name = source->name;
        resolver->result->default_value = target;
        return TLPS_STATUS_OK;
    }
    default:
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     source->span,
                                     source->name,
                                     tlps_semantic_text("unknown declaration kind"));
    }
}

static Tlps_Status copy_ast_diagnostics(Tlps_Resolver *resolver,
                                        const Tlps_AstDocument *document)
{
    for (size_t index = 0u; index < document->diagnostic_count; ++index)
    {
        const Tlps_AstDiagnostic *source = &document->diagnostics[index];
        Tlps_Status status = tlps_semantic_add_diagnostic(
            resolver,
            source->code,
            source->phase,
            source->span,
            source->path,
            source->message,
            source->origin,
            NULL);
        if (status != TLPS_STATUS_OK) return status;
    }
    if (document->diagnostic_count == 0u)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_SYNTAX,
            TLPS_DIAGNOSTIC_PHASE_SYNTAX,
            (Tlps_SourceSpan){{0u, 1u, 1u}, {0u, 1u, 1u}},
            (Tlps_TextView){NULL, 0u},
            tlps_semantic_text("AST contains malformed syntax"));
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_resolve(Tlps_Arena *arena,
                                  const Tlps_AstDocument *document,
                                  const Tlps_Limits *limits,
                                  Tlps_SemanticResult *out_result)
{
    static const char *const builtin_names[] = {
        "any", "null", "bool", "string", "number", "int8", "int16",
        "int32", "int64", "uint8", "uint16", "uint32", "uint64",
        "float32", "float64"};
    static const Tlps_TypeKind builtin_kinds[] = {
        TLPS_TYPE_ANY, TLPS_TYPE_NULL, TLPS_TYPE_BOOL, TLPS_TYPE_STRING,
        TLPS_TYPE_NUMBER, TLPS_TYPE_INT8, TLPS_TYPE_INT16, TLPS_TYPE_INT32,
        TLPS_TYPE_INT64, TLPS_TYPE_UINT8, TLPS_TYPE_UINT16, TLPS_TYPE_UINT32,
        TLPS_TYPE_UINT64, TLPS_TYPE_FLOAT32, TLPS_TYPE_FLOAT64};
    Tlps_Resolver resolver;
    Tlps_Limits normalized;
    Tlps_Status overall = TLPS_STATUS_OK;

    if (arena == NULL || document == NULL || out_result == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_limits_normalize(limits, &normalized) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_result, 0, sizeof(*out_result));
    memset(&resolver, 0, sizeof(resolver));
    resolver.arena = arena;
    resolver.source = document->source;
    resolver.limits = normalized;
    resolver.result = out_result;
    resolver.declaration_count = document->declaration_count;
    if (document->has_errors == TLPS_TRUE)
    {
        Tlps_Status syntax_status = copy_ast_diagnostics(&resolver, document);
        if (syntax_status == TLPS_STATUS_OUT_OF_MEMORY ||
            syntax_status == TLPS_STATUS_OVERFLOW)
        {
            return syntax_status;
        }
        return TLPS_STATUS_PARSE_ERROR;
    }
    for (size_t index = 0u; index < sizeof(builtin_names) / sizeof(builtin_names[0]); ++index)
    {
        Tlps_TextView name = tlps_semantic_text(builtin_names[index]);
        /* Built-ins keep identity for display but an empty name so dependency
         * collection and named-type metadata treat them as unnamed primitives. */
        Tlps_SemanticType *type = tlps_semantic_type_new(
            arena, builtin_kinds[index], (Tlps_TextView){NULL, 0u}, name);
        if (type == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        if (tlps_semantic_add_type(&resolver, name, type) != TLPS_STATUS_OK)
            return TLPS_STATUS_OUT_OF_MEMORY;
    }
    for (size_t index = 0u; index < document->declaration_count; ++index)
    {
        const Tlps_AstDeclaration *source = document->declarations[index];
        Tlps_Status status;

        if (index >= resolver.limits.max_declarations)
        {
            status = tlps_semantic_problem(
                &resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                source == NULL ? (Tlps_SourceSpan){{0u, 1u, 1u}, {0u, 1u, 1u}}
                               : source->span,
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("declaration limit exceeded"));
            if (status == TLPS_STATUS_OUT_OF_MEMORY) return status;
            overall = TLPS_STATUS_PARSE_ERROR;
            break;
        }
        if (source == NULL)
        {
            overall = TLPS_STATUS_PARSE_ERROR;
            (void)tlps_semantic_problem(
                &resolver,
                TLPS_DIAGNOSTIC_INVALID_DECLARATION,
                TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                (Tlps_SourceSpan){{0u, 1u, 1u}, {0u, 1u, 1u}},
                (Tlps_TextView){NULL, 0u},
                tlps_semantic_text("nil declaration"));
            continue;
        }
        resolver.next_declaration_span = (Tlps_SourceSpan){{0u, 1u, 1u},
                                                           {0u, 1u, 1u}};
        if (index + 1u < document->declaration_count &&
            document->declarations[index + 1u] != NULL)
        {
            resolver.next_declaration_span =
                document->declarations[index + 1u]->span;
        }
        status = resolve_declaration(&resolver, index, source);
        resolver.current = NULL;
        if (status == TLPS_STATUS_OUT_OF_MEMORY || status == TLPS_STATUS_OVERFLOW)
        {
            return status;
        }
        if (status != TLPS_STATUS_OK)
        {
            overall = TLPS_STATUS_PARSE_ERROR;
        }
    }
    return overall == TLPS_STATUS_OK && out_result->diagnostic_count == 0u
               ? TLPS_STATUS_OK
               : (out_result->diagnostic_count == 0u
                      ? TLPS_STATUS_PARSE_ERROR
                      : TLPS_STATUS_PARSE_ERROR);
}
