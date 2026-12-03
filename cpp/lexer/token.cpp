#include "lexer/token.hpp"

namespace tlps::detail::lexer
{

bool IsTrivia(TokenKind kind) noexcept
{
    return kind == TokenKind::Whitespace || kind == TokenKind::LineComment || kind == TokenKind::BlockComment;
}

std::string_view RawText(const Token& token, const Source& source) noexcept
{
    return source.Slice(token.span);
}

bool IsDeclarationKeyword(TokenKind kind) noexcept
{
    return kind == TokenKind::ConstKeyword || kind == TokenKind::StructKeyword || kind == TokenKind::TypeKeyword
           || kind == TokenKind::EnumKeyword || kind == TokenKind::DefaultKeyword;
}

bool IsIdentifierName(TokenKind kind) noexcept
{
    return kind == TokenKind::Identifier;
}

} // namespace tlps::detail::lexer
