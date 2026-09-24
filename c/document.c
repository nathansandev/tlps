#include "internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_Context *context_registry;
static Tlps_Document *document_registry;

static void register_context(Tlps_Context *context)
{
    tlps_registry_lock();
    context->registry_next = context_registry;
    context_registry = context;
    tlps_registry_unlock();
}

static void unregister_context(Tlps_Context *context)
{
    Tlps_Context **cursor = &context_registry;

    tlps_registry_lock();
    while (*cursor != NULL && *cursor != context)
    {
        cursor = &(*cursor)->registry_next;
    }
    if (*cursor == context)
    {
        *cursor = context->registry_next;
    }
    tlps_registry_unlock();
}

static void register_document(Tlps_Document *document)
{
    tlps_registry_lock();
    document->registry_next = document_registry;
    document_registry = document;
    tlps_registry_unlock();
}

static void unregister_document(Tlps_Document *document)
{
    Tlps_Document **cursor = &document_registry;

    tlps_registry_lock();
    while (*cursor != NULL && *cursor != document)
    {
        cursor = &(*cursor)->registry_next;
    }
    if (*cursor == document)
    {
        *cursor = document->registry_next;
    }
    tlps_registry_unlock();
}

static size_t visible_size(uint32_t struct_size, size_t complete_size)
{
    size_t value = struct_size == 0u ? complete_size : (size_t)struct_size;

    return value < complete_size ? value : complete_size;
}

