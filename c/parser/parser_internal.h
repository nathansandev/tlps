#ifndef TLPS_PARSER_INTERNAL_H
#define TLPS_PARSER_INTERNAL_H

#include "internal.h"
#include "parser/cst.h"

typedef struct Tlps_CstParser
{
    Tlps_Arena *arena;
    Tlps_ByteView source;
    const Tlps_TokenStream *tokens;
    Tlps_Limits limits;
    Tlps_CstTree *tree;
    size_t position;
    size_t node_count;
    size_t node_budget;
    size_t value_depth;
    size_t type_depth;
    Tlps_Bool stopped;
    Tlps_Status status;
} Tlps_CstParser;

Tlps_CstNode *tlps_parser_alloc_node(Tlps_CstParser *parser,
                                     Tlps_CstNodeKind kind);
Tlps_CstNode *tlps_parser_make_leaf(Tlps_CstParser *parser,
                                    Tlps_CstNodeKind kind,
                                    Tlps_Token token,
                                    size_t token_index);
Tlps_CstNode *tlps_parser_make_missing(Tlps_CstParser *parser,
                                       Tlps_TokenKind expected);
Tlps_Status tlps_parser_add_child(Tlps_CstParser *parser,
                                  Tlps_CstNode *parent,
                                  Tlps_CstNode *child);
Tlps_SourceSpan tlps_parser_span_of_children(const Tlps_CstNode *node);
Tlps_SourceSpan tlps_parser_insertion_span(Tlps_CstParser *parser);
Tlps_TextView tlps_parser_text(const char *text);
Tlps_TextView tlps_parser_format(Tlps_CstParser *parser,
                                 const char *format,
                                 const char *argument);
void tlps_parser_note(Tlps_CstParser *parser,
                      Tlps_SourceSpan span,
                      Tlps_DiagnosticCode code,
                      Tlps_DiagnosticPhase phase,
                      Tlps_TextView message,
                      Tlps_TextView origin);
void tlps_parser_note_token(Tlps_CstParser *parser,
                            const Tlps_Token *token);
void tlps_parser_take(Tlps_CstParser *parser, Tlps_CstNode *parent);
void tlps_parser_eat_trivia(Tlps_CstParser *parser, Tlps_CstNode *parent);
void tlps_parser_expect(Tlps_CstParser *parser,
                        Tlps_CstNode *parent,
                        Tlps_TokenKind expected);
void tlps_parser_expect_identifier(Tlps_CstParser *parser,
                                   Tlps_CstNode *parent);
void tlps_parser_optional_semicolon(Tlps_CstParser *parser,
                                    Tlps_CstNode *parent);
Tlps_TokenKind tlps_parser_peek(const Tlps_CstParser *parser);
Tlps_TokenKind tlps_parser_peek_ahead(const Tlps_CstParser *parser,
                                      size_t lookahead);
Tlps_Bool tlps_parser_at_eof(const Tlps_CstParser *parser);
Tlps_Token tlps_parser_current(const Tlps_CstParser *parser);
Tlps_CstNode *tlps_parser_take_error(Tlps_CstParser *parser,
                                     const char *message);
Tlps_CstNode *tlps_parser_recover_until(Tlps_CstParser *parser,
                                       Tlps_Bool (*sync)(Tlps_TokenKind),
                                       const char *message);
void tlps_parser_drain_remaining(Tlps_CstParser *parser,
                                 Tlps_CstNode *parent);
Tlps_Bool tlps_parser_enter_value(Tlps_CstParser *parser);
void tlps_parser_leave_value(Tlps_CstParser *parser);
Tlps_Bool tlps_parser_enter_type(Tlps_CstParser *parser);
void tlps_parser_leave_type(Tlps_CstParser *parser);

Tlps_CstNode *tlps_parse_document(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_declaration(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_type_expression(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_type_primary(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_value(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_array_value(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_object_value(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_struct_value(Tlps_CstParser *parser);

Tlps_CstNode *tlps_parse_struct_field(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_enum_member(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_object_entry(Tlps_CstParser *parser);
Tlps_CstNode *tlps_parse_struct_entry(Tlps_CstParser *parser);

#endif
