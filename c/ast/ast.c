#include "ast/ast_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_Status grow_pointer_array(Tlps_AstBuilder *builder,
                                      void ***items,
                                      size_t *capacity)
{
    size_t old_capacity = *capacity;
    size_t new_capacity = old_capacity == 0u ? 8u : old_capacity;
    void **replacement;

    if (new_capacity > SIZE_MAX / 2u)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    new_capacity *= 2u;
    if (new_capacity > SIZE_MAX / sizeof(*replacement))
    {
        return TLPS_STATUS_OVERFLOW;
    }
    replacement = (void **)tlps_ast_alloc(builder,
                                          new_capacity * sizeof(*replacement));
    if (replacement == NULL)
    {
        return builder->status;
    }
    if (*items != NULL && old_capacity != 0u)
    {
        memcpy(replacement, *items, old_capacity * sizeof(*replacement));
    }
    *items = replacement;
    *capacity = new_capacity;
    return TLPS_STATUS_OK;
}

void *tlps_ast_alloc(Tlps_AstBuilder *builder, size_t size)
{
    void *pointer = NULL;

    if (builder == NULL || builder->arena == NULL || builder->status != TLPS_STATUS_OK)
    {
        return NULL;
    }
    if (tlps_arena_alloc(builder->arena,
                         size,
                         tlps_default_alignment(),
                         &pointer) != TLPS_STATUS_OK)
    {
        builder->status = TLPS_STATUS_OUT_OF_MEMORY;
        return NULL;
    }
    memset(pointer, 0, size);
    return pointer;
}

