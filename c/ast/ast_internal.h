#ifndef TLPS_AST_INTERNAL_H
#define TLPS_AST_INTERNAL_H

#include "internal.h"
#include "ast/ast.h"

typedef struct Tlps_AstBuilder
{
    Tlps_Arena *arena;
    Tlps_Limits limits;
    Tlps_AstDocument *document;
    size_t value_depth;
    size_t type_depth;
    size_t walk_depth;
    Tlps_Status status;
} Tlps_AstBuilder;

void *tlps_ast_alloc(Tlps_AstBuilder *builder, size_t size);
Tlps_Status tlps_ast_append_pointer(Tlps_AstBuilder *builder,
                                    void ***items,
                                    size_t *count,
                                    size_t *capacity,
                                    void *item);
Tlps_TextView tlps_ast_copy_text(Tlps_AstBuilder *builder,
                                 Tlps_TextView source);
void tlps_ast_mark_error(Tlps_AstBuilder *builder);
void tlps_ast_note(Tlps_AstBuilder *builder,
                   Tlps_DiagnosticCode code,
                   Tlps_DiagnosticPhase phase,
                   Tlps_SourceSpan span,
                   Tlps_TextView message,
                   Tlps_TextView path,
                   Tlps_TextView origin);
void tlps_ast_note_node(Tlps_AstBuilder *builder,
                        const Tlps_CstNode *node);
Tlps_Bool tlps_ast_enter_value(Tlps_AstBuilder *builder,
                               const Tlps_CstNode *node);
void tlps_ast_leave_value(Tlps_AstBuilder *builder);
Tlps_Bool tlps_ast_enter_type(Tlps_AstBuilder *builder,
                              const Tlps_CstNode *node);
void tlps_ast_leave_type(Tlps_AstBuilder *builder);
Tlps_Bool tlps_ast_walk_enter(Tlps_AstBuilder *builder);
void tlps_ast_walk_leave(Tlps_AstBuilder *builder);

Tlps_AstDeclaration *tlps_ast_build_declaration(Tlps_AstBuilder *builder,
                                                const Tlps_CstNode *node);
Tlps_AstTypeExpr *tlps_ast_build_type(Tlps_AstBuilder *builder,
                                      const Tlps_CstNode *node);
Tlps_AstValue *tlps_ast_build_value(Tlps_AstBuilder *builder,
                                    const Tlps_CstNode *node);

size_t tlps_ast_origin_count(const Tlps_AstDocument *document,
                             const Tlps_Limits *limits);

#endif
