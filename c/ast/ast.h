#ifndef TLPS_AST_AST_H
#define TLPS_AST_AST_H

#include "parser/cst.h"

typedef enum Tlps_AstDeclarationKind
{
    TLPS_AST_DECL_CONST = 0,
    TLPS_AST_DECL_STRUCT,
    TLPS_AST_DECL_TYPE,
    TLPS_AST_DECL_ENUM,
    TLPS_AST_DECL_DEFAULT,
    TLPS_AST_DECL_ERROR
} Tlps_AstDeclarationKind;

typedef enum Tlps_AstTypeKind
{
    TLPS_AST_TYPE_NAME = 0,
    TLPS_AST_TYPE_CONSTRUCTOR,
    TLPS_AST_TYPE_UNION,
    TLPS_AST_TYPE_ERROR
} Tlps_AstTypeKind;

typedef enum Tlps_AstValueKind
{
    TLPS_AST_VALUE_NULL = 0,
    TLPS_AST_VALUE_BOOL,
    TLPS_AST_VALUE_STRING,
    TLPS_AST_VALUE_NUMBER,
    TLPS_AST_VALUE_REF,
    TLPS_AST_VALUE_ARRAY,
    TLPS_AST_VALUE_OBJECT,
    TLPS_AST_VALUE_STRUCT,
    TLPS_AST_VALUE_ERROR
} Tlps_AstValueKind;

typedef enum Tlps_AstEntryKind
{
    TLPS_AST_ENTRY_OBJECT = 0,
    TLPS_AST_ENTRY_STRUCT,
    TLPS_AST_ENTRY_ERROR
} Tlps_AstEntryKind;

typedef struct Tlps_AstTypeExpr Tlps_AstTypeExpr;
typedef struct Tlps_AstValue Tlps_AstValue;
typedef struct Tlps_AstEntry Tlps_AstEntry;
typedef struct Tlps_AstStructField Tlps_AstStructField;
typedef struct Tlps_AstEnumMember Tlps_AstEnumMember;
typedef struct Tlps_AstDeclaration Tlps_AstDeclaration;

struct Tlps_AstTypeExpr
{
    Tlps_AstTypeKind kind;
    Tlps_SourceSpan span;
    Tlps_TextView name;
    Tlps_SourceSpan name_span;
    Tlps_AstTypeExpr **args;
    size_t arg_count;
    size_t arg_capacity;
    Tlps_AstTypeExpr **branches;
    size_t branch_count;
    size_t branch_capacity;
    Tlps_TextView error;
};

struct Tlps_AstValue
{
    Tlps_AstValueKind kind;
    Tlps_SourceSpan span;
    Tlps_Bool boolean;
    Tlps_TextView raw;
    Tlps_TextView cooked;
    Tlps_TextView cook_error;
    Tlps_SourceSpan cook_error_span;
    Tlps_TextView name;
    Tlps_SourceSpan name_span;
    Tlps_AstValue **elements;
    size_t element_count;
    size_t element_capacity;
    Tlps_AstEntry **entries;
    size_t entry_count;
    size_t entry_capacity;
    Tlps_TextView struct_name;
    Tlps_SourceSpan struct_name_span;
    Tlps_Bool forced;
    Tlps_TextView error;
};

struct Tlps_AstEntry
{
    Tlps_AstEntryKind kind;
    Tlps_SourceSpan span;
    Tlps_TextView key;
    Tlps_SourceSpan key_span;
    Tlps_Bool key_quoted;
    Tlps_TextView key_raw;
    Tlps_TextView key_cooked;
    Tlps_TextView key_cook_error;
    Tlps_SourceSpan key_cook_error_span;
    Tlps_AstValue *value;
    Tlps_TextView error;
};

struct Tlps_AstStructField
{
    Tlps_SourceSpan span;
    Tlps_TextView name;
    Tlps_SourceSpan name_span;
    Tlps_AstTypeExpr *type;
    Tlps_Bool has_explicit_type;
    Tlps_AstValue *default_value;
    Tlps_TextView error;
};

struct Tlps_AstEnumMember
{
    Tlps_SourceSpan span;
    Tlps_TextView name;
    Tlps_SourceSpan name_span;
    Tlps_AstValue *value;
    Tlps_TextView error;
};

struct Tlps_AstDeclaration
{
    Tlps_AstDeclarationKind kind;
    Tlps_SourceSpan span;
    Tlps_TextView name;
    Tlps_SourceSpan name_span;
    Tlps_AstTypeExpr *type;
    Tlps_Bool has_explicit_type;
    Tlps_AstValue *value;
    Tlps_AstStructField **fields;
    size_t field_count;
    size_t field_capacity;
    Tlps_AstTypeExpr *alias;
    Tlps_AstTypeExpr *enum_base;
    Tlps_AstEnumMember **enum_members;
    size_t enum_member_count;
    size_t enum_member_capacity;
    Tlps_TextView error;
};

typedef struct Tlps_AstDiagnostic
{
    Tlps_DiagnosticCode code;
    Tlps_DiagnosticPhase phase;
    Tlps_SourceSpan span;
    Tlps_TextView message;
    Tlps_TextView path;
    Tlps_TextView origin;
} Tlps_AstDiagnostic;

typedef struct Tlps_AstDocument
{
    Tlps_ByteView source;
    Tlps_AstDeclaration **declarations;
    size_t declaration_count;
    size_t declaration_capacity;
    Tlps_AstDiagnostic *diagnostics;
    size_t diagnostic_count;
    size_t diagnostic_capacity;
    Tlps_Bool diagnostics_truncated;
    Tlps_Bool has_errors;
} Tlps_AstDocument;

Tlps_Status tlps_ast_build(Tlps_Arena *arena,
                           const Tlps_CstTree *tree,
                           const Tlps_Limits *limits,
                           Tlps_AstDocument *out_document);

#endif
