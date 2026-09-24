#ifndef TLPS_LEXER_TOKEN_H
#define TLPS_LEXER_TOKEN_H

#include "tlps/diagnostic.h"
#include "tlps/document.h"

typedef int32_t Tlps_TokenKind;

#define TLPS_TOKEN_EOF ((Tlps_TokenKind)0)
#define TLPS_TOKEN_ERROR ((Tlps_TokenKind)1)
#define TLPS_TOKEN_WHITESPACE ((Tlps_TokenKind)2)
#define TLPS_TOKEN_LINE_COMMENT ((Tlps_TokenKind)3)
#define TLPS_TOKEN_BLOCK_COMMENT ((Tlps_TokenKind)4)
#define TLPS_TOKEN_IDENTIFIER ((Tlps_TokenKind)5)
#define TLPS_TOKEN_STRING ((Tlps_TokenKind)6)
#define TLPS_TOKEN_NUMBER ((Tlps_TokenKind)7)
#define TLPS_TOKEN_BOOLEAN ((Tlps_TokenKind)8)
#define TLPS_TOKEN_NULL ((Tlps_TokenKind)9)
#define TLPS_TOKEN_CONST ((Tlps_TokenKind)10)
#define TLPS_TOKEN_STRUCT ((Tlps_TokenKind)11)
#define TLPS_TOKEN_TYPE ((Tlps_TokenKind)12)
#define TLPS_TOKEN_ENUM ((Tlps_TokenKind)13)
#define TLPS_TOKEN_DEFAULT ((Tlps_TokenKind)14)
#define TLPS_TOKEN_ASSIGN ((Tlps_TokenKind)15)
#define TLPS_TOKEN_COLON ((Tlps_TokenKind)16)
#define TLPS_TOKEN_BANG ((Tlps_TokenKind)17)
#define TLPS_TOKEN_PIPE ((Tlps_TokenKind)18)
#define TLPS_TOKEN_LT ((Tlps_TokenKind)19)
#define TLPS_TOKEN_GT ((Tlps_TokenKind)20)
#define TLPS_TOKEN_COMMA ((Tlps_TokenKind)21)
#define TLPS_TOKEN_SEMICOLON ((Tlps_TokenKind)22)
#define TLPS_TOKEN_LBRACE ((Tlps_TokenKind)23)
#define TLPS_TOKEN_RBRACE ((Tlps_TokenKind)24)
#define TLPS_TOKEN_LBRACK ((Tlps_TokenKind)25)
#define TLPS_TOKEN_RBRACK ((Tlps_TokenKind)26)

typedef struct Tlps_Token
{
    Tlps_TokenKind kind;
    Tlps_SourceSpan span;
    Tlps_SourceSpan diagnostic_span;
    Tlps_TextView lexeme;
    Tlps_TextView text;
    Tlps_DiagnosticCode diagnostic_code;
    Tlps_DiagnosticPhase diagnostic_phase;
    Tlps_TextView diagnostic_message;
} Tlps_Token;

typedef struct Tlps_TokenStream
{
    Tlps_Allocator allocator;
    Tlps_Limits limits;
    Tlps_ByteView source;
    Tlps_Token *items;
    size_t count;
    size_t capacity;
    Tlps_DiagnosticList *diagnostics;
} Tlps_TokenStream;

const char *Tlps_TokenKind_Name(Tlps_TokenKind kind);
Tlps_Bool Tlps_TokenKind_IsTrivia(Tlps_TokenKind kind);
Tlps_Bool Tlps_Token_HasDiagnostic(const Tlps_Token *token);

Tlps_Status Tlps_TokenStream_Init(Tlps_TokenStream *stream,
                                  const Tlps_Allocator *allocator,
                                  const Tlps_Limits *limits,
                                  Tlps_ByteView source);
void Tlps_TokenStream_Destroy(Tlps_TokenStream *stream);
Tlps_Status Tlps_TokenStream_Append(Tlps_TokenStream *stream,
                                    Tlps_Token token);
Tlps_Status Tlps_TokenStream_Record(Tlps_TokenStream *stream,
                                     Tlps_Token token);
Tlps_Status Tlps_TokenStream_Count(const Tlps_TokenStream *stream,
                                   size_t *out_count);
Tlps_Status Tlps_TokenStream_At(const Tlps_TokenStream *stream,
                                size_t index,
                                const Tlps_Token **out_token);
Tlps_Status Tlps_TokenStream_Reconstruct(const Tlps_TokenStream *stream,
                                         Tlps_ByteView *out_source);
Tlps_Status Tlps_TokenStream_Diagnostics(
    const Tlps_TokenStream *stream,
    Tlps_DiagnosticList **out_diagnostics);

#endif
