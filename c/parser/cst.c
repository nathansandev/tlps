#include "parser/parser_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static Tlps_Bool position_before(Tlps_SourcePosition left,
                                  Tlps_SourcePosition right)
{
    return left.byte_offset < right.byte_offset ? TLPS_TRUE : TLPS_FALSE;
}

static Tlps_Status parser_alloc(Tlps_CstParser *parser,
                                size_t size,
                                size_t alignment,
                                void **out_pointer)
{
    Tlps_Status status;

    status = tlps_arena_alloc(parser->arena, size, alignment, out_pointer);
    if (status != TLPS_STATUS_OK && parser->status == TLPS_STATUS_OK)
    {
        parser->status = status;
    }
    return status;
}

const char *tlps_cst_node_kind_name(Tlps_CstNodeKind kind)
{
    switch (kind)
    {
    case TLPS_CST_ERROR:
        return "Error";
    case TLPS_CST_MISSING:
        return "Missing";
    case TLPS_CST_TOKEN:
        return "Token";
    case TLPS_CST_TRIVIA:
        return "Trivia";
    case TLPS_CST_EOF:
        return "EOF";
    case TLPS_CST_DOCUMENT:
        return "Document";
    case TLPS_CST_CONST_DECL:
        return "ConstDecl";
    case TLPS_CST_STRUCT_DECL:
        return "StructDecl";
    case TLPS_CST_TYPE_DECL:
        return "TypeDecl";
    case TLPS_CST_ENUM_DECL:
        return "EnumDecl";
    case TLPS_CST_DEFAULT_DECL:
        return "DefaultDecl";
    case TLPS_CST_STRUCT_FIELD:
        return "StructField";
    case TLPS_CST_ENUM_MEMBER:
        return "EnumMember";
    case TLPS_CST_OBJECT_ENTRY:
        return "ObjectEntry";
    case TLPS_CST_STRUCT_ENTRY:
        return "StructEntry";
    case TLPS_CST_TYPE_EXPR:
        return "TypeExpr";
    case TLPS_CST_TYPE_PRIMARY:
        return "TypePrimary";
    case TLPS_CST_TYPE_NAME:
        return "TypeName";
    case TLPS_CST_TYPE_CONSTRUCTOR:
        return "TypeConstructor";
    case TLPS_CST_VALUE_NULL:
        return "ValueNull";
    case TLPS_CST_VALUE_BOOL:
        return "ValueBool";
    case TLPS_CST_VALUE_STRING:
        return "ValueString";
    case TLPS_CST_VALUE_NUMBER:
        return "ValueNumber";
    case TLPS_CST_VALUE_REF:
        return "ValueRef";
    case TLPS_CST_VALUE_ARRAY:
        return "ValueArray";
    case TLPS_CST_VALUE_OBJECT:
        return "ValueObject";
    case TLPS_CST_VALUE_STRUCT:
        return "ValueStruct";
    default:
        return "Unknown";
    }
}

Tlps_Bool tlps_cst_node_is_error(const Tlps_CstNode *node)
{
    return node != NULL && node->kind == TLPS_CST_ERROR ? TLPS_TRUE : TLPS_FALSE;
}

