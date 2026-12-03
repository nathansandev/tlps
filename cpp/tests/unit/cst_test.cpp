#include "internal/syntax.hpp"

#include <cassert>
#include <cstddef>
#include <string>
#include <vector>

namespace
{

void CollectLeaves(const tlps::detail::CstNode& node, std::vector<std::size_t>& tokenIndices, std::size_t& missing)
{
    if (node.kind == tlps::detail::CstKind::Token)
    {
        tokenIndices.push_back(node.tokenIndex);
        return;
    }
    if (node.kind == tlps::detail::CstKind::Missing)
    {
        assert(node.span.length == 0);
        ++missing;
    }
    for (const auto& child : node.children)
        CollectLeaves(child, tokenIndices, missing);
}

void AssertByteReconstruction(const tlps::detail::SyntaxPipeline& syntax)
{
    std::vector<std::size_t> tokenIndices;
    std::size_t missing = 0;
    CollectLeaves(syntax.cst, tokenIndices, missing);
    assert(tokenIndices.size() == syntax.tokens.size());
    std::size_t offset = 0;
    std::string reconstructed;
    for (std::size_t index = 0; index < tokenIndices.size(); ++index)
    {
        assert(tokenIndices[index] == index);
        const auto& token = syntax.tokens[index];
        assert(token.span.offset == offset);
        reconstructed.append(syntax.source->Slice(token.span));
        offset += token.span.length;
    }
    assert(offset == syntax.source->Text().size());
    assert(reconstructed == syntax.source->Text());
}

} // namespace

int main()
{
    const std::string source = "? const broken = [1, 2; const later = unknown";
    const auto syntax = tlps::detail::BuildSyntaxPipeline(source, 128);
    assert(!syntax.error);
    assert(!syntax.diagnostics.empty());
    assert(syntax.recovery.calls > 0);
    assert(syntax.recovery.tokensConsumed > 0);
    assert(syntax.recovery.synchronizedWithoutConsumption == 0);
    assert(syntax.recovery.endOfInputTerminations == 0);
    AssertByteReconstruction(syntax);

    std::size_t missingTokens = 0;
    std::vector<std::size_t> tokenIndices;
    CollectLeaves(syntax.cst, tokenIndices, missingTokens);
    assert(missingTokens > 0);

    const std::string valid = "/* before */\r\nconst value = {key: [1, 2,],};\n";
    const auto complete = tlps::detail::BuildSyntaxPipeline(valid, 128);
    assert(!complete.error);
    AssertByteReconstruction(complete);

    const auto reservedObjectKey = tlps::detail::BuildSyntaxPipeline("const value = { default: 1 };", 128);
    assert(reservedObjectKey.diagnostics.size() == 1);
    assert(reservedObjectKey.diagnostics.front().code == tlps::ErrorCode::Syntax);
    assert(reservedObjectKey.diagnostics.front().message == "expected map key, got default");
    assert(reservedObjectKey.diagnostics.front().span.offset == 16);

    const auto defaultSelector = tlps::detail::BuildSyntaxPipeline("const value = 1; default value;", 128);
    assert(!defaultSelector.error);
    assert(defaultSelector.diagnostics.empty());

    const auto unknownConstructor = tlps::detail::BuildSyntaxPipeline("const x: Array<string> = [];", 128);
    assert(!unknownConstructor.error);
    assert(unknownConstructor.diagnostics.empty());
    assert(unknownConstructor.ast.size() == 1);
    assert(unknownConstructor.ast.front().type.has_value());
    assert(unknownConstructor.ast.front().type->kind == tlps::detail::ast::TypeExprKind::Named);
    assert(unknownConstructor.ast.front().type->name == "Array");
    assert(unknownConstructor.ast.front().type->arguments.size() == 1);

    std::string invalidUtf8 = "const value = \"";
    invalidUtf8.push_back(static_cast<char>(0xff));
    invalidUtf8 += "\";";
    const auto invalid = tlps::detail::BuildSyntaxPipeline(invalidUtf8, 128);
    assert(!invalid.diagnostics.empty());
    AssertByteReconstruction(invalid);

    const std::string bom("\xef\xbb\xbf", 3);
    const auto bomSyntax = tlps::detail::BuildSyntaxPipeline(bom, 8);
    assert(!bomSyntax.diagnostics.empty());
    AssertByteReconstruction(bomSyntax);

    std::string nul(1, '\0');
    const auto nulSyntax = tlps::detail::BuildSyntaxPipeline(nul, 8);
    assert(!nulSyntax.diagnostics.empty());
    AssertByteReconstruction(nulSyntax);

    const std::string plusSign = "const x = +1;";
    const auto invalidNumber = tlps::detail::BuildSyntaxPipeline(plusSign, 16);
    assert(invalidNumber.diagnostics.size() == 1);
    assert(invalidNumber.diagnostics.front().code == tlps::ErrorCode::InvalidNumber);
    assert(invalidNumber.diagnostics.front().span.offset == 10);
    assert(invalidNumber.diagnostics.front().span.line == 1);
    assert(invalidNumber.diagnostics.front().span.column == 11);
    AssertByteReconstruction(invalidNumber);
    return 0;
}
