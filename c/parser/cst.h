#ifndef TLPS_PARSER_CST_H
#define TLPS_PARSER_CST_H

#include "lexer/token.h"

struct Tlps_Arena;
typedef struct Tlps_Arena Tlps_Arena;

typedef enum Tlps_CstNodeKind
{
    TLPS_CST_ERROR = 0,
    TLPS_CST_MISSING,
    TLPS_CST_TOKEN,
    TLPS_CST_TRIVIA,
    TLPS_CST_EOF,
    TLPS_CST_DOCUMENT,
    TLPS_CST_CONST_DECL,
    TLPS_CST_STRUCT_DECL,
    TLPS_CST_TYPE_DECL,
    TLPS_CST_ENUM_DECL,
    TLPS_CST_DEFAULT_DECL,
    TLPS_CST_STRUCT_FIELD,
    TLPS_CST_ENUM_MEMBER,
    TLPS_CST_OBJECT_ENTRY,
    TLPS_CST_STRUCT_ENTRY,
    TLPS_CST_TYPE_EXPR,
    TLPS_CST_TYPE_PRIMARY,
    TLPS_CST_TYPE_NAME,
    TLPS_CST_TYPE_CONSTRUCTOR,
    TLPS_CST_VALUE_NULL,
    TLPS_CST_VALUE_BOOL,
    TLPS_CST_VALUE_STRING,
    TLPS_CST_VALUE_NUMBER,
    TLPS_CST_VALUE_REF,
    TLPS_CST_VALUE_ARRAY,
    TLPS_CST_VALUE_OBJECT,
    TLPS_CST_VALUE_STRUCT
} Tlps_CstNodeKind;

typedef struct Tlps_CstNode Tlps_CstNode;

struct Tlps_CstNode
{
    Tlps_CstNodeKind kind;
    Tlps_SourceSpan span;
    Tlps_CstNode **children;
    size_t child_count;
    size_t child_capacity;
    Tlps_Token token;
    size_t token_index;
    Tlps_Bool synthetic;
    Tlps_TokenKind expected;
    Tlps_TextView error;
};

typedef struct Tlps_CstDiagnostic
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
} Tlps_CstDiagnostic;

typedef struct Tlps_CstTree
{
    Tlps_CstNode *root;
    Tlps_ByteView source;
    const Tlps_TokenStream *tokens;
    Tlps_CstDiagnostic *diagnostics;
    size_t diagnostic_count;
    size_t diagnostic_capacity;
    Tlps_Bool diagnostics_truncated;
    size_t missing_token_count;
    size_t error_node_count;
    size_t recovery_steps;
} Tlps_CstTree;

const char *tlps_cst_node_kind_name(Tlps_CstNodeKind kind);
Tlps_Bool tlps_cst_node_is_error(const Tlps_CstNode *node);
Tlps_Bool tlps_cst_node_is_missing(const Tlps_CstNode *node);

Tlps_Status tlps_cst_parse(Tlps_Arena *arena,
                           Tlps_ByteView source,
                           const Tlps_TokenStream *tokens,
                           const Tlps_Limits *limits,
                           Tlps_CstTree *out_tree);

Tlps_Status tlps_cst_reconstruct(const Tlps_CstTree *tree,
                                 Tlps_ByteView *out_source);
Tlps_Bool tlps_cst_has_errors(const Tlps_CstTree *tree);

#endif
