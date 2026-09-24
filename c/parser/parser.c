#include "parser/parser_internal.h"

#include <stddef.h>
#include <string.h>

static Tlps_Bool is_declaration_keyword(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_CONST || kind == TLPS_TOKEN_STRUCT ||
                   kind == TLPS_TOKEN_TYPE || kind == TLPS_TOKEN_ENUM ||
                   kind == TLPS_TOKEN_DEFAULT
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool value_stop(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_COMMA || kind == TLPS_TOKEN_SEMICOLON ||
                   kind == TLPS_TOKEN_RBRACE || kind == TLPS_TOKEN_RBRACK ||
                   kind == TLPS_TOKEN_GT || kind == TLPS_TOKEN_EOF ||
                   is_declaration_keyword(kind) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool type_expression_start(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_IDENTIFIER || kind == TLPS_TOKEN_NULL
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool document_sync(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_EOF ||
                   is_declaration_keyword(kind) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool struct_body_sync(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_EOF || kind == TLPS_TOKEN_RBRACE ||
                   kind == TLPS_TOKEN_SEMICOLON || kind == TLPS_TOKEN_IDENTIFIER ||
                   is_declaration_keyword(kind) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static void add_child(Tlps_CstParser *parser,
                      Tlps_CstNode *parent,
                      Tlps_CstNode *child)
{
    if (parent != NULL && child != NULL)
    {
        (void)tlps_parser_add_child(parser, parent, child);
    }
}

static Tlps_CstNode *leaf_token(Tlps_CstParser *parser)
{
    Tlps_Token token;
    size_t index;
    Tlps_CstNodeKind kind;

    token = tlps_parser_current(parser);
    index = parser->position;
    if (tlps_parser_at_eof(parser) == TLPS_TRUE)
    {
        return tlps_parser_make_missing(parser, TLPS_TOKEN_EOF);
    }
    ++parser->position;
    kind = token.kind == TLPS_TOKEN_ERROR ? TLPS_CST_ERROR : TLPS_CST_TOKEN;
    return tlps_parser_make_leaf(parser, kind, token, index);
}

static Tlps_CstNode *leaf_trivia(Tlps_CstParser *parser)
{
    Tlps_Token token;
    size_t index;

    token = tlps_parser_current(parser);
    index = parser->position;
    ++parser->position;
    return tlps_parser_make_leaf(parser, TLPS_CST_TRIVIA, token, index);
}

static Tlps_CstNode *leaf_forced(Tlps_CstParser *parser)
{
    Tlps_Token token;
    size_t index;
    Tlps_CstNodeKind kind;
    Tlps_CstNode *node;

    token = tlps_parser_current(parser);
    index = parser->position;
    ++parser->position;
    if (token.kind == TLPS_TOKEN_EOF)
    {
        kind = TLPS_CST_EOF;
    }
    else if (Tlps_TokenKind_IsTrivia(token.kind) == TLPS_TRUE)
    {
        kind = TLPS_CST_TRIVIA;
    }
    else if (token.kind == TLPS_TOKEN_ERROR)
    {
        kind = TLPS_CST_ERROR;
    }
    else
    {
        kind = TLPS_CST_TOKEN;
    }
    node = tlps_parser_make_leaf(parser, kind, token, index);
    return node;
}

Tlps_Token tlps_parser_current(const Tlps_CstParser *parser)
{
    Tlps_Token token;

    memset(&token, 0, sizeof(token));
    token.kind = TLPS_TOKEN_EOF;
    if (parser == NULL || parser->tokens == NULL ||
        parser->position >= parser->tokens->count)
    {
        return token;
    }
    return parser->tokens->items[parser->position];
}

Tlps_Bool tlps_parser_at_eof(const Tlps_CstParser *parser)
{
    return parser == NULL || parser->tokens == NULL ||
                   parser->position >= parser->tokens->count ||
                   parser->tokens->items[parser->position].kind == TLPS_TOKEN_EOF
               ? TLPS_TRUE
               : TLPS_FALSE;
}

Tlps_TokenKind tlps_parser_peek_ahead(const Tlps_CstParser *parser,
                                      size_t lookahead)
{
    size_t index;
    size_t seen = 0u;

    if (parser == NULL || parser->tokens == NULL)
    {
        return TLPS_TOKEN_EOF;
    }
    for (index = parser->position; index < parser->tokens->count; ++index)
    {
        Tlps_TokenKind kind = parser->tokens->items[index].kind;

        if (Tlps_TokenKind_IsTrivia(kind) == TLPS_TRUE)
        {
            continue;
        }
        if (seen == lookahead)
        {
            return kind;
        }
        ++seen;
    }
    return TLPS_TOKEN_EOF;
}

Tlps_TokenKind tlps_parser_peek(const Tlps_CstParser *parser)
{
    return tlps_parser_peek_ahead(parser, 0u);
}

void tlps_parser_eat_trivia(Tlps_CstParser *parser, Tlps_CstNode *parent)
{
    while (parser != NULL && tlps_parser_at_eof(parser) == TLPS_FALSE &&
           Tlps_TokenKind_IsTrivia(tlps_parser_current(parser).kind) == TLPS_TRUE)
    {
        add_child(parser, parent, leaf_trivia(parser));
    }
}

void tlps_parser_take(Tlps_CstParser *parser, Tlps_CstNode *parent)
{
    tlps_parser_eat_trivia(parser, parent);
    if (tlps_parser_at_eof(parser) == TLPS_TRUE)
    {
        add_child(parser, parent, tlps_parser_make_missing(parser, TLPS_TOKEN_EOF));
        return;
    }
    add_child(parser, parent, leaf_token(parser));
}

void tlps_parser_expect(Tlps_CstParser *parser,
                        Tlps_CstNode *parent,
                        Tlps_TokenKind expected)
{
    if (tlps_parser_peek(parser) == expected)
    {
        tlps_parser_take(parser, parent);
        return;
    }
    add_child(parser, parent, tlps_parser_make_missing(parser, expected));
}

void tlps_parser_expect_identifier(Tlps_CstParser *parser,
                                   Tlps_CstNode *parent)
{
    Tlps_TokenKind kind = tlps_parser_peek(parser);

    if (kind == TLPS_TOKEN_IDENTIFIER)
    {
        tlps_parser_take(parser, parent);
        return;
    }
    if (is_declaration_keyword(kind) == TLPS_TRUE ||
        kind == TLPS_TOKEN_BOOLEAN || kind == TLPS_TOKEN_NULL)
    {
        Tlps_CstNode *error = tlps_parser_alloc_node(parser, TLPS_CST_ERROR);
        Tlps_TextView message = tlps_parser_text(
            "keyword cannot be used as identifier");

        if (error == NULL)
        {
            return;
        }
        error->error = message;
        tlps_parser_eat_trivia(parser, error);
        if (tlps_parser_at_eof(parser) == TLPS_FALSE)
        {
            add_child(parser, error, leaf_token(parser));
        }
        else
        {
            add_child(parser, error, tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
        }
        error->span = tlps_parser_span_of_children(error);
        tlps_parser_note(parser,
                         error->span,
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         message,
                         tlps_parser_text("parser"));
        add_child(parser, parent, error);
        return;
    }
    add_child(parser, parent, tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
    tlps_parser_note(parser,
                     tlps_parser_insertion_span(parser),
                     TLPS_DIAGNOSTIC_SYNTAX,
                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                     tlps_parser_text("expected identifier"),
                     tlps_parser_text("parser"));
}

void tlps_parser_optional_semicolon(Tlps_CstParser *parser,
                                    Tlps_CstNode *parent)
{
    tlps_parser_eat_trivia(parser, parent);
    if (tlps_parser_peek(parser) == TLPS_TOKEN_SEMICOLON)
    {
        tlps_parser_take(parser, parent);
    }
}

Tlps_CstNode *tlps_parser_take_error(Tlps_CstParser *parser,
                                     const char *message)
{
    Tlps_CstNode *node;

    node = tlps_parser_alloc_node(parser, TLPS_CST_ERROR);
    if (node == NULL)
    {
        return NULL;
    }
    node->error = tlps_parser_text(message);
    tlps_parser_eat_trivia(parser, node);
    if (tlps_parser_at_eof(parser) == TLPS_TRUE)
    {
        add_child(parser, node, tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
    }
    else
    {
        Tlps_CstNode *leaf = leaf_token(parser);

        if (leaf != NULL && leaf->error.data == NULL)
        {
            leaf->error = node->error;
        }
        add_child(parser, node, leaf);
    }
    node->span = tlps_parser_span_of_children(node);
    if (node->span.start.byte_offset == 0u && node->span.end.byte_offset == 0u)
    {
        node->span = tlps_parser_insertion_span(parser);
    }
    tlps_parser_note(parser,
                     node->span,
                     TLPS_DIAGNOSTIC_SYNTAX,
                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                     node->error,
                     tlps_parser_text("parser"));
    ++parser->tree->recovery_steps;
    return node;
}

Tlps_CstNode *tlps_parser_recover_until(Tlps_CstParser *parser,
                                       Tlps_Bool (*sync)(Tlps_TokenKind),
                                       const char *message)
{
    Tlps_CstNode *node;

    if (parser == NULL || sync == NULL || tlps_parser_at_eof(parser) == TLPS_TRUE ||
        parser->stopped == TLPS_TRUE || sync(tlps_parser_peek(parser)) == TLPS_TRUE)
    {
        return NULL;
    }
    node = tlps_parser_alloc_node(parser, TLPS_CST_ERROR);
    if (node == NULL)
    {
        return NULL;
    }
    node->error = tlps_parser_text(message);
    tlps_parser_note(parser,
                     tlps_parser_current(parser).span,
                     TLPS_DIAGNOSTIC_SYNTAX,
                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                     node->error,
                     tlps_parser_text("parser"));
    while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
           parser->stopped == TLPS_FALSE)
    {
        Tlps_Token token = tlps_parser_current(parser);
        Tlps_CstNode *leaf;

        if (Tlps_TokenKind_IsTrivia(token.kind) == TLPS_TRUE)
        {
            add_child(parser, node, leaf_trivia(parser));
            continue;
        }
        if (sync(token.kind) == TLPS_TRUE)
        {
            break;
        }
        leaf = leaf_token(parser);
        if (leaf != NULL && leaf->error.data == NULL)
        {
            leaf->error = node->error;
            if (leaf->kind != TLPS_CST_ERROR)
            {
                leaf->kind = TLPS_CST_ERROR;
                ++parser->tree->error_node_count;
            }
        }
        add_child(parser, node, leaf);
        ++parser->tree->recovery_steps;
    }
    if (node->child_count == 0u)
    {
        return NULL;
    }
    node->span = tlps_parser_span_of_children(node);
    return node;
}

void tlps_parser_drain_remaining(Tlps_CstParser *parser,
                                 Tlps_CstNode *parent)
{
    while (parser != NULL && parser->position < parser->tokens->count)
    {
        Tlps_CstNode *leaf = leaf_forced(parser);

        add_child(parser, parent, leaf);
        if (leaf != NULL && leaf->kind == TLPS_CST_EOF)
        {
            return;
        }
    }
}

Tlps_CstNode *tlps_parse_document(Tlps_CstParser *parser)
{
    Tlps_CstNode *document;

    document = tlps_parser_alloc_node(parser, TLPS_CST_DOCUMENT);
    if (document == NULL)
    {
        return NULL;
    }
    tlps_parser_eat_trivia(parser, document);
    while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
           parser->stopped == TLPS_FALSE)
    {
        size_t before = parser->position;
        Tlps_CstNode *child;

        if (is_declaration_keyword(tlps_parser_peek(parser)) == TLPS_TRUE)
        {
            child = tlps_parse_declaration(parser);
            add_child(parser, document, child);
            tlps_parser_eat_trivia(parser, document);
            continue;
        }
        if (tlps_parser_peek(parser) == TLPS_TOKEN_ERROR)
        {
            /* Lexer errors are already classified. Keep each one as an error
               leaf so the document does not invent missing tokens or recovery
               steps for bytes the lexer already rejected. */
            add_child(parser, document, leaf_token(parser));
            tlps_parser_eat_trivia(parser, document);
            continue;
        }
        child = tlps_parser_recover_until(parser,
                                          document_sync,
                                          "expected declaration");
        add_child(parser, document, child);
        tlps_parser_eat_trivia(parser, document);
        if (parser->position == before &&
            tlps_parser_at_eof(parser) == TLPS_FALSE)
        {
            add_child(parser,
                      document,
                      tlps_parser_take_error(parser, "unexpected token"));
            tlps_parser_eat_trivia(parser, document);
        }
    }
    tlps_parser_drain_remaining(parser, document);
    document->span = tlps_parser_span_of_children(document);
    return document;
}

Tlps_CstNode *tlps_parse_declaration(Tlps_CstParser *parser)
{
    switch (tlps_parser_peek(parser))
    {
    case TLPS_TOKEN_CONST:
    {
        Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_CONST_DECL);
        if (node == NULL) return NULL;
        tlps_parser_expect(parser, node, TLPS_TOKEN_CONST);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect_identifier(parser, node);
        tlps_parser_eat_trivia(parser, node);
        if (tlps_parser_peek(parser) == TLPS_TOKEN_COLON)
        {
            tlps_parser_expect(parser, node, TLPS_TOKEN_COLON);
            tlps_parser_eat_trivia(parser, node);
            add_child(parser, node, tlps_parse_type_expression(parser));
            tlps_parser_eat_trivia(parser, node);
        }
        tlps_parser_expect(parser, node, TLPS_TOKEN_ASSIGN);
        tlps_parser_eat_trivia(parser, node);
        add_child(parser, node, tlps_parse_value(parser));
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_optional_semicolon(parser, node);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    case TLPS_TOKEN_STRUCT:
    {
        Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_STRUCT_DECL);
        if (node == NULL) return NULL;
        tlps_parser_expect(parser, node, TLPS_TOKEN_STRUCT);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect_identifier(parser, node);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect(parser, node, TLPS_TOKEN_LBRACE);
        tlps_parser_eat_trivia(parser, node);
        while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
               parser->stopped == TLPS_FALSE &&
               tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE)
        {
            size_t before = parser->position;
            Tlps_CstNode *field;

            if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER)
            {
                field = tlps_parse_struct_field(parser);
                add_child(parser, node, field);
                tlps_parser_eat_trivia(parser, node);
                if (tlps_parser_peek(parser) == TLPS_TOKEN_SEMICOLON)
                {
                    tlps_parser_take(parser, node);
                    tlps_parser_eat_trivia(parser, node);
                }
                continue;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(
                              parser,
                              "comma is not a struct field separator"));
                tlps_parser_eat_trivia(parser, node);
                continue;
            }
            field = tlps_parser_recover_until(parser,
                                              struct_body_sync,
                                              "expected struct field");
            add_child(parser, node, field);
            tlps_parser_eat_trivia(parser, node);
            if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE ||
                tlps_parser_at_eof(parser) == TLPS_TRUE)
            {
                break;
            }
            if (parser->position == before)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(
                              parser,
                              "unexpected token in struct body"));
                tlps_parser_eat_trivia(parser, node);
            }
        }
        tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACE);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_optional_semicolon(parser, node);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    case TLPS_TOKEN_TYPE:
    {
        Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_TYPE_DECL);
        if (node == NULL) return NULL;
        tlps_parser_expect(parser, node, TLPS_TOKEN_TYPE);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect_identifier(parser, node);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect(parser, node, TLPS_TOKEN_ASSIGN);
        tlps_parser_eat_trivia(parser, node);
        add_child(parser, node, tlps_parse_type_expression(parser));
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_optional_semicolon(parser, node);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    case TLPS_TOKEN_ENUM:
    {
        Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_ENUM_DECL);
        if (node == NULL) return NULL;
        tlps_parser_expect(parser, node, TLPS_TOKEN_ENUM);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect_identifier(parser, node);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect(parser, node, TLPS_TOKEN_COLON);
        tlps_parser_eat_trivia(parser, node);
        add_child(parser, node, tlps_parse_type_expression(parser));
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect(parser, node, TLPS_TOKEN_LBRACE);
        tlps_parser_eat_trivia(parser, node);
        while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
               parser->stopped == TLPS_FALSE &&
               tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE)
        {
            size_t before = parser->position;
            Tlps_CstNode *member;

            if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER)
            {
                member = tlps_parse_enum_member(parser);
                add_child(parser, node, member);
                tlps_parser_eat_trivia(parser, node);
                if (tlps_parser_peek(parser) == TLPS_TOKEN_SEMICOLON)
                {
                    tlps_parser_take(parser, node);
                    tlps_parser_eat_trivia(parser, node);
                }
                else if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
                {
                    add_child(parser,
                              node,
                              tlps_parser_take_error(
                                  parser,
                                  "enum members require semicolon separators, not commas"));
                    tlps_parser_eat_trivia(parser, node);
                }
                continue;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(
                              parser,
                              "enum members require semicolon separators, not commas"));
                tlps_parser_eat_trivia(parser, node);
                continue;
            }
            member = tlps_parser_recover_until(parser,
                                               struct_body_sync,
                                               "expected enum member");
            add_child(parser, node, member);
            tlps_parser_eat_trivia(parser, node);
            if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE ||
                tlps_parser_at_eof(parser) == TLPS_TRUE)
            {
                break;
            }
            if (parser->position == before)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(
                              parser,
                              "unexpected token in enum body"));
                tlps_parser_eat_trivia(parser, node);
            }
        }
        tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACE);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_optional_semicolon(parser, node);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    case TLPS_TOKEN_DEFAULT:
    {
        Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_DEFAULT_DECL);
        if (node == NULL) return NULL;
        tlps_parser_expect(parser, node, TLPS_TOKEN_DEFAULT);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_expect_identifier(parser, node);
        tlps_parser_eat_trivia(parser, node);
        tlps_parser_optional_semicolon(parser, node);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    default:
        return tlps_parser_recover_until(parser,
                                         document_sync,
                                         "expected declaration");
    }
}

