#ifndef TLPS_LEXER_LEXER_H
#define TLPS_LEXER_LEXER_H

#include "lexer/source.h"
#include "lexer/token.h"

typedef struct Tlps_Lexer
{
    Tlps_Source source;
    Tlps_TokenStream stream;
    size_t offset;
    Tlps_SourcePosition position;
    Tlps_Bool initialized;
    Tlps_Bool complete;
} Tlps_Lexer;

Tlps_Status Tlps_Lexer_Init(Tlps_Lexer *lexer,
                            const Tlps_Allocator *allocator,
                            const Tlps_Limits *limits,
                            Tlps_ByteView input);
Tlps_Status Tlps_Lexer_Scan(Tlps_Lexer *lexer);
void Tlps_Lexer_Destroy(Tlps_Lexer *lexer);
const Tlps_Source *Tlps_Lexer_Source(const Tlps_Lexer *lexer);
const Tlps_TokenStream *Tlps_Lexer_Tokens(const Tlps_Lexer *lexer);
Tlps_Status Tlps_Lexer_Diagnostics(const Tlps_Lexer *lexer,
                                   Tlps_DiagnosticList **out_diagnostics);
Tlps_SourcePosition Tlps_Lexer_Position(const Tlps_Lexer *lexer);

#endif
