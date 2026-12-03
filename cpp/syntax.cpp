#include "internal/syntax.hpp"

#include "ast/ast_builder.hpp"
#include "parser/parser.hpp"

#include <memory>
#include <string>
#include <utility>

namespace tlps::detail
{

SyntaxPipeline BuildSyntaxPipeline(std::string_view sourceText, CheckedBudget& budget)
{
    SyntaxPipeline pipeline;
    if (const auto inputLimit = budget.Charge(
            BudgetResource::InputBytes, sourceText.size(), "maximum input size exceeded", SourceSpan{0, 0, 1, 1}
        ))
    {
        pipeline.error = *inputLimit;
        return pipeline;
    }
    auto source = std::make_shared<lexer::Source>(std::string(sourceText));
    pipeline.source = source;

    lexer::LexResult lexed = lexer::Lexer::Scan(*source, budget);
    pipeline.tokens = std::move(lexed.tokens);
    pipeline.diagnostics = std::move(lexed.diagnostics);
    if (lexed.limitError)
    {
        pipeline.error = std::move(lexed.limitError);
        return pipeline;
    }

    parser::CstParseResult parsed = parser::Parser(*source, pipeline.tokens, budget).Parse();
    pipeline.cst = std::move(parsed.root);
    pipeline.recovery = parsed.recovery;
    pipeline.diagnostics.insert(pipeline.diagnostics.end(), parsed.diagnostics.begin(), parsed.diagnostics.end());

    ast::BuildResult built
        = ast::AstBuilder::Build(pipeline.cst, *source, pipeline.tokens, pipeline.diagnostics, budget);
    pipeline.ast = std::move(built.ast.declarations);
    pipeline.error = std::move(built.limitError);
    return pipeline;
}

SyntaxPipeline BuildSyntaxPipeline(
    std::string_view sourceText, std::size_t maxTokens, std::size_t maxDeclarations, std::size_t maxValueDepth,
    std::size_t maxIdentifierBytes, std::size_t maxTypeDepth
)
{
    Limits limits;
    limits.maxTokens = maxTokens;
    limits.maxDeclarations = maxDeclarations;
    limits.maxDepth = maxValueDepth;
    limits.maxIdentifierBytes = maxIdentifierBytes;
    limits.maxTypeDepth = maxTypeDepth;
    CheckedBudget budget(limits);
    return BuildSyntaxPipeline(sourceText, budget);
}

} // namespace tlps::detail