Tlps_CstNode *tlps_parse_struct_field(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_STRUCT_FIELD);

    if (node == NULL) return NULL;
    tlps_parser_expect_identifier(parser, node);
    tlps_parser_eat_trivia(parser, node);
    switch (tlps_parser_peek(parser))
    {
    case TLPS_TOKEN_COLON:
        tlps_parser_expect(parser, node, TLPS_TOKEN_COLON);
        tlps_parser_eat_trivia(parser, node);
        add_child(parser, node, tlps_parse_type_expression(parser));
        tlps_parser_eat_trivia(parser, node);
        if (tlps_parser_peek(parser) == TLPS_TOKEN_ASSIGN)
        {
            tlps_parser_expect(parser, node, TLPS_TOKEN_ASSIGN);
            tlps_parser_eat_trivia(parser, node);
            add_child(parser, node, tlps_parse_value(parser));
            tlps_parser_eat_trivia(parser, node);
        }
        break;
    case TLPS_TOKEN_ASSIGN:
        tlps_parser_expect(parser, node, TLPS_TOKEN_ASSIGN);
        tlps_parser_eat_trivia(parser, node);
        add_child(parser, node, tlps_parse_value(parser));
        tlps_parser_eat_trivia(parser, node);
        break;
    default:
        add_child(parser, node, tlps_parser_make_missing(parser, TLPS_TOKEN_COLON));
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("expected ':' or '=' in struct field"),
                         tlps_parser_text("parser"));
        break;
    }
    node->span = tlps_parser_span_of_children(node);
    return node;
}

