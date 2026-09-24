#include "parser/parser_internal.h"

#include <stddef.h>

static void add_child(Tlps_CstParser *parser,
                      Tlps_CstNode *parent,
                      Tlps_CstNode *child)
{
    if (parent != NULL && child != NULL)
    {
        (void)tlps_parser_add_child(parser, parent, child);
    }
}

static Tlps_Bool is_declaration_keyword(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_CONST || kind == TLPS_TOKEN_STRUCT ||
                   kind == TLPS_TOKEN_TYPE || kind == TLPS_TOKEN_ENUM ||
                   kind == TLPS_TOKEN_DEFAULT
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool brace_comma_sync(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_EOF || kind == TLPS_TOKEN_RBRACE ||
                   kind == TLPS_TOKEN_COMMA || kind == TLPS_TOKEN_SEMICOLON ||
                   is_declaration_keyword(kind) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool bracket_comma_sync(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_EOF || kind == TLPS_TOKEN_RBRACK ||
                   kind == TLPS_TOKEN_COMMA || kind == TLPS_TOKEN_SEMICOLON ||
                   is_declaration_keyword(kind) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool value_start(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_NULL || kind == TLPS_TOKEN_BOOLEAN ||
                   kind == TLPS_TOKEN_STRING || kind == TLPS_TOKEN_NUMBER ||
                   kind == TLPS_TOKEN_LBRACK || kind == TLPS_TOKEN_LBRACE ||
                   kind == TLPS_TOKEN_IDENTIFIER
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_CstNode *leaf_trivia(Tlps_CstParser *parser)
{
    Tlps_Token token = tlps_parser_current(parser);
    size_t index = parser->position;

    ++parser->position;
    return tlps_parser_make_leaf(parser, TLPS_CST_TRIVIA, token, index);
}

static void eat_trivia(Tlps_CstParser *parser, Tlps_CstNode *parent)
{
    while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
           Tlps_TokenKind_IsTrivia(tlps_parser_current(parser).kind) == TLPS_TRUE)
    {
        add_child(parser, parent, leaf_trivia(parser));
    }
}

Tlps_CstNode *tlps_parse_struct_entry(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_STRUCT_ENTRY);

    if (node == NULL) return NULL;
    if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER ||
        tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
    {
        tlps_parser_take(parser, node);
    }
    else
    {
        add_child(parser, node, tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("expected struct entry key"),
                         tlps_parser_text("parser"));
    }
    eat_trivia(parser, node);
    tlps_parser_expect(parser, node, TLPS_TOKEN_ASSIGN);
    eat_trivia(parser, node);
    add_child(parser, node, tlps_parse_value(parser));
    node->span = tlps_parser_span_of_children(node);
    return node;
}

Tlps_CstNode *tlps_parse_object_entry(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_OBJECT_ENTRY);

    if (node == NULL) return NULL;
    if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER ||
        tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
    {
        tlps_parser_take(parser, node);
    }
    else
    {
        add_child(parser, node, tlps_parser_make_missing(parser, TLPS_TOKEN_IDENTIFIER));
        tlps_parser_note(parser,
                         tlps_parser_insertion_span(parser),
                         TLPS_DIAGNOSTIC_SYNTAX,
                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                         tlps_parser_text("expected object key"),
                         tlps_parser_text("parser"));
    }
    eat_trivia(parser, node);
    tlps_parser_expect(parser, node, TLPS_TOKEN_COLON);
    eat_trivia(parser, node);
    add_child(parser, node, tlps_parse_value(parser));
    node->span = tlps_parser_span_of_children(node);
    return node;
}

Tlps_CstNode *tlps_parse_struct_value(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_STRUCT);

    if (node == NULL) return NULL;
    tlps_parser_expect(parser, node, TLPS_TOKEN_IDENTIFIER);
    eat_trivia(parser, node);
    if (tlps_parser_peek(parser) == TLPS_TOKEN_BANG)
    {
        tlps_parser_expect(parser, node, TLPS_TOKEN_BANG);
        eat_trivia(parser, node);
    }
    tlps_parser_expect(parser, node, TLPS_TOKEN_LBRACE);
    eat_trivia(parser, node);
    while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
           parser->stopped == TLPS_FALSE &&
           tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE)
    {
        size_t before = parser->position;
        Tlps_CstNode *entry;

        if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER ||
            tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
        {
            entry = tlps_parse_struct_entry(parser);
            add_child(parser, node, entry);
            eat_trivia(parser, node);
            if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
            {
                tlps_parser_take(parser, node);
                eat_trivia(parser, node);
                if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE)
                {
                    break;
                }
                continue;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE)
            {
                break;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER ||
                tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
            {
                add_child(parser,
                          node,
                          tlps_parser_make_missing(parser, TLPS_TOKEN_COMMA));
                tlps_parser_note(parser,
                                 tlps_parser_insertion_span(parser),
                                 TLPS_DIAGNOSTIC_SYNTAX,
                                 TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                 tlps_parser_text("expected ',' between struct entries"),
                                 tlps_parser_text("parser"));
                continue;
            }
            entry = tlps_parser_recover_until(parser,
                                              brace_comma_sync,
                                              "expected struct entry or '}'");
            add_child(parser, node, entry);
            eat_trivia(parser, node);
            if (parser->position == before &&
                tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE &&
                tlps_parser_at_eof(parser) == TLPS_FALSE)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(
                              parser,
                              "unexpected token in struct instantiation"));
                eat_trivia(parser, node);
            }
            continue;
        }
        if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(
                          parser,
                          "unexpected comma in struct instantiation"));
            eat_trivia(parser, node);
            continue;
        }
        entry = tlps_parser_recover_until(parser,
                                          brace_comma_sync,
                                          "expected struct entry");
        add_child(parser, node, entry);
        eat_trivia(parser, node);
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
                          "unexpected token in struct instantiation"));
            eat_trivia(parser, node);
        }
    }
    tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACE);
    node->span = tlps_parser_span_of_children(node);
    return node;
}

