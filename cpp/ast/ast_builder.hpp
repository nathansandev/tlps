#ifndef TLPS_CPP_AST_AST_BUILDER_HPP
#define TLPS_CPP_AST_AST_BUILDER_HPP

#include "ast/ast.hpp"
#include "lexer/source.hpp"
#include "lexer/token.hpp"
#include "tlps/detail/budget.hpp"

#include <optional>

namespace tlps::detail::ast
{

struct BuildResult
{
    Ast ast;
    std::optional<Diagnostic> limitError;
};

class AstBuilder
{
public:
    static BuildResult Build(
        const parser::CstNode& root, const lexer::Source& source, const std::vector<lexer::Token>& tokens,
        const std::vector<Diagnostic>& diagnostics, CheckedBudget& budget
    );
};

} // namespace tlps::detail::ast

#endif