Tlps_CstNode *tlps_parse_enum_member(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_ENUM_MEMBER);

    if (node == NULL) return NULL;
    tlps_parser_expect_identifier(parser, node);
    tlps_parser_eat_trivia(parser, node);
    tlps_parser_expect(parser, node, TLPS_TOKEN_ASSIGN);
    tlps_parser_eat_trivia(parser, node);
    if (tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
    {
        Tlps_CstNode *value = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_STRING);
        if (value != NULL)
        {
            tlps_parser_take(parser, value);
            value->span = tlps_parser_span_of_children(value);
            add_child(parser, node, value);
        }
    }
    else if (tlps_parser_peek(parser) == TLPS_TOKEN_NUMBER)
    {
        Tlps_CstNode *value = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_NUMBER);
        if (value != NULL)
        {
            tlps_parser_take(parser, value);
            value->span = tlps_parser_span_of_children(value);
            add_child(parser, node, value);
        }
    }
    else
    {
        add_child(parser, node, tlps_parser_make_missing(parser, TLPS_TOKEN_STRING));
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("enum member requires a string or number literal"),
                         tlps_parser_text("parser"));
        if (tlps_parser_at_eof(parser) == TLPS_FALSE &&
            tlps_parser_peek(parser) != TLPS_TOKEN_IDENTIFIER &&
            tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE &&
            tlps_parser_peek(parser) != TLPS_TOKEN_SEMICOLON)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(parser, "unexpected enum member value"));
        }
    }
    tlps_parser_eat_trivia(parser, node);
    node->span = tlps_parser_span_of_children(node);
    return node;
}