Tlps_CstNode *tlps_parse_array_value(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_ARRAY);

    if (node == NULL) return NULL;
    tlps_parser_expect(parser, node, TLPS_TOKEN_LBRACK);
    eat_trivia(parser, node);
    if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACK)
    {
        tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACK);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
           parser->stopped == TLPS_FALSE &&
           tlps_parser_peek(parser) != TLPS_TOKEN_RBRACK)
    {
        size_t before = parser->position;
        Tlps_CstNode *element;

        if (value_start(tlps_parser_peek(parser)) == TLPS_TRUE)
        {
            element = tlps_parse_value(parser);
            add_child(parser, node, element);
            eat_trivia(parser, node);
            if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
            {
                tlps_parser_take(parser, node);
                eat_trivia(parser, node);
                if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACK)
                {
                    break;
                }
                continue;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACK)
            {
                break;
            }
            if (value_start(tlps_parser_peek(parser)) == TLPS_TRUE)
            {
                add_child(parser,
                          node,
                          tlps_parser_make_missing(parser, TLPS_TOKEN_COMMA));
                tlps_parser_note(parser,
                                 tlps_parser_insertion_span(parser),
                                 TLPS_DIAGNOSTIC_SYNTAX,
                                 TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                 tlps_parser_text("expected ',' between array elements"),
                                 tlps_parser_text("parser"));
                continue;
            }
            element = tlps_parser_recover_until(parser,
                                                bracket_comma_sync,
                                                "expected array element or ']' ");
            add_child(parser, node, element);
            eat_trivia(parser, node);
            if (parser->position == before &&
                tlps_parser_peek(parser) != TLPS_TOKEN_RBRACK &&
                tlps_parser_at_eof(parser) == TLPS_FALSE)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(parser, "unexpected token in array"));
                eat_trivia(parser, node);
            }
            continue;
        }
        if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(parser, "unexpected comma in array"));
            eat_trivia(parser, node);
            continue;
        }
        element = tlps_parser_recover_until(parser,
                                            bracket_comma_sync,
                                            "expected array element");
        add_child(parser, node, element);
        eat_trivia(parser, node);
        if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACK ||
            tlps_parser_at_eof(parser) == TLPS_TRUE)
        {
            break;
        }
        if (parser->position == before)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(parser, "unexpected token in array"));
            eat_trivia(parser, node);
        }
    }
    tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACK);
    node->span = tlps_parser_span_of_children(node);
    return node;
}