Tlps_Bool tlps_cst_node_is_missing(const Tlps_CstNode *node)
{
    return node != NULL && node->kind == TLPS_CST_MISSING &&
                   node->synthetic == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

Tlps_CstNode *tlps_parser_alloc_node(Tlps_CstParser *parser,
                                     Tlps_CstNodeKind kind)
{
    Tlps_CstNode *node;

    if (parser == NULL || parser->arena == NULL ||
        parser->status != TLPS_STATUS_OK)
    {
        return NULL;
    }
    if (parser->node_count == SIZE_MAX)
    {
        parser->status = TLPS_STATUS_OVERFLOW;
        return NULL;
    }
    ++parser->node_count;
    if (parser->node_count > parser->node_budget && parser->stopped == TLPS_FALSE)
    {
        parser->stopped = TLPS_TRUE;
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_LIMIT,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("parser node budget exceeded"),
                         tlps_parser_text("parser"));
    }
    if (parser_alloc(parser,
                     sizeof(*node),
                     tlps_default_alignment(),
                     (void **)&node) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    memset(node, 0, sizeof(*node));
    node->kind = kind;
    node->token_index = SIZE_MAX;
    if (kind == TLPS_CST_ERROR)
    {
        ++parser->tree->error_node_count;
    }
    return node;
}

Tlps_CstNode *tlps_parser_make_leaf(Tlps_CstParser *parser,
                                    Tlps_CstNodeKind kind,
                                    Tlps_Token token,
                                    size_t token_index)
{
    Tlps_CstNode *node;

    if (parser == NULL || parser->status != TLPS_STATUS_OK)
    {
        return NULL;
    }
    if (parser_alloc(parser,
                     sizeof(*node),
                     tlps_default_alignment(),
                     (void **)&node) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    memset(node, 0, sizeof(*node));
    node->kind = kind;
    node->span = token.span;
    node->token = token;
    node->token_index = token_index;
    if (token.diagnostic_code != 0)
    {
        node->error = token.diagnostic_message;
        tlps_parser_note_token(parser, &token);
    }
    if (kind == TLPS_CST_ERROR)
    {
        ++parser->tree->error_node_count;
    }
    return node;
}

Tlps_Status tlps_parser_add_child(Tlps_CstParser *parser,
                                  Tlps_CstNode *parent,
                                  Tlps_CstNode *child)
{
    size_t capacity;
    Tlps_CstNode **children;

    if (parent == NULL || child == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (parent->child_count == parent->child_capacity)
    {
        capacity = parent->child_capacity == 0u ? 4u : parent->child_capacity;
        if (capacity > SIZE_MAX / 2u)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        capacity *= 2u;
        if (parser_alloc(parser,
                         capacity * sizeof(*children),
                         tlps_default_alignment(),
                         (void **)&children) != TLPS_STATUS_OK)
        {
            return parser->status;
        }
        if (parent->children != NULL)
        {
            memcpy(children,
                   parent->children,
                   parent->child_count * sizeof(*children));
        }
        parent->children = children;
        parent->child_capacity = capacity;
    }
    parent->children[parent->child_count] = child;
    ++parent->child_count;
    return TLPS_STATUS_OK;
}

Tlps_SourceSpan tlps_parser_span_of_children(const Tlps_CstNode *node)
{
    Tlps_SourceSpan result = {{0u, 1u, 1u}, {0u, 1u, 1u}};
    size_t index;

    if (node == NULL || node->child_count == 0u)
    {
        return result;
    }
    result = node->children[0]->span;
    for (index = 1u; index < node->child_count; ++index)
    {
        const Tlps_SourceSpan span = node->children[index]->span;

        if (position_before(span.start, result.start) == TLPS_TRUE)
        {
            result.start = span.start;
        }
        if (position_before(result.end, span.end) == TLPS_TRUE)
        {
            result.end = span.end;
        }
    }
    return result;
}

Tlps_TextView tlps_parser_text(const char *text)
{
    Tlps_TextView result;

    result.data = text;
    result.length = text == NULL ? 0u : strlen(text);
    return result;
}

Tlps_TextView tlps_parser_format(Tlps_CstParser *parser,
                                 const char *format,
                                 const char *argument)
{
    int required;
    char *text;
    Tlps_TextView result = {NULL, 0u};

    if (parser == NULL || format == NULL)
    {
        return result;
    }
    required = snprintf(NULL, 0, format, argument);
    if (required < 0 || (size_t)required > SIZE_MAX - 1u)
    {
        parser->status = TLPS_STATUS_OVERFLOW;
        return result;
    }
    if (parser_alloc(parser,
                     (size_t)required + 1u,
                     tlps_default_alignment(),
                     (void **)&text) != TLPS_STATUS_OK)
    {
        return result;
    }
    (void)snprintf(text, (size_t)required + 1u, format, argument);
    result.data = text;
    result.length = (size_t)required;
    return result;
}

static Tlps_Status append_tree_diagnostic(Tlps_CstParser *parser,
                                          Tlps_CstDiagnostic diagnostic)
{
    Tlps_CstTree *tree = parser->tree;
    Tlps_CstDiagnostic *records;
    size_t capacity;

    if (tree->diagnostics_truncated == TLPS_TRUE)
    {
        return TLPS_STATUS_OK;
    }
    if (tree->diagnostic_count >= parser->limits.max_diagnostics)
    {
        diagnostic.code = TLPS_DIAGNOSTIC_TRUNCATED;
        diagnostic.phase = TLPS_DIAGNOSTIC_PHASE_SYNTAX;
        diagnostic.message = tlps_parser_text(
            "diagnostic limit reached; further diagnostics suppressed");
        diagnostic.origin = tlps_parser_text("diagnostic-limit");
        diagnostic.path = (Tlps_TextView){NULL, 0u};
        diagnostic.related_count = 0u;
        tree->diagnostics_truncated = TLPS_TRUE;
    }
    if (tree->diagnostic_count == tree->diagnostic_capacity)
    {
        capacity = tree->diagnostic_capacity == 0u ? 8u : tree->diagnostic_capacity;
        if (capacity > SIZE_MAX / 2u)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        capacity *= 2u;
        if (parser_alloc(parser,
                         capacity * sizeof(*records),
                         tlps_default_alignment(),
                         (void **)&records) != TLPS_STATUS_OK)
        {
            return parser->status;
        }
        if (tree->diagnostics != NULL)
        {
            memcpy(records,
                   tree->diagnostics,
                   tree->diagnostic_count * sizeof(*records));
        }
        tree->diagnostics = records;
        tree->diagnostic_capacity = capacity;
    }
    tree->diagnostics[tree->diagnostic_count] = diagnostic;
    ++tree->diagnostic_count;
    return TLPS_STATUS_OK;
}

void tlps_parser_note(Tlps_CstParser *parser,
                      Tlps_SourceSpan span,
                      Tlps_DiagnosticCode code,
                      Tlps_DiagnosticPhase phase,
                      Tlps_TextView message,
                      Tlps_TextView origin)
{
    Tlps_CstDiagnostic diagnostic;

    if (parser == NULL || message.data == NULL || message.length == 0u ||
        parser->status != TLPS_STATUS_OK)
    {
        return;
    }
    memset(&diagnostic, 0, sizeof(diagnostic));
    diagnostic.code = code;
    diagnostic.phase = phase;
    diagnostic.span = span;
    diagnostic.message = message;
    diagnostic.origin = origin;
    if (append_tree_diagnostic(parser, diagnostic) != TLPS_STATUS_OK &&
        parser->status == TLPS_STATUS_OK)
    {
        parser->status = TLPS_STATUS_OUT_OF_MEMORY;
    }
}

void tlps_parser_note_token(Tlps_CstParser *parser,
                            const Tlps_Token *token)
{
    if (parser == NULL || token == NULL || token->diagnostic_code == 0)
    {
        return;
    }
    tlps_parser_note(parser,
                     token->diagnostic_span,
                     token->diagnostic_code,
                     token->diagnostic_phase,
                     token->diagnostic_message,
                     tlps_parser_text("lexer"));
}

Tlps_Bool tlps_parser_enter_value(Tlps_CstParser *parser)
{
    if (parser == NULL || parser->status != TLPS_STATUS_OK ||
        parser->stopped == TLPS_TRUE)
    {
        return TLPS_FALSE;
    }
    if ((uint64_t)parser->value_depth >= parser->limits.max_depth)
    {
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_LIMIT,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("maximum value depth exceeded"),
                         tlps_parser_text("parser"));
        parser->stopped = TLPS_TRUE;
        parser->status = TLPS_STATUS_LIMIT_EXCEEDED;
        return TLPS_FALSE;
    }
    ++parser->value_depth;
    return TLPS_TRUE;
}

void tlps_parser_leave_value(Tlps_CstParser *parser)
{
    if (parser != NULL && parser->value_depth != 0u)
    {
        --parser->value_depth;
    }
}

Tlps_Bool tlps_parser_enter_type(Tlps_CstParser *parser)
{
    if (parser == NULL || parser->status != TLPS_STATUS_OK ||
        parser->stopped == TLPS_TRUE)
    {
        return TLPS_FALSE;
    }
    if ((uint64_t)parser->type_depth >= parser->limits.max_type_depth)
    {
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_LIMIT,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("maximum type expression depth exceeded"),
                         tlps_parser_text("parser"));
        parser->stopped = TLPS_TRUE;
        parser->status = TLPS_STATUS_LIMIT_EXCEEDED;
        return TLPS_FALSE;
    }
    ++parser->type_depth;
    return TLPS_TRUE;
}

void tlps_parser_leave_type(Tlps_CstParser *parser)
{
    if (parser != NULL && parser->type_depth != 0u)
    {
        --parser->type_depth;
    }
}

Tlps_SourceSpan tlps_parser_insertion_span(Tlps_CstParser *parser)
{
    Tlps_SourceSpan span = {{0u, 1u, 1u}, {0u, 1u, 1u}};
    size_t index;
    Tlps_ByteView source;

    if (parser == NULL)
    {
        return span;
    }
    source = parser->source;
    index = parser->position;
    while (index < parser->tokens->count &&
           Tlps_TokenKind_IsTrivia(parser->tokens->items[index].kind) == TLPS_TRUE)
    {
        ++index;
    }
    if (index < parser->tokens->count)
    {
        span.start = parser->tokens->items[index].span.start;
        span.end = span.start;
        return span;
    }
    span.start.byte_offset = (uint64_t)source.length;
    span.end = span.start;
    (void)Tlps_Source_PositionAt(source, source.length, &span.start);
    span.end = span.start;
    return span;
}

Tlps_CstNode *tlps_parser_make_missing(Tlps_CstParser *parser,
                                       Tlps_TokenKind expected)
{
    Tlps_CstNode *node;
    Tlps_TextView message;

    node = tlps_parser_alloc_node(parser, TLPS_CST_MISSING);
    if (node == NULL)
    {
        return NULL;
    }
    node->synthetic = TLPS_TRUE;
    node->expected = expected;
    node->span = tlps_parser_insertion_span(parser);
    message = tlps_parser_format(parser,
                                 "missing %s",
                                 Tlps_TokenKind_Name(expected));
    if (message.data == NULL)
    {
        message = tlps_parser_text("missing expected token");
    }
    node->error = message;
    ++parser->tree->missing_token_count;
    tlps_parser_note(parser,
                     node->span,
                     TLPS_DIAGNOSTIC_SYNTAX,
                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                     message,
                     tlps_parser_text("parser"));
    return node;
}

Tlps_Status tlps_cst_parse(Tlps_Arena *arena,
                           Tlps_ByteView source,
                           const Tlps_TokenStream *tokens,
                           const Tlps_Limits *limits,
                           Tlps_CstTree *out_tree)
{
    Tlps_CstParser parser;
    Tlps_Limits normalized;
    size_t budget;

    if (arena == NULL || tokens == NULL || out_tree == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_tree, 0, sizeof(*out_tree));
    if (tlps_limits_normalize(limits, &normalized) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (source.length != 0u && source.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(&parser, 0, sizeof(parser));
    parser.arena = arena;
    parser.source = source;
    parser.tokens = tokens;
    parser.limits = normalized;
    parser.tree = out_tree;
    parser.status = TLPS_STATUS_OK;
    if (tokens->count > (SIZE_MAX - 64u) / 8u)
    {
        budget = SIZE_MAX;
    }
    else
    {
        budget = tokens->count * 8u + 64u;
        if (source.length > SIZE_MAX - budget)
        {
            budget = SIZE_MAX;
        }
        else
        {
            budget += source.length;
        }
    }
    parser.node_budget = budget;
    out_tree->source = source;
    out_tree->tokens = tokens;
    out_tree->root = tlps_parse_document(&parser);
    if (parser.status != TLPS_STATUS_OK)
    {
        return parser.status;
    }
    if (out_tree->root == NULL)
    {
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_cst_reconstruct(const Tlps_CstTree *tree,
                                 Tlps_ByteView *out_source)
{
    if (tree == NULL || tree->tokens == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return Tlps_TokenStream_Reconstruct(tree->tokens, out_source);
}

Tlps_Bool tlps_cst_has_errors(const Tlps_CstTree *tree)
{
    if (tree == NULL)
    {
        return TLPS_FALSE;
    }
    return tree->diagnostic_count != 0u || tree->missing_token_count != 0u ||
                   tree->error_node_count != 0u
               ? TLPS_TRUE
               : TLPS_FALSE;
}
