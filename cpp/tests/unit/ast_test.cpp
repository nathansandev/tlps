#include "internal/syntax.hpp"

#include <cassert>
#include <string>
#include <string_view>

int main()
{
    constexpr std::string_view source = "const forward = missingLater;\n"
                                        "const typed: MissingType = MissingStruct!{field = missingField,};\n"
                                        "const text = \"line\\n\\u0041\";\n"
                                        "default absent;\n";
    const auto syntax = tlps::detail::BuildSyntaxPipeline(source, 128);
    assert(!syntax.error);
    assert(syntax.diagnostics.empty());
    assert(syntax.ast.size() == 4);

    const auto& forward = syntax.ast[0];
    assert(forward.kind == tlps::detail::UnresolvedDeclarationKind::Constant);
    assert(forward.name == "forward");
    assert(forward.values.size() == 1);
    assert(forward.values.front().kind == tlps::detail::UnresolvedValueKind::Reference);
    assert(forward.values.front().name == "missingLater");
    assert(forward.values.front().references.size() == 1);
    assert(forward.values.front().references.front() == "missingLater");
    assert(forward.errors.empty());

    const auto& typed = syntax.ast[1];
    assert(typed.type.has_value());
    assert(typed.type->kind == tlps::detail::ast::TypeExprKind::Named);
    assert(typed.type->name == "MissingType");
    assert(typed.values.size() == 1);
    const auto& instance = typed.values.front();
    assert(instance.kind == tlps::detail::UnresolvedValueKind::StructInstantiation);
    assert(instance.name == "MissingStruct");
    assert(instance.forced);
    assert(instance.entries.size() == 1);
    assert(instance.entries.front().key == "field");
    assert(instance.children.size() == 1);
    assert(instance.children.front().kind == tlps::detail::UnresolvedValueKind::Reference);
    assert(instance.children.front().name == "missingField");
    assert(typed.errors.empty());

    const auto& text = syntax.ast[2].values.front();
    assert(text.kind == tlps::detail::UnresolvedValueKind::String);
    assert(text.hasCookedString);
    assert(text.cookedString == "line\nA");
    assert(text.rawLexeme == "\"line\\n\\u0041\"");

    const auto& defaultSelector = syntax.ast[3];
    assert(defaultSelector.kind == tlps::detail::UnresolvedDeclarationKind::Default);
    assert(defaultSelector.name == "absent");
    assert(defaultSelector.errors.empty());

    const auto identifierLimited = tlps::detail::BuildSyntaxPipeline("const x = {long: 1};", 128, 10000, 128, 3);
    assert(identifierLimited.error && identifierLimited.error->code == tlps::ErrorCode::InputLimit);
    const auto identifierAtLimit = tlps::detail::BuildSyntaxPipeline("const x = {long: 1};", 128, 10000, 128, 4);
    assert(!identifierAtLimit.error);

    const auto declarationLimited = tlps::detail::BuildSyntaxPipeline("const one = 1; const two = 2;", 32, 1);
    assert(declarationLimited.error && declarationLimited.error->code == tlps::ErrorCode::InputLimit);

    std::string invalidString = "const invalid = \"";
    invalidString.push_back(static_cast<char>(0xff));
    invalidString += "\";";
    const auto invalidAst = tlps::detail::BuildSyntaxPipeline(invalidString, 16);
    assert(invalidAst.ast.size() == 1);
    assert(invalidAst.ast.front().values.front().kind == tlps::detail::UnresolvedValueKind::String);
    assert(!invalidAst.ast.front().values.front().hasCookedString);
    assert(!invalidAst.ast.front().values.front().errors.empty());
    return 0;
}