static Tlps_Status build_document_root(Tlps_Document *document,
                                       Tlps_SemanticResult *semantic)
{
    Tlps_SemanticValue *root;
    Tlps_SemanticType *map_any = NULL;

    if (document == NULL || semantic == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    root = tlps_semantic_value_new(&document->arena, TLPS_VALUE_OBJECT);
    if (root == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    root->origin = tlps_semantic_text("document root");
    if (semantic->name_count != 0u)
    {
        root->keys = (Tlps_TextView *)NULL;
        root->entries = (Tlps_SemanticEntry **)NULL;
        root->quoted_keys = (Tlps_Bool *)NULL;
        root->key_spans = (Tlps_SourceSpan *)NULL;
        if (tlps_arena_alloc(&document->arena,
                             semantic->name_count * sizeof(*root->keys),
                             tlps_default_alignment(),
                             (void **)&root->keys) != TLPS_STATUS_OK ||
            tlps_arena_alloc(&document->arena,
                             semantic->name_count * sizeof(*root->entries),
                             tlps_default_alignment(),
                             (void **)&root->entries) != TLPS_STATUS_OK ||
            tlps_arena_alloc(&document->arena,
                             semantic->name_count * sizeof(*root->quoted_keys),
                             tlps_default_alignment(),
                             (void **)&root->quoted_keys) != TLPS_STATUS_OK ||
            tlps_arena_alloc(&document->arena,
                             semantic->name_count * sizeof(*root->key_spans),
                             tlps_default_alignment(),
                             (void **)&root->key_spans) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        memset(root->keys, 0, semantic->name_count * sizeof(*root->keys));
        memset(root->entries, 0, semantic->name_count * sizeof(*root->entries));
        memset(root->quoted_keys,
               0,
               semantic->name_count * sizeof(*root->quoted_keys));
        memset(root->key_spans,
               0,
               semantic->name_count * sizeof(*root->key_spans));
        for (size_t index = 0u; index < semantic->name_count; ++index)
        {
            Tlps_SemanticEntry *entry = NULL;
            const Tlps_SemanticValue *value =
                tlps_semantic_find_value(semantic, semantic->names[index]);

            if (tlps_arena_alloc(&document->arena,
                                 sizeof(*entry),
                                 tlps_default_alignment(),
                                 (void **)&entry) != TLPS_STATUS_OK)
            {
                return TLPS_STATUS_OUT_OF_MEMORY;
            }
            memset(entry, 0, sizeof(*entry));
            entry->key = semantic->names[index];
            entry->value = (Tlps_SemanticValue *)value;
            entry->state = TLPS_SEMANTIC_EXPLICIT;
            root->keys[index] = semantic->names[index];
            root->entries[index] = entry;
            root->quoted_keys[index] = TLPS_FALSE;
        }
        root->key_count = semantic->name_count;
        root->entry_count = semantic->name_count;
    }
    for (size_t index = 0u; index < semantic->type_count; ++index)
    {
        Tlps_SemanticType *type = semantic->types[index];
        if (type != NULL && type->kind == TLPS_TYPE_MAP &&
            type->argument_count == 1u && type->arguments != NULL &&
            type->arguments[0] != NULL &&
            type->arguments[0]->kind == TLPS_TYPE_ANY)
        {
            map_any = type;
            break;
        }
    }
    if (map_any == NULL)
    {
        Tlps_SemanticType *any_type = NULL;
        for (size_t index = 0u; index < semantic->type_count; ++index)
        {
            Tlps_SemanticType *type = semantic->types[index];
            if (type != NULL && type->kind == TLPS_TYPE_ANY)
            {
                any_type = type;
                break;
            }
        }
        if (any_type != NULL)
        {
            map_any = tlps_semantic_type_new(&document->arena,
                                             TLPS_TYPE_MAP,
                                             (Tlps_TextView){NULL, 0u},
                                             tlps_semantic_text("map<any>"));
            if (map_any == NULL ||
                tlps_arena_alloc(&document->arena,
                                 sizeof(*map_any->arguments),
                                 tlps_default_alignment(),
                                 (void **)&map_any->arguments) !=
                    TLPS_STATUS_OK)
            {
                return TLPS_STATUS_OUT_OF_MEMORY;
            }
            map_any->arguments[0] = any_type;
            map_any->argument_count = 1u;
            map_any->canonical = map_any->identity;
        }
    }
    root->type = map_any;
    semantic->root = root;
    document->root = root;
    return TLPS_STATUS_OK;
}

static Tlps_Status publish_document(Tlps_Document *document,
                                    Tlps_SemanticResult *semantic)
{
    Tlps_Status status;

    if (document == NULL || semantic == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = build_document_root(document, semantic);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    document->semantic = semantic;
    return tlps_semantic_bind_document(semantic, document);
}

static Tlps_Status read_context_options(const Tlps_ContextOptions *options,
                                        Tlps_Allocator *out_allocator,
                                        Tlps_Limits *out_limits)
{
    const Tlps_Allocator *allocator = NULL;
    const Tlps_Limits *limits = NULL;
    size_t provided_size;
    Tlps_Status status;

    if (out_allocator == NULL || out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (options != NULL)
    {
        if (options->struct_size != 0u &&
            options->struct_size < sizeof(uint32_t) * 2u)
        {
            return TLPS_STATUS_INVALID_ARGUMENT;
        }
        provided_size = visible_size(options->struct_size, sizeof(*options));
        if (provided_size >= offsetof(Tlps_ContextOptions, allocator) +
                                 sizeof(options->allocator))
        {
            allocator = options->allocator;
        }
        if (provided_size >= offsetof(Tlps_ContextOptions, limits) +
                                 sizeof(options->limits))
        {
            limits = options->limits;
        }
    }
    status = tlps_allocator_copy(allocator, out_allocator);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    return tlps_limits_normalize(limits, out_limits);
}

static Tlps_Status read_parse_limits(const Tlps_Context *context,
                                     const Tlps_ParseOptions *options,
                                     Tlps_Limits *out_limits)
{
    const Tlps_Limits *limits = NULL;
    size_t provided_size;

    if (out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (options != NULL)
    {
        if (options->struct_size != 0u &&
            options->struct_size < sizeof(uint32_t) * 2u)
        {
            return TLPS_STATUS_INVALID_ARGUMENT;
        }
        provided_size = visible_size(options->struct_size, sizeof(*options));
        if (provided_size >= offsetof(Tlps_ParseOptions, limits) +
                                 sizeof(options->limits))
        {
            limits = options->limits;
        }
    }
    if (limits == NULL)
    {
        *out_limits = context->limits;
        return TLPS_STATUS_OK;
    }
    return tlps_limits_normalize(limits, out_limits);
}

static Tlps_Bool input_exceeds_limit(Tlps_ByteView input,
                                      const Tlps_Limits *limits)
{
    return (uintmax_t)input.length > (uintmax_t)limits->max_input_bytes
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Status make_limit_diagnostics(const Tlps_Allocator *allocator,
                                          const Tlps_Limits *limits,
                                          Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_DiagnosticList *list;
    Tlps_TextView message;
    Tlps_TextView origin;
    Tlps_SourceSpan span;
    Tlps_Status status;

    if (out_diagnostics == NULL)
    {
        return TLPS_STATUS_OK;
    }
    *out_diagnostics = NULL;
    status = tlps_diagnostic_list_create(allocator, limits, &list);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    message.data = "input exceeds configured limit";
    message.length = strlen(message.data);
    origin.data = "limits";
    origin.length = strlen(origin.data);
    span.start.byte_offset = 0u;
    span.start.line = 1u;
    span.start.column = 1u;
    span.end = span.start;
    status = tlps_diagnostic_add(list,
                                 TLPS_DIAGNOSTIC_INPUT_LIMIT,
                                 TLPS_DIAGNOSTIC_ERROR,
                                 TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                 span,
                                 message,
                                 (Tlps_TextView){NULL, 0u},
                                 origin,
                                 NULL);
    if (status != TLPS_STATUS_OK)
    {
        (void)Tlps_DiagnosticList_Release(list);
        return status;
    }
    *out_diagnostics = list;
    return TLPS_STATUS_OK;
}

static Tlps_Status copy_diagnostic_list(const Tlps_Allocator *allocator,
                                        const Tlps_Limits *limits,
                                        const Tlps_DiagnosticList *source,
                                        Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_DiagnosticList *destination;
    size_t count;
    Tlps_Status status;

    if (out_diagnostics == NULL)
    {
        return TLPS_STATUS_OK;
    }
    *out_diagnostics = NULL;
    status = tlps_diagnostic_list_create(allocator, limits, &destination);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = Tlps_DiagnosticList_Count(source, &count);
    if (status != TLPS_STATUS_OK)
    {
        (void)Tlps_DiagnosticList_Release(destination);
        return status;
    }
    for (size_t index = 0u; index < count; ++index)
    {
        const Tlps_Diagnostic *record;
        Tlps_DiagnosticInfo info = {0};
        Tlps_Diagnostic *copied = NULL;

        status = Tlps_DiagnosticList_At(source, index, &record);
        if (status != TLPS_STATUS_OK)
        {
            (void)Tlps_DiagnosticList_Release(destination);
            return status;
        }
        status = Tlps_Diagnostic_GetInfo(record, &info);
        if (status != TLPS_STATUS_OK)
        {
            (void)Tlps_DiagnosticList_Release(destination);
            return status;
        }
        status = tlps_diagnostic_add(destination,
                                     info.code,
                                     info.severity,
                                     info.phase,
                                     info.primary_span,
                                     info.message,
                                     info.path,
                                     info.origin,
                                     &copied);
        if (status != TLPS_STATUS_OK)
        {
            (void)Tlps_DiagnosticList_Release(destination);
            return status;
        }
        for (size_t related_index = 0u;
             related_index < info.related_count;
             ++related_index)
        {
            Tlps_RelatedSpan related = {0};
            status = Tlps_Diagnostic_GetRelated(record, related_index, &related);
            if (status != TLPS_STATUS_OK)
            {
                (void)Tlps_DiagnosticList_Release(destination);
                return status;
            }
            status = tlps_diagnostic_add_related(copied,
                                                 related.span,
                                                 related.label);
            if (status != TLPS_STATUS_OK && status != TLPS_STATUS_LIMIT_EXCEEDED)
            {
                (void)Tlps_DiagnosticList_Release(destination);
                return status;
            }
        }
    }
    *out_diagnostics = destination;
    return TLPS_STATUS_OK;
}

static Tlps_Status copy_semantic_diagnostics(
    const Tlps_Allocator *allocator,
    const Tlps_Limits *limits,
    const Tlps_SemanticResult *source,
    Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_DiagnosticList *destination;
    Tlps_Status status;

    if (out_diagnostics == NULL)
    {
        return TLPS_STATUS_OK;
    }
    *out_diagnostics = NULL;
    status = tlps_diagnostic_list_create(allocator, limits, &destination);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (source != NULL)
    {
        for (size_t index = 0u; index < source->diagnostic_count; ++index)
        {
            const Tlps_SemanticDiagnostic *diagnostic = &source->diagnostics[index];
            Tlps_Diagnostic *copied = NULL;

            status = tlps_diagnostic_add(destination,
                                         diagnostic->code,
                                         TLPS_DIAGNOSTIC_ERROR,
                                         diagnostic->phase,
                                         diagnostic->span,
                                         diagnostic->message,
                                         diagnostic->path,
                                         diagnostic->origin,
                                         &copied);
            if (status != TLPS_STATUS_OK)
            {
                (void)Tlps_DiagnosticList_Release(destination);
                return status;
            }
            for (size_t related_index = 0u;
                 related_index < diagnostic->related_count;
                 ++related_index)
            {
                status = tlps_diagnostic_add_related(
                    copied,
                    diagnostic->related_spans[related_index],
                    diagnostic->related_labels[related_index]);
                if (status != TLPS_STATUS_OK && status != TLPS_STATUS_LIMIT_EXCEEDED)
                {
                    (void)Tlps_DiagnosticList_Release(destination);
                    return status;
                }
            }
        }
    }
    *out_diagnostics = destination;
    return TLPS_STATUS_OK;
}

static Tlps_Status add_stage_diagnostics(
    const Tlps_Allocator *allocator,
    const Tlps_Limits *limits,
    const Tlps_CstTree *cst,
    const Tlps_AstDocument *ast,
    Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_DiagnosticList *destination;
    Tlps_Status status;

    if (out_diagnostics == NULL)
    {
        return TLPS_STATUS_OK;
    }
    *out_diagnostics = NULL;
    status = tlps_diagnostic_list_create(allocator, limits, &destination);
    if (status != TLPS_STATUS_OK) return status;
    if (cst != NULL)
    {
        for (size_t index = 0u; index < cst->diagnostic_count; ++index)
        {
            const Tlps_CstDiagnostic *diagnostic = &cst->diagnostics[index];
            status = tlps_diagnostic_add(destination,
                                         diagnostic->code,
                                         TLPS_DIAGNOSTIC_ERROR,
                                         diagnostic->phase,
                                         diagnostic->span,
                                         diagnostic->message,
                                         diagnostic->path,
                                         diagnostic->origin,
                                         NULL);
            if (status != TLPS_STATUS_OK)
            {
                (void)Tlps_DiagnosticList_Release(destination);
                return status;
            }
        }
    }
    if (ast != NULL)
    {
        for (size_t index = 0u; index < ast->diagnostic_count; ++index)
        {
            const Tlps_AstDiagnostic *diagnostic = &ast->diagnostics[index];
            status = tlps_diagnostic_add(destination,
                                         diagnostic->code,
                                         TLPS_DIAGNOSTIC_ERROR,
                                         diagnostic->phase,
                                         diagnostic->span,
                                         diagnostic->message,
                                         diagnostic->path,
                                         diagnostic->origin,
                                         NULL);
            if (status != TLPS_STATUS_OK)
            {
                (void)Tlps_DiagnosticList_Release(destination);
                return status;
            }
        }
    }
    *out_diagnostics = destination;
    return TLPS_STATUS_OK;
}

Tlps_Bool tlps_context_valid(const Tlps_Context *context)
{
    Tlps_Context *current;
    Tlps_Bool valid = TLPS_FALSE;

    tlps_registry_lock();
    current = context_registry;
    while (current != NULL)
    {
        if (current == context)
        {
            valid = current->magic == TLPS_CONTEXT_MAGIC ? TLPS_TRUE : TLPS_FALSE;
            break;
        }
        current = current->registry_next;
    }
    tlps_registry_unlock();
    return valid;
}

Tlps_Bool tlps_document_valid(const Tlps_Document *document)
{
    Tlps_Document *current;
    Tlps_Bool valid = TLPS_FALSE;

    tlps_registry_lock();
    current = document_registry;
    while (current != NULL)
    {
        if (current == document)
        {
            valid = current->magic == TLPS_DOCUMENT_MAGIC ? TLPS_TRUE : TLPS_FALSE;
            break;
        }
        current = current->registry_next;
    }
    tlps_registry_unlock();
    return valid;
}

Tlps_Status tlps_document_create_storage(const Tlps_Allocator *allocator,
                                          const Tlps_Limits *limits,
                                          Tlps_ByteView source,
                                          Tlps_Document **out_document)
{
    Tlps_Allocator copied_allocator;
    Tlps_Limits copied_limits;
    Tlps_Document *document;
    Tlps_Status status;

    if (out_document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_document = NULL;
    if (source.length != 0u && source.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = tlps_allocator_copy(allocator, &copied_allocator);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = tlps_limits_normalize(limits, &copied_limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (input_exceeds_limit(source, &copied_limits) == TLPS_TRUE)
    {
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    document = (Tlps_Document *)tlps_alloc_raw(&copied_allocator,
                                               sizeof(*document),
                                               tlps_default_alignment());
    if (document == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(document, 0, sizeof(*document));
    document->magic = TLPS_DOCUMENT_MAGIC;
    document->allocator = copied_allocator;
    document->limits = copied_limits;
    status = tlps_arena_init(&document->arena, &document->allocator);
    if (status != TLPS_STATUS_OK)
    {
        tlps_dealloc_raw(&document->allocator,
                         document,
                         sizeof(*document),
                         tlps_default_alignment());
        return status;
    }
    status = tlps_arena_copy(&document->arena, source, &document->source);
    if (status != TLPS_STATUS_OK)
    {
        tlps_arena_destroy(&document->arena);
        tlps_dealloc_raw(&document->allocator,
                         document,
                         sizeof(*document),
                         tlps_default_alignment());
        return status;
    }
    register_document(document);
    *out_document = document;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Context_Create(const Tlps_ContextOptions *options,
                                Tlps_Context **out_context)
{
    Tlps_Allocator allocator;
    Tlps_Limits limits;
    Tlps_Context *context;
    Tlps_Status status;

    if (out_context == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_context = NULL;
    status = read_context_options(options, &allocator, &limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    context = (Tlps_Context *)tlps_alloc_raw(&allocator,
                                             sizeof(*context),
                                             tlps_default_alignment());
    if (context == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(context, 0, sizeof(*context));
    context->magic = TLPS_CONTEXT_MAGIC;
    context->allocator = allocator;
    context->limits = limits;
    register_context(context);
    *out_context = context;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Context_GetLimits(const Tlps_Context *context,
                                   Tlps_Limits *out_limits)
{
    if (out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (!tlps_context_valid(context))
    {
        (void)tlps_limits_write(NULL, out_limits);
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_limits_write(&context->limits, out_limits);
}

Tlps_Status Tlps_Context_Release(Tlps_Context *context)
{
    Tlps_Allocator allocator;

    if (!tlps_context_valid(context))
    {
        return context == NULL ? TLPS_STATUS_INVALID_ARGUMENT
                                : TLPS_STATUS_INVALID_HANDLE;
    }
    allocator = context->allocator;
    unregister_context(context);
    context->magic = 0u;
    tlps_dealloc_raw(&allocator,
                     context,
                     sizeof(*context),
                     tlps_default_alignment());
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_ParseMemory(Tlps_Context *context,
                                       Tlps_ByteView input,
                                       const Tlps_ParseOptions *options,
                                       Tlps_Document **out_document,
                                       Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_Limits limits;
    Tlps_Document *document = NULL;
    Tlps_CstTree cst;
    Tlps_AstDocument ast;
    Tlps_SemanticResult *semantic = NULL;
    Tlps_ByteView source;
    Tlps_Status status;

    if (out_document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_document = NULL;
    if (out_diagnostics != NULL)
    {
        *out_diagnostics = NULL;
    }
    if (!tlps_context_valid(context))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (input.length != 0u && input.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = read_parse_limits(context, options, &limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (input_exceeds_limit(input, &limits) == TLPS_TRUE)
    {
        status = make_limit_diagnostics(&context->allocator,
                                        &limits,
                                        out_diagnostics);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    status = tlps_document_create_storage(&context->allocator,
                                          &limits,
                                          input,
                                          &document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = Tlps_Lexer_Init(&document->lexer,
                             &document->allocator,
                             &limits,
                             document->source);
    if (status != TLPS_STATUS_OK)
    {
        if (status == TLPS_STATUS_LIMIT_EXCEEDED)
        {
            Tlps_DiagnosticList *lexer_diagnostics = NULL;
            (void)Tlps_Lexer_Diagnostics(&document->lexer, &lexer_diagnostics);
            if (lexer_diagnostics != NULL)
            {
                status = copy_diagnostic_list(&context->allocator,
                                              &limits,
                                              lexer_diagnostics,
                                              out_diagnostics);
            }
        }
        (void)Tlps_Document_Release(document);
        return status;
    }
    document->lexer_initialized = TLPS_TRUE;
    status = Tlps_Lexer_Scan(&document->lexer);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_DiagnosticList *lexer_diagnostics = NULL;
        (void)Tlps_Lexer_Diagnostics(&document->lexer, &lexer_diagnostics);
        if (lexer_diagnostics != NULL)
        {
            Tlps_Status copy_status = copy_diagnostic_list(&context->allocator,
                                                            &limits,
                                                            lexer_diagnostics,
                                                            out_diagnostics);
            if (copy_status != TLPS_STATUS_OK)
            {
                status = copy_status;
            }
        }
        (void)Tlps_Document_Release(document);
        return status;
    }
    source = Tlps_Source_View(Tlps_Lexer_Source(&document->lexer));
    memset(&cst, 0, sizeof(cst));
    status = tlps_cst_parse(&document->arena,
                            source,
                            Tlps_Lexer_Tokens(&document->lexer),
                            &limits,
                            &cst);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_Status copy_status = add_stage_diagnostics(&context->allocator,
                                                        &limits,
                                                        &cst,
                                                        NULL,
                                                        out_diagnostics);
        (void)Tlps_Document_Release(document);
        return copy_status == TLPS_STATUS_OK ? status : copy_status;
    }
    memset(&ast, 0, sizeof(ast));
    status = tlps_ast_build(&document->arena, &cst, &limits, &ast);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_Status copy_status = add_stage_diagnostics(&context->allocator,
                                                        &limits,
                                                        &cst,
                                                        &ast,
                                                        out_diagnostics);
        (void)Tlps_Document_Release(document);
        return copy_status == TLPS_STATUS_OK ? status : copy_status;
    }
    if (tlps_arena_alloc(&document->arena,
                         sizeof(*semantic),
                         tlps_default_alignment(),
                         (void **)&semantic) != TLPS_STATUS_OK)
    {
        (void)Tlps_Document_Release(document);
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(semantic, 0, sizeof(*semantic));
    status = tlps_semantic_resolve(&document->arena,
                                   &ast,
                                   &limits,
                                   semantic);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_Status copy_status = copy_semantic_diagnostics(&context->allocator,
                                                             &limits,
                                                             semantic,
                                                             out_diagnostics);
        if (copy_status == TLPS_STATUS_OK &&
            out_diagnostics != NULL && *out_diagnostics != NULL)
        {
            size_t diagnostic_count = 0u;
            (void)Tlps_DiagnosticList_Count(*out_diagnostics, &diagnostic_count);
            if (diagnostic_count == 0u)
            {
                (void)Tlps_DiagnosticList_Release(*out_diagnostics);
                *out_diagnostics = NULL;
                copy_status = add_stage_diagnostics(&context->allocator,
                                                    &limits,
                                                    &cst,
                                                    &ast,
                                                    out_diagnostics);
            }
        }
        (void)Tlps_Document_Release(document);
        return copy_status == TLPS_STATUS_OK ? status : copy_status;
    }
    status = publish_document(document, semantic);
    if (status != TLPS_STATUS_OK)
    {
        (void)Tlps_Document_Release(document);
        return status;
    }
    *out_document = document;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_ParseCallback(Tlps_Context *context,
                                         Tlps_InputReadFunction read,
                                         void *user_data,
                                         const Tlps_ParseOptions *options,
                                         Tlps_Document **out_document,
                                         Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_Limits limits;
    Tlps_Status status;
    uint8_t *buffer = NULL;
    size_t length = 0u;
    size_t capacity = 0u;
    Tlps_Bool ended = TLPS_FALSE;

    if (out_document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_document = NULL;
    if (out_diagnostics != NULL)
    {
        *out_diagnostics = NULL;
    }
    if (!tlps_context_valid(context))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (read == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = read_parse_limits(context, options, &limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    while (ended == TLPS_FALSE)
    {
        uint8_t chunk[4096];
        size_t produced = 0u;
        Tlps_Bool chunk_end = TLPS_FALSE;
        size_t needed;

        status = read(user_data, chunk, sizeof(chunk), &produced, &chunk_end);
        if (status != TLPS_STATUS_OK)
        {
            tlps_dealloc_raw(&context->allocator,
                             buffer,
                             capacity,
                             tlps_default_alignment());
            return status == TLPS_STATUS_CALLBACK_EOF ? TLPS_STATUS_CALLBACK_EOF
                                                     : TLPS_STATUS_CALLBACK_ERROR;
        }
        if (produced > sizeof(chunk))
        {
            tlps_dealloc_raw(&context->allocator,
                             buffer,
                             capacity,
                             tlps_default_alignment());
            return TLPS_STATUS_CALLBACK_ERROR;
        }
        if (produced == 0u && chunk_end == TLPS_FALSE)
        {
            tlps_dealloc_raw(&context->allocator,
                             buffer,
                             capacity,
                             tlps_default_alignment());
            return TLPS_STATUS_CALLBACK_ERROR;
        }
        if (produced != 0u)
        {
            if (length > limits.max_input_bytes ||
                produced > limits.max_input_bytes - length)
            {
                tlps_dealloc_raw(&context->allocator,
                                 buffer,
                                 capacity,
                                 tlps_default_alignment());
                status = make_limit_diagnostics(&context->allocator,
                                                &limits,
                                                out_diagnostics);
                return status == TLPS_STATUS_OK ? TLPS_STATUS_LIMIT_EXCEEDED
                                               : status;
            }
            needed = length + produced;
            if (needed > capacity)
            {
                size_t new_capacity = capacity == 0u ? 4096u : capacity;
                uint8_t *replacement;

                while (new_capacity < needed)
                {
                    if (new_capacity > SIZE_MAX / 2u)
                    {
                        tlps_dealloc_raw(&context->allocator,
                                         buffer,
                                         capacity,
                                         tlps_default_alignment());
                        return TLPS_STATUS_OVERFLOW;
                    }
                    new_capacity *= 2u;
                }
                replacement = (uint8_t *)tlps_alloc_raw(&context->allocator,
                                                        new_capacity,
                                                        tlps_default_alignment());
                if (replacement == NULL)
                {
                    tlps_dealloc_raw(&context->allocator,
                                     buffer,
                                     capacity,
                                     tlps_default_alignment());
                    return TLPS_STATUS_OUT_OF_MEMORY;
                }
                if (length != 0u)
                {
                    memcpy(replacement, buffer, length);
                }
                tlps_dealloc_raw(&context->allocator,
                                 buffer,
                                 capacity,
                                 tlps_default_alignment());
                buffer = replacement;
                capacity = new_capacity;
            }
            memcpy(buffer + length, chunk, produced);
            length += produced;
        }
        ended = chunk_end;
    }
    status = Tlps_Document_ParseMemory(context,
                                       (Tlps_ByteView){buffer, length},
                                       options,
                                       out_document,
                                       out_diagnostics);
    tlps_dealloc_raw(&context->allocator,
                     buffer,
                     capacity,
                     tlps_default_alignment());
    return status;
}

Tlps_Status Tlps_Document_Release(Tlps_Document *document)
{
    Tlps_Allocator allocator;

    if (!tlps_document_valid(document))
    {
        return document == NULL ? TLPS_STATUS_INVALID_ARGUMENT
                                : TLPS_STATUS_INVALID_HANDLE;
    }
    allocator = document->allocator;
    unregister_document(document);
    if (document->lexer_initialized == TLPS_TRUE)
    {
        Tlps_Lexer_Destroy(&document->lexer);
        document->lexer_initialized = TLPS_FALSE;
    }
    tlps_semantic_unbind_document(document);
    tlps_arena_destroy(&document->arena);
    document->magic = 0u;
    tlps_dealloc_raw(&allocator,
                     document,
                     sizeof(*document),
                     tlps_default_alignment());
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_Source(const Tlps_Document *document,
                                 Tlps_ByteView *out_source)
{
    if (out_source == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_source->data = NULL;
    out_source->length = 0u;
    if (!tlps_document_valid(document))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_source = document->source;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_Limits(const Tlps_Document *document,
                                 Tlps_Limits *out_limits)
{
    if (out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (!tlps_document_valid(document))
    {
        (void)tlps_limits_write(NULL, out_limits);
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_limits_write(&document->limits, out_limits);
}

Tlps_Status Tlps_Document_Root(const Tlps_Document *document,
                               const Tlps_Value **out_value)
{
    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_value = tlps_value_public(document->root != NULL ? document->root
                                                          : document->semantic->root);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_Schema(const Tlps_Document *document,
                                 const Tlps_Schema **out_schema)
{
    if (out_schema == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_schema = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_schema = tlps_schema_public(document->semantic);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_Value(const Tlps_Document *document,
                                Tlps_TextView name,
                                const Tlps_Value **out_value)
{
    const Tlps_SemanticValue *value;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    value = tlps_semantic_find_value(document->semantic, name);
    if (value == NULL)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_value = tlps_value_public((Tlps_SemanticValue *)value);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_Default(const Tlps_Document *document,
                                  const Tlps_Value **out_value)
{
    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (document->semantic->default_value == NULL)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_value = tlps_value_public(document->semantic->default_value);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_DefaultName(const Tlps_Document *document,
                                      Tlps_TextView *out_name,
                                      Tlps_Bool *out_present)
{
    if (out_name == NULL || out_present == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_name->data = NULL;
    out_name->length = 0u;
    *out_present = TLPS_FALSE;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (document->semantic->default_name.length != 0u)
    {
        *out_name = document->semantic->default_name;
        *out_present = TLPS_TRUE;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_NameCount(const Tlps_Document *document,
                                    size_t *out_count)
{
    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_count = document->semantic->name_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_NameAt(const Tlps_Document *document,
                                 size_t index,
                                 Tlps_TextView *out_name)
{
    if (out_name == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_name->data = NULL;
    out_name->length = 0u;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= document->semantic->name_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_name = document->semantic->names[index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_NamesBegin(const Tlps_Document *document,
                                     Tlps_Iterator **out_iterator)
{
    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_DOCUMENT_NAMES,
                                document,
                                document,
                                document->semantic->name_count,
                                out_iterator);
}

Tlps_Status Tlps_Document_DeclarationCount(const Tlps_Document *document,
                                            size_t *out_count)
{
    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_count = document->semantic->declaration_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_DeclarationAt(const Tlps_Document *document,
                                         size_t index,
                                         const Tlps_Declaration **out_declaration)
{
    if (out_declaration == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_declaration = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= document->semantic->declaration_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_declaration =
        tlps_declaration_public(document->semantic->declarations[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_DeclarationsBegin(const Tlps_Document *document,
                                             Tlps_Iterator **out_iterator)
{
    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_DECLARATIONS,
                                document->semantic,
                                document,
                                document->semantic->declaration_count,
                                out_iterator);
}
