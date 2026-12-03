#include "parser/recovery.hpp"

namespace tlps::detail::parser
{
namespace
{

std::size_t NextSignificant(const std::vector<lexer::Token>& tokens, std::size_t index)
{
    while (index < tokens.size() && lexer::IsTrivia(tokens[index].kind))
        ++index;
    return index;
}

bool IsDeclarationToken(const lexer::Token& token)
{
    return lexer::IsDeclarationKeyword(token.kind);
}

bool IsBoundary(
    const lexer::Source& source, const std::vector<lexer::Token>& tokens, std::size_t index, RecoveryPoint point,
    char delimiter
)
{
    if (index >= tokens.size())
        return true;
    const auto& token = tokens[index];
    if (token.kind == lexer::TokenKind::End || IsDeclarationToken(token))
        return true;
    const std::string_view text = lexer::RawText(token, source);
    switch (point)
    {
    case RecoveryPoint::Declaration:
        return false;
    case RecoveryPoint::ValueBoundary:
        return text == "," || text == "]" || text == "}";
    case RecoveryPoint::ObjectEntryBoundary:
        return text == "," || text == "}";
    case RecoveryPoint::StructFieldBoundary:
    case RecoveryPoint::EnumMemberBoundary:
        return text == ";" || text == "}" || lexer::IsIdentifierName(token.kind);
    case RecoveryPoint::Delimiter:
        return text == ";" || (delimiter != 0 && text.size() == 1 && text.front() == delimiter);
    }
    return false;
}

} // namespace

RecoveryResult Recovery::SkipUntil(
    const lexer::Source& source, const std::vector<lexer::Token>& tokens, std::size_t firstToken, RecoveryPoint point,
    char delimiter, bool requireProgress
)
{
    std::size_t cursor = firstToken;
    std::size_t consumed = 0;
    while (cursor < tokens.size())
    {
        const std::size_t significant = NextSignificant(tokens, cursor);
        if (significant >= tokens.size())
            return RecoveryResult{cursor, consumed, false};
        if (IsBoundary(source, tokens, significant, point, delimiter))
        {
            if (consumed != 0 || !requireProgress)
            {
                return RecoveryResult{cursor, consumed, true};
            }
            if (tokens[significant].kind == lexer::TokenKind::End)
            {
                return RecoveryResult{cursor, consumed, false};
            }
            cursor = significant + 1;
            consumed = cursor - firstToken;
            continue;
        }
        if (tokens[significant].kind == lexer::TokenKind::End)
        {
            return RecoveryResult{cursor, consumed, false};
        }
        cursor = significant + 1;
        consumed = cursor - firstToken;
    }
    return RecoveryResult{cursor, consumed, false};
}

} // namespace tlps::detail::parser