Tlps_Status tlps_ast_append_pointer(Tlps_AstBuilder *builder,
                                    void ***items,
                                    size_t *count,
                                    size_t *capacity,
                                    void *item)
{
    Tlps_Status status;

    if (builder == NULL || items == NULL || count == NULL || capacity == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (*count == *capacity)
    {
        status = grow_pointer_array(builder, items, capacity);
        if (status != TLPS_STATUS_OK)
        {
            builder->status = status;
            return status;
        }
    }
    (*items)[*count] = item;
    ++*count;
    return TLPS_STATUS_OK;
}

Tlps_TextView tlps_ast_copy_text(Tlps_AstBuilder *builder,
                                 Tlps_TextView source)
{
    Tlps_TextView result = {NULL, 0u};
    char *copy;

    if (source.length == 0u)
    {
        return result;
    }
    copy = (char *)tlps_ast_alloc(builder, source.length + 1u);
    if (copy == NULL)
    {
        return result;
    }
    memcpy(copy, source.data, source.length);
    copy[source.length] = '\0';
    result.data = copy;
    result.length = source.length;
    return result;
}

void tlps_ast_mark_error(Tlps_AstBuilder *builder)
{
    if (builder != NULL && builder->document != NULL)
    {
        builder->document->has_errors = TLPS_TRUE;
    }
}

static Tlps_Status append_diagnostic(Tlps_AstBuilder *builder,
                                     Tlps_AstDiagnostic diagnostic)
{
    Tlps_AstDocument *document = builder->document;
    size_t capacity;
    Tlps_AstDiagnostic *diagnostics;

    if (document->diagnostics_truncated == TLPS_TRUE)
    {
        return TLPS_STATUS_OK;
    }
    if (document->diagnostic_count >= builder->limits.max_diagnostics)
    {
        diagnostic.code = TLPS_DIAGNOSTIC_TRUNCATED;
        diagnostic.phase = TLPS_DIAGNOSTIC_PHASE_SYNTAX;
        diagnostic.message.data =
            "diagnostic limit reached; further diagnostics suppressed";
        diagnostic.message.length = strlen(diagnostic.message.data);
        diagnostic.origin.data = "diagnostic-limit";
        diagnostic.origin.length = strlen(diagnostic.origin.data);
        diagnostic.path = (Tlps_TextView){NULL, 0u};
        document->diagnostics_truncated = TLPS_TRUE;
    }
    if (document->diagnostic_count == document->diagnostic_capacity)
    {
        capacity = document->diagnostic_capacity == 0u
                       ? 8u
                       : document->diagnostic_capacity;
        if (capacity > SIZE_MAX / 2u ||
            capacity * 2u > SIZE_MAX / sizeof(*diagnostics))
        {
            return TLPS_STATUS_OVERFLOW;
        }
        capacity *= 2u;
        diagnostics = (Tlps_AstDiagnostic *)tlps_ast_alloc(
            builder, capacity * sizeof(*diagnostics));
        if (diagnostics == NULL)
        {
            return builder->status;
        }
        if (document->diagnostics != NULL)
        {
            memcpy(diagnostics,
                   document->diagnostics,
                   document->diagnostic_count * sizeof(*diagnostics));
        }
        document->diagnostics = diagnostics;
        document->diagnostic_capacity = capacity;
    }
    document->diagnostics[document->diagnostic_count] = diagnostic;
    ++document->diagnostic_count;
    return TLPS_STATUS_OK;
}

void tlps_ast_note(Tlps_AstBuilder *builder,
                   Tlps_DiagnosticCode code,
                   Tlps_DiagnosticPhase phase,
                   Tlps_SourceSpan span,
                   Tlps_TextView message,
                   Tlps_TextView path,
                   Tlps_TextView origin)
{
    Tlps_AstDiagnostic diagnostic;

    if (builder == NULL || message.data == NULL || message.length == 0u)
    {
        return;
    }
    memset(&diagnostic, 0, sizeof(diagnostic));
    diagnostic.code = code;
    diagnostic.phase = phase;
    diagnostic.span = span;
    diagnostic.message = message;
    diagnostic.path = path;
    diagnostic.origin = origin;
    if (append_diagnostic(builder, diagnostic) != TLPS_STATUS_OK)
    {
        builder->status = TLPS_STATUS_OUT_OF_MEMORY;
    }
    tlps_ast_mark_error(builder);
}

void tlps_ast_note_node(Tlps_AstBuilder *builder,
                        const Tlps_CstNode *node)
{
    if (node == NULL || tlps_ast_walk_enter(builder) == TLPS_FALSE)
    {
        return;
    }
    if (node->kind == TLPS_CST_ERROR || node->kind == TLPS_CST_MISSING ||
        node->error.length != 0u)
    {
        tlps_ast_mark_error(builder);
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        tlps_ast_note_node(builder, node->children[index]);
    }
    tlps_ast_walk_leave(builder);
}

Tlps_Bool tlps_ast_enter_value(Tlps_AstBuilder *builder,
                               const Tlps_CstNode *node)
{
    if (builder == NULL || builder->status != TLPS_STATUS_OK)
    {
        return TLPS_FALSE;
    }
    if ((uint64_t)builder->value_depth >= builder->limits.max_depth)
    {
        tlps_ast_note(builder,
                      TLPS_DIAGNOSTIC_LIMIT,
                      TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                      node == NULL ? (Tlps_SourceSpan){{0u, 1u, 1u},
                                                       {0u, 1u, 1u}}
                                   : node->span,
                      (Tlps_TextView){NULL, 0u},
                      (Tlps_TextView){"maximum value depth exceeded", 28u},
                      (Tlps_TextView){"ast", 3u});
        if (builder->status == TLPS_STATUS_OK)
        {
            builder->status = TLPS_STATUS_LIMIT_EXCEEDED;
        }
        return TLPS_FALSE;
    }
    ++builder->value_depth;
    return TLPS_TRUE;
}

void tlps_ast_leave_value(Tlps_AstBuilder *builder)
{
    if (builder != NULL && builder->value_depth != 0u)
    {
        --builder->value_depth;
    }
}

Tlps_Bool tlps_ast_enter_type(Tlps_AstBuilder *builder,
                              const Tlps_CstNode *node)
{
    if (builder == NULL || builder->status != TLPS_STATUS_OK)
    {
        return TLPS_FALSE;
    }
    if ((uint64_t)builder->type_depth >= builder->limits.max_type_depth)
    {
        tlps_ast_note(builder,
                      TLPS_DIAGNOSTIC_LIMIT,
                      TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                      node == NULL ? (Tlps_SourceSpan){{0u, 1u, 1u},
                                                       {0u, 1u, 1u}}
                                   : node->span,
                      (Tlps_TextView){NULL, 0u},
                      (Tlps_TextView){"maximum type expression depth exceeded", 38u},
                      (Tlps_TextView){"ast", 3u});
        if (builder->status == TLPS_STATUS_OK)
        {
            builder->status = TLPS_STATUS_LIMIT_EXCEEDED;
        }
        return TLPS_FALSE;
    }
    ++builder->type_depth;
    return TLPS_TRUE;
}

void tlps_ast_leave_type(Tlps_AstBuilder *builder)
{
    if (builder != NULL && builder->type_depth != 0u)
    {
        --builder->type_depth;
    }
}

Tlps_Bool tlps_ast_walk_enter(Tlps_AstBuilder *builder)
{
    uint64_t limit;

    if (builder == NULL)
    {
        return TLPS_FALSE;
    }
    limit = builder->limits.max_depth > builder->limits.max_type_depth
                ? builder->limits.max_depth
                : builder->limits.max_type_depth;
    if ((uint64_t)builder->walk_depth >= limit)
    {
        return TLPS_FALSE;
    }
    ++builder->walk_depth;
    return TLPS_TRUE;
}

void tlps_ast_walk_leave(Tlps_AstBuilder *builder)
{
    if (builder != NULL && builder->walk_depth != 0u)
    {
        --builder->walk_depth;
    }
}

static void count_value(const Tlps_AstValue *value,
                        size_t *count,
                        size_t depth,
                        uint64_t limit)
{
    if (value == NULL || (uint64_t)depth >= limit)
    {
        return;
    }
    ++*count;
    for (size_t index = 0u; index < value->element_count; ++index)
    {
        count_value(value->elements[index], count, depth + 1u, limit);
    }
    for (size_t index = 0u; index < value->entry_count; ++index)
    {
        if (value->entries[index] != NULL)
        {
            count_value(value->entries[index]->value, count, depth + 1u, limit);
        }
    }
}

static void count_type(const Tlps_AstTypeExpr *type,
                       size_t *count,
                       size_t depth,
                       uint64_t limit)
{
    if (type == NULL || (uint64_t)depth >= limit)
    {
        return;
    }
    ++*count;
    for (size_t index = 0u; index < type->arg_count; ++index)
    {
        count_type(type->args[index], count, depth + 1u, limit);
    }
    for (size_t index = 0u; index < type->branch_count; ++index)
    {
        count_type(type->branches[index], count, depth + 1u, limit);
    }
}

size_t tlps_ast_origin_count(const Tlps_AstDocument *document,
                             const Tlps_Limits *limits)
{
    size_t count = 0u;
    Tlps_Limits normalized;
    uint64_t value_limit;
    uint64_t type_limit;

    if (document == NULL ||
        tlps_limits_normalize(limits, &normalized) != TLPS_STATUS_OK)
    {
        return 0u;
    }
    value_limit = normalized.max_depth;
    type_limit = normalized.max_type_depth;
    for (size_t index = 0u; index < document->declaration_count; ++index)
    {
        const Tlps_AstDeclaration *declaration = document->declarations[index];

        if (declaration == NULL)
        {
            continue;
        }
        ++count;
        count_type(declaration->type, &count, 0u, type_limit);
        count_type(declaration->alias, &count, 0u, type_limit);
        count_type(declaration->enum_base, &count, 0u, type_limit);
        count_value(declaration->value, &count, 0u, value_limit);
        for (size_t field = 0u; field < declaration->field_count; ++field)
        {
            const Tlps_AstStructField *item = declaration->fields[field];
            if (item != NULL)
            {
                ++count;
                count_type(item->type, &count, 0u, type_limit);
                count_value(item->default_value, &count, 0u, value_limit);
            }
        }
        for (size_t member = 0u; member < declaration->enum_member_count; ++member)
        {
            const Tlps_AstEnumMember *item = declaration->enum_members[member];
            if (item != NULL)
            {
                ++count;
                count_value(item->value, &count, 0u, value_limit);
            }
        }
    }
    return count;
}

Tlps_Status tlps_ast_build(Tlps_Arena *arena,
                           const Tlps_CstTree *tree,
                           const Tlps_Limits *limits,
                           Tlps_AstDocument *out_document)
{
    Tlps_AstBuilder builder;
    Tlps_Limits normalized;

    if (arena == NULL || tree == NULL || out_document == NULL || tree->root == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tree->root->kind != TLPS_CST_DOCUMENT)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_limits_normalize(limits, &normalized) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_document, 0, sizeof(*out_document));
    out_document->source = tree->source;
    memset(&builder, 0, sizeof(builder));
    builder.arena = arena;
    builder.limits = normalized;
    builder.document = out_document;
    builder.status = TLPS_STATUS_OK;
    for (size_t index = 0u; index < tree->diagnostic_count; ++index)
    {
        const Tlps_CstDiagnostic *source = &tree->diagnostics[index];
        tlps_ast_note(&builder,
                      source->code,
                      source->phase,
                      source->span,
                      source->message,
                      source->path,
                      source->origin);
    }
    tlps_ast_note_node(&builder, tree->root);
    for (size_t index = 0u; index < tree->root->child_count; ++index)
    {
        const Tlps_CstNode *child = tree->root->children[index];
        Tlps_AstDeclaration *declaration;

        if (child == NULL || child->kind == TLPS_CST_TRIVIA ||
            child->kind == TLPS_CST_EOF || child->kind == TLPS_CST_TOKEN)
        {
            continue;
        }
        declaration = tlps_ast_build_declaration(&builder, child);
        if (declaration != NULL)
        {
            (void)tlps_ast_append_pointer(&builder,
                                          (void ***)&out_document->declarations,
                                          &out_document->declaration_count,
                                          &out_document->declaration_capacity,
                                          declaration);
        }
    }
    if (builder.status != TLPS_STATUS_OK)
    {
        return builder.status;
    }
    return TLPS_STATUS_OK;
}
