#ifndef TLPS_CPP_LEXER_TOKEN_HPP
#define TLPS_CPP_LEXER_TOKEN_HPP

#include "lexer/source.hpp"

#include <string_view>

namespace tlps::detail::lexer
{

enum class TokenKind
{
    Whitespace,
    LineComment,
    BlockComment,
    Identifier,
    ConstKeyword,
    StructKeyword,
    TypeKeyword,
    EnumKeyword,
    DefaultKeyword,
    TrueKeyword,
    FalseKeyword,
    NullKeyword,
    Number,
    String,
    Punctuation,
    InvalidUtf8,
    Illegal,
    End
};

struct Token
{
    TokenKind kind = TokenKind::Illegal;
    SourceSpan span;
    bool malformed = false;
};

bool IsTrivia(TokenKind kind) noexcept;
std::string_view RawText(const Token& token, const Source& source) noexcept;
bool IsDeclarationKeyword(TokenKind kind) noexcept;
bool IsIdentifierName(TokenKind kind) noexcept;

} // namespace tlps::detail::lexer

#endif
