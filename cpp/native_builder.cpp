#include "tlps/detail/native_builder.hpp"

#include "ast/ast.hpp"
#include "internal/native_document_factory.hpp"
#include "resolver/resolver.hpp"

#include <utility>

namespace tlps::detail
{
namespace
{

using ast::Declaration;
using ast::DeclarationKind;
using ast::Entry;
using ast::EnumMember;
using ast::Field;
using ast::TypeExpr;
using ast::TypeExprKind;
using ast::Value;
using ast::ValueKind;

TypeExpr MakeType(const NativeType& type)
{
    TypeExpr result;
    result.name = type.name;
    if (type.name == "array")
        result.kind = TypeExprKind::Array;
    else if (type.name == "map")
        result.kind = TypeExprKind::Map;
    else if (type.name == "tuple")
        result.kind = TypeExprKind::Tuple;
    else if (type.name == "optional")
        result.kind = TypeExprKind::Optional;
    else if (type.name == "union")
        result.kind = TypeExprKind::Union;
    else
        result.kind = TypeExprKind::Named;
    result.arguments.reserve(type.arguments.size());
    for (const auto& argument : type.arguments)
        result.arguments.push_back(MakeType(argument));
    return result;
}

Value MakeValue(const NativeValue& native)
{
    Value result;
    switch (native.kind)
    {
    case tlps::ValueKind::Null:
        result.kind = ValueKind::Null;
        break;
    case tlps::ValueKind::Boolean:
        result.kind = ValueKind::Boolean;
        result.boolean = native.boolean;
        break;
    case tlps::ValueKind::String:
        result.kind = ValueKind::String;
        result.cookedString = native.text;
        result.hasCookedString = true;
        break;
    case tlps::ValueKind::Number:
        result.kind = ValueKind::Number;
        result.rawLexeme = native.text;
        break;
    case tlps::ValueKind::Array:
        result.kind = ValueKind::Array;
        result.children.reserve(native.children.size());
        for (const auto& child : native.children)
            result.children.push_back(MakeValue(child));
        break;
    case tlps::ValueKind::Object:
        result.kind = native.structName.empty() ? ValueKind::Object : ValueKind::StructInstantiation;
        result.name = native.structName;
        result.entries.reserve(native.entries.size() + (native.unionDiscriminator.empty() ? 0U : 1U));
        if (!native.unionDiscriminator.empty())
        {
            const std::size_t valueIndex = result.children.size();
            result.children.push_back(Value{});
            result.children.back().kind = ValueKind::String;
            result.children.back().cookedString = native.unionDiscriminator;
            result.children.back().hasCookedString = true;
            result.entries.push_back(Entry{"$type", {}, {}, true, false, valueIndex});
        }
        for (const auto& [key, child] : native.entries)
        {
            const std::size_t valueIndex = result.children.size();
            result.children.push_back(MakeValue(child));
            result.entries.push_back(Entry{key, {}, {}, native.structName.empty(), false, valueIndex});
        }
        break;
    }
    return result;
}

Declaration MakeSchema(const NativeSchema& schema)
{
    Declaration result;
    result.name = schema.name;
    switch (schema.kind)
    {
    case NativeSchemaKind::Alias:
        result.kind = DeclarationKind::Type;
        result.type = MakeType(schema.type);
        break;
    case NativeSchemaKind::Struct:
        result.kind = DeclarationKind::Struct;
        result.fields.reserve(schema.fields.size());
        for (const auto& nativeField : schema.fields)
        {
            Field field;
            field.name = nativeField.name;
            field.type = MakeType(nativeField.type);
            if (nativeField.defaultValue)
                field.defaultValue = MakeValue(*nativeField.defaultValue);
            result.fields.push_back(std::move(field));
        }
        break;
    case NativeSchemaKind::Enum:
        result.kind = DeclarationKind::Enum;
        result.underlyingType = schema.enumUnderlying;
        result.enumMembers.reserve(schema.enumMembers.size());
        for (const auto& nativeMember : schema.enumMembers)
        {
            EnumMember member;
            member.name = nativeMember.name;
            member.value = MakeValue(nativeMember.value);
            result.enumMembers.push_back(std::move(member));
        }
        break;
    }
    return result;
}

} // namespace

Result<ValueView, Diagnostic> BuildNativeValue(NativeDocument native)
{
    std::vector<Declaration> declarations;
    declarations.reserve(native.schemas.size() + 1);
    for (const auto& schema : native.schemas)
        declarations.push_back(MakeSchema(schema));

    Declaration constant;
    constant.kind = DeclarationKind::Constant;
    constant.name = std::move(native.valueName);
    constant.type = MakeType(native.valueType);
    constant.values.push_back(MakeValue(native.value));
    declarations.push_back(std::move(constant));

    CheckedBudget budget(native.limits);
    auto resolved = resolver::Resolve(declarations, {}, budget);
    if (!resolved.diagnostics.empty())
        return Result<ValueView, Diagnostic>::Failure(std::move(resolved.diagnostics.front()));

    Document document = NativeDocumentFactory::MakeDocument(std::move(resolved.storage));
    const auto canonical = document.Canonical();
    if (!canonical)
        return Result<ValueView, Diagnostic>::Failure(canonical.Error());
    if (canonical.Value().size() > native.limits.maxInputBytes)
        return Result<ValueView, Diagnostic>::Failure(Diagnostic{
            ErrorCode::InputLimit, {}, "maximum conversion input size exceeded", {}, DiagnosticSeverity::Error, "$"
        });
    const auto value = document.FindValue(declarations.back().name);
    if (!value)
        return Result<ValueView, Diagnostic>::Failure(Diagnostic{
            ErrorCode::InvalidAccess, {}, "native value was not retained", {}, DiagnosticSeverity::Error, "$"
        });
    return Result<ValueView, Diagnostic>::Success(*value);
}

} // namespace tlps::detail
