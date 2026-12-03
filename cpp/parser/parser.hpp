#ifndef TLPS_CPP_PARSER_PARSER_HPP
#define TLPS_CPP_PARSER_PARSER_HPP

#include "lexer/lexer.hpp"
#include "parser/cst.hpp"
#include "parser/recovery.hpp"

namespace tlps::detail::parser
{

class Parser
{
public:
    Parser(const lexer::Source& source, const std::vector<lexer::Token>& tokens, CheckedBudget& budget);
    CstParseResult Parse();

private:
    CstNode ParseDeclaration();
    CstNode ParseConstantDeclaration();
    CstNode ParseStructDeclaration();
    CstNode ParseTypeDeclaration();
    CstNode ParseEnumDeclaration();
    CstNode ParseDefaultDeclaration();
    CstNode ParseTypeExpression(std::size_t depth);
    CstNode ParseTypePrimary(std::size_t depth);
    CstNode ParseValue(std::size_t depth);
    CstNode ParseArrayValue(std::size_t depth);
    CstNode ParseObjectValue(std::size_t depth, bool structValue, std::size_t nameToken);
    CstNode ParseStructField();
    CstNode ParseEnumMember();
    CstNode ParseEntry(std::size_t depth, bool structValue);

    std::size_t CurrentIndex() const;
    const lexer::Token& Current() const;
    std::string_view CurrentText() const;
    bool AtEnd() const;
    bool AtText(std::string_view text) const;
    bool AtKind(lexer::TokenKind kind) const;
    bool AtDeclarationStart() const;
    void TakeTrivia(CstNode& parent);
    bool TakeToken(CstNode& parent);
    bool TakeIfText(CstNode& parent, std::string_view text);
    bool TakeIfKind(CstNode& parent, lexer::TokenKind kind);
    void ExpectText(CstNode& parent, std::string text);
    void ExpectKind(CstNode& parent, lexer::TokenKind kind, std::string expected);
    void AddMissing(CstNode& parent, std::string expected);
    void AddError(CstNode& parent, std::string message, SourceSpan span, ErrorCode code = ErrorCode::Syntax);
    void
    Recover(CstNode& parent, RecoveryPoint point, std::string message, char delimiter = 0, bool requireProgress = true);
    void Finish(CstNode& node, std::size_t fallbackOffset);
    SourceSpan CurrentSpan() const;
    std::string TokenName(const lexer::Token& token) const;
    bool IsValueStart() const;
    bool IsTypeStart() const;
    bool IsEntryKey() const;

    const lexer::Source& m_source;
    const std::vector<lexer::Token>& m_tokens;
    CheckedBudget& m_budget;
    std::size_t m_cursor = 0;
    CstParseResult m_result;
};

} // namespace tlps::detail::parser

#endif
