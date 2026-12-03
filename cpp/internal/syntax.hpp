#ifndef TLPS_CPP_INTERNAL_SYNTAX_HPP
#define TLPS_CPP_INTERNAL_SYNTAX_HPP

#include "ast/ast.hpp"
#include "lexer/lexer.hpp"
#include "parser/cst.hpp"
#include "tlps/detail/budget.hpp"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace tlps::detail
{

using SyntaxTokenKind = lexer::TokenKind;
using SyntaxToken = lexer::Token;
using CstKind = parser::CstKind;
using CstNode = parser::CstNode;
using UnresolvedDeclarationKind = ast::DeclarationKind;
using UnresolvedDeclaration = ast::Declaration;
using UnresolvedValueKind = ast::ValueKind;
using UnresolvedValue = ast::Value;

struct SyntaxPipeline
{
    std::shared_ptr<const lexer::Source> source;
    std::vector<SyntaxToken> tokens;
    CstNode cst;
    std::vector<UnresolvedDeclaration> ast;
    std::vector<Diagnostic> diagnostics;
    parser::RecoveryStats recovery;
    std::optional<Diagnostic> error;
};

SyntaxPipeline BuildSyntaxPipeline(std::string_view source, CheckedBudget& budget);
SyntaxPipeline BuildSyntaxPipeline(
    std::string_view source, std::size_t maxTokens, std::size_t maxDeclarations = 10000,
    std::size_t maxValueDepth = 128, std::size_t maxIdentifierBytes = 1024U * 1024U, std::size_t maxTypeDepth = 128
);

} // namespace tlps::detail

#endif