Tlps_CstNode *tlps_parse_object_value(Tlps_CstParser *parser)
{
    Tlps_CstNode *node = tlps_parser_alloc_node(parser, TLPS_CST_VALUE_OBJECT);

    if (node == NULL) return NULL;
    tlps_parser_expect(parser, node, TLPS_TOKEN_LBRACE);
    eat_trivia(parser, node);
    if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE)
    {
        tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACE);
        node->span = tlps_parser_span_of_children(node);
        return node;
    }
    while (tlps_parser_at_eof(parser) == TLPS_FALSE &&
           parser->stopped == TLPS_FALSE &&
           tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE)
    {
        size_t before = parser->position;
        Tlps_CstNode *entry;

        if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER ||
            tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
        {
            entry = tlps_parse_object_entry(parser);
            add_child(parser, node, entry);
            eat_trivia(parser, node);
            if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
            {
                tlps_parser_take(parser, node);
                eat_trivia(parser, node);
                if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE)
                {
                    break;
                }
                continue;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE)
            {
                break;
            }
            if (tlps_parser_peek(parser) == TLPS_TOKEN_IDENTIFIER ||
                tlps_parser_peek(parser) == TLPS_TOKEN_STRING)
            {
                add_child(parser,
                          node,
                          tlps_parser_make_missing(parser, TLPS_TOKEN_COMMA));
                tlps_parser_note(parser,
                                 tlps_parser_insertion_span(parser),
                                 TLPS_DIAGNOSTIC_SYNTAX,
                                 TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                 tlps_parser_text("expected ',' between object entries"),
                                 tlps_parser_text("parser"));
                continue;
            }
            entry = tlps_parser_recover_until(parser,
                                              brace_comma_sync,
                                              "expected object entry or '}'");
            add_child(parser, node, entry);
            eat_trivia(parser, node);
            if (parser->position == before &&
                tlps_parser_peek(parser) != TLPS_TOKEN_RBRACE &&
                tlps_parser_at_eof(parser) == TLPS_FALSE)
            {
                add_child(parser,
                          node,
                          tlps_parser_take_error(parser, "unexpected token in object"));
                eat_trivia(parser, node);
            }
            continue;
        }
        if (tlps_parser_peek(parser) == TLPS_TOKEN_COMMA)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(parser, "unexpected comma in object"));
            eat_trivia(parser, node);
            continue;
        }
        if (tlps_parser_peek(parser) == TLPS_TOKEN_CONST ||
            tlps_parser_peek(parser) == TLPS_TOKEN_STRUCT ||
            tlps_parser_peek(parser) == TLPS_TOKEN_TYPE ||
            tlps_parser_peek(parser) == TLPS_TOKEN_ENUM ||
            tlps_parser_peek(parser) == TLPS_TOKEN_DEFAULT)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(
                          parser,
                          "keyword is not a valid bare object key"));
            eat_trivia(parser, node);
            continue;
        }
        entry = tlps_parser_recover_until(parser,
                                          brace_comma_sync,
                                          "expected object entry");
        add_child(parser, node, entry);
        eat_trivia(parser, node);
        if (tlps_parser_peek(parser) == TLPS_TOKEN_RBRACE ||
            tlps_parser_at_eof(parser) == TLPS_TRUE)
        {
            break;
        }
        if (parser->position == before)
        {
            add_child(parser,
                      node,
                      tlps_parser_take_error(parser, "unexpected token in object"));
            eat_trivia(parser, node);
        }
    }
    tlps_parser_expect(parser, node, TLPS_TOKEN_RBRACE);
    node->span = tlps_parser_span_of_children(node);
    return node;
}