Tlps_CstNode *tlps_parse_type_expression(Tlps_CstParser *parser)
{
    Tlps_CstNode *node;
    Tlps_CstNode *primary;

    if (tlps_parser_enter_type(parser) == TLPS_FALSE)
    {
        return NULL;
    }
    node = tlps_parser_alloc_node(parser, TLPS_CST_TYPE_EXPR);
    if (node == NULL)
    {
        tlps_parser_leave_type(parser);
        return NULL;
    }
    primary = tlps_parse_type_primary(parser);
    add_child(parser, node, primary);
    tlps_parser_eat_trivia(parser, node);
    while (tlps_parser_peek(parser) == TLPS_TOKEN_PIPE)
    {
        tlps_parser_expect(parser, node, TLPS_TOKEN_PIPE);
        tlps_parser_eat_trivia(parser, node);
        add_child(parser, node, tlps_parse_type_primary(parser));
        tlps_parser_eat_trivia(parser, node);
    }
    node->span = tlps_parser_span_of_children(node);
    tlps_parser_leave_type(parser);
    return node;
}

Tlps_CstNode *tlps_parse_type_primary(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_TYPE_PRIMARY);
    Tlps_TokenKind kind = tlps_parser_peek(parser);

    if (node == NULL) return NULL;
    if (kind == TLPS_TOKEN_IDENTIFIER || kind == TLPS_TOKEN_NULL)
    {
        if (tlps_parser_peek_ahead(parser, 1u) == TLPS_TOKEN_LT)
        {
            Tlps_CstNode *constructor =
                tlps_parser_alloc_node(parser, TLPS_CST_TYPE_CONSTRUCTOR);
            if (constructor == NULL) return node;
            tlps_parser_take(parser, constructor);
            tlps_parser_eat_trivia(parser, constructor);
            tlps_parser_expect(parser, constructor, TLPS_TOKEN_LT);
            tlps_parser_eat_trivia(parser, constructor);
            if (type_expression_start(tlps_parser_peek(parser)) == TLPS_TRUE)
            {
                add_child(parser,
                          constructor,
                          tlps_parse_type_expression(parser));
                tlps_parser_eat_trivia(parser, constructor);
            }
            else
            {
                Tlps_CstNode *missing_expr =
                    tlps_parser_alloc_node(parser, TLPS_CST_TYPE_EXPR);
                Tlps_CstNode *missing_primary =
                    tlps_parser_alloc_node(parser, TLPS_CST_TYPE_PRIMARY);
                if (missing_expr != NULL && missing_primary != NULL)
                {
                    add_child(parser,
                              missing_primary,
                              tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
                    missing_primary->span =
                        tlps_parser_span_of_children(missing_primary);
                    add_child(parser, missing_expr, missing_primary);
                    missing_expr->span = tlps_parser_span_of_children(missing_expr);
                    add_child(parser, constructor, missing_expr);
                }
                tlps_parser_note(parser,
                                 tlps_parser_insertion_span(parser),
                                 TLPS_DIAGNOSTIC_SYNTAX,
                                 TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                 tlps_parser_text("expected type expression"),
                                 tlps_parser_text("parser"));
            }
            while (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
            {
                tlps_parser_expect(parser, constructor, TLPS_TOKEN_COMMA);
                tlps_parser_eat_trivia(parser, constructor);
                if (tlps_parser_peek(parser) == TLPS_TOKEN_GT)
                {
                    break;
                }
                if (type_expression_start(tlps_parser_peek(parser)) == TLPS_TRUE)
                {
                    add_child(parser,
                              constructor,
                              tlps_parse_type_expression(parser));
                    tlps_parser_eat_trivia(parser, constructor);
                }
                else
                {
                    add_child(parser,
                              constructor,
                              tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
                    break;
                }
            }
            tlps_parser_expect(parser, constructor, TLPS_TOKEN_GT);
            tlps_parser_eat_trivia(parser, constructor);
            constructor->span = tlps_parser_span_of_children(constructor);
            add_child(parser, node, constructor);
        }
        else
        {
            Tlps_CstNode *name = tlps_parser_alloc_node(parser, TLPS_CST_TYPE_NAME);
            if (name != NULL)
            {
                tlps_parser_take(parser, name);
                name->span = tlps_parser_span_of_children(name);
                add_child(parser, node, name);
            }
        }
    }
    else
    {
        add_child(parser, node, tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("expected type name"),
                         tlps_parser_text("parser"));
    }
    node->span = tlps_parser_span_of_children(node);
    return node;
}

static Tlps_Bool looks_like_struct_instance(const Tlps_CstParser *parser)
{
    if (tlps_parser_peek_ahead(parser, 1u) == TLPS_TOKEN_LBRACE)
    {
        return TLPS_TRUE;
    }
    return tlps_parser_peek_ahead(parser, 1u) == TLPS_TOKEN_BANG &&
                   tlps_parser_peek_ahead(parser, 2u) == TLPS_TOKEN_LBRACE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

Tlps_CstNode *tlps_parse_value(Tlps_CstParser *parser)
{
    Tlps_CstNode *node;
    Tlps_CstNode *result = NULL;

    if (tlps_parser_enter_value(parser) == TLPS_FALSE)
    {
        return NULL;
    }
    switch (tlps_parser_peek(parser))
    {
    case TLPS_TOKEN_NULL:
        node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_NULL);
        if (node != NULL)
        {
            tlps_parser_take(parser, node);
            node->span = tlps_parser_span_of_children(node);
        }
        result = node;
        break;
    case TLPS_TOKEN_BOOLEAN:
        node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_BOOL);
        if (node != NULL)
        {
            tlps_parser_take(parser, node);
            node->span = tlps_parser_span_of_children(node);
        }
        result = node;
        break;
    case TLPS_TOKEN_STRING:
        node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_STRING);
        if (node != NULL)
        {
            tlps_parser_take(parser, node);
            node->span = tlps_parser_span_of_children(node);
        }
        result = node;
        break;
    case TLPS_TOKEN_NUMBER:
        node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_NUMBER);
        if (node != NULL)
        {
            tlps_parser_take(parser, node);
            node->span = tlps_parser_span_of_children(node);
        }
        result = node;
        break;
    case TLPS_TOKEN_LBRACK:
        result = tlps_parse_array_value(parser);
        break;
    case TLPS_TOKEN_LBRACE:
        result = tlps_parse_object_value(parser);
        break;
    case TLPS_TOKEN_IDENTIFIER:
        if (looks_like_struct_instance(parser) == TLPS_TRUE)
        {
            result = tlps_parse_struct_value(parser);
            break;
        }
        node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_REF);
        if (node != NULL)
        {
            tlps_parser_take(parser, node);
            node->span = tlps_parser_span_of_children(node);
        }
        result = node;
        break;
    default:
        node = tlps_parser_alloc_node(parser, TLPS_CST_ERROR);
        if (node == NULL) break;
        node->error = tlps_parser_text("expected value");
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         node->error,
                         tlps_parser_text("parser"));
        if (tlps_parser_at_eof(parser) == TLPS_FALSE &&
            value_stop(tlps_parser_peek(parser)) == TLPS_FALSE)
        {
            add_child(parser, node, tlps_parser_take_error(parser, "expected value"));
        }
        else
        {
            add_child(parser,
                      node,
                      tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
        }
        node->span = tlps_parser_span_of_children(node);
        result = node;
        break;
    }
    tlps_parser_leave_value(parser);
    return result;
}
