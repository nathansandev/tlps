#include "resolver/resolver.hpp"

#include "lexer/source.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tlps::detail::resolver
{
namespace
{

using AstDeclaration = ast::Declaration;
using AstDeclarationKind = ast::DeclarationKind;
using AstType = ast::TypeExpr;
using AstTypeKind = ast::TypeExprKind;
using AstValue = ast::Value;
using AstValueKind = ast::ValueKind;
using StorageType = Storage::TypeExpr;
using StorageNode = Storage::Node;
using StorageSchema = Storage::Schema;

Diagnostic MakeDiagnostic(ErrorCode code, std::string message, SourceSpan span, std::vector<SourceSpan> related = {})
{
    return Diagnostic{code, span, std::move(message), std::move(related)};
}

SourceSpan FallbackSpan(SourceSpan span, SourceSpan fallback)
{
    return span.length == 0 ? fallback : span;
}

bool IsReserved(std::string_view name)
{
    static constexpr std::string_view words[] = {"const", "struct", "type", "enum", "default", "true", "false", "null"};
    return std::find(std::begin(words), std::end(words), name) != std::end(words);
}

bool IsBuiltin(std::string_view name)
{
    static constexpr std::string_view names[]
        = {"any",   "null",  "bool",   "string", "number", "int8",    "int16",  "int32",
           "int64", "uint8", "uint16", "uint32", "uint64", "float32", "float64"};
    return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

bool IsConstructor(std::string_view name)
{
    return name == "array" || name == "map" || name == "tuple" || name == "optional";
}

bool IsIntegerType(std::string_view name)
{
    return name == "int8" || name == "int16" || name == "int32" || name == "int64" || name == "uint8"
           || name == "uint16" || name == "uint32" || name == "uint64";
}

std::string CanonicalType(const StorageType& type)
{
    if (type.isUnion)
    {
        std::string result;
        for (std::size_t index = 0; index < type.arguments.size(); ++index)
        {
            if (index != 0)
                result += " | ";
            result += CanonicalType(type.arguments[index]);
        }
        return result;
    }
    if (type.arguments.empty())
        return type.name;
    std::string result = type.name + "<";
    for (std::size_t index = 0; index < type.arguments.size(); ++index)
    {
        if (index != 0)
            result += ", ";
        result += CanonicalType(type.arguments[index]);
    }
    return result + ">";
}

std::string CanonicalString(std::string_view value, bool escapeControlsAsHex = false)
{
    std::string result = "\"";
    for (const char character : value)
    {
        switch (character)
        {
        case '"':
            result += "\\\"";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\r':
            result += "\\r";
            break;
        case '\t':
            result += "\\t";
            break;
        case '\b':
            result += "\\b";
            break;
        case '\f':
            result += "\\f";
            break;
        default:
            if (static_cast<unsigned char>(character) < 0x20U)
            {
                static constexpr char hex[] = "0123456789ABCDEF";
                const auto byte = static_cast<unsigned char>(character);
                if (escapeControlsAsHex)
                {
                    result += "\\x";
                    result.push_back(hex[(byte >> 4U) & 0x0fU]);
                    result.push_back(hex[byte & 0x0fU]);
                }
                else
                {
                    result += "\\u00";
                    result.push_back(hex[(byte >> 4U) & 0x0fU]);
                    result.push_back(hex[byte & 0x0fU]);
                }
            }
            else
                result.push_back(character);
            break;
        }
    }
    result.push_back('"');
    return result;
}

bool IsBareKey(std::string_view key)
{
    if (key.empty())
        return false;
    const auto isStart
        = [](char value) { return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || value == '_'; };
    if (!isStart(key.front()) || IsReserved(key))
        return false;
    return std::all_of(
        key.begin() + 1, key.end(), [&](char value) { return isStart(value) || (value >= '0' && value <= '9'); }
    );
}

std::string CanonicalValue(const std::shared_ptr<Storage>& storage, std::size_t id)
{
    if (!storage || id >= storage->values.size())
        return {};
    const auto& value = storage->values[id];
    switch (value.kind)
    {
    case ValueKind::Null:
        return "null";
    case ValueKind::Boolean:
        return value.boolean ? "true" : "false";
    case ValueKind::String:
        return CanonicalString(value.text);
    case ValueKind::Number:
        return value.canonicalZero ? "0" : value.text;
    case ValueKind::Array:
    {
        std::string result = "[";
        for (std::size_t index = 0; index < value.children.size(); ++index)
        {
            if (index != 0)
                result += ", ";
            result += CanonicalValue(storage, value.children[index]);
        }
        return result + "]";
    }
    case ValueKind::Object:
    {
        std::string result = value.structName.empty() ? "{" : value.structName + (value.forced ? "!{" : "{");
        std::size_t emitted = 0;
        if (value.structName.empty() && !value.unionDiscriminator.empty())
        {
            result += "\"$type\": " + CanonicalString(value.unionDiscriminator);
            emitted = 1;
        }
        for (const auto& entry : value.entries)
        {
            if (emitted != 0)
                result += ", ";
            if (value.structName.empty())
            {
                result += IsBareKey(entry.first) ? entry.first : CanonicalString(entry.first, true);
                result += ": ";
            }
            else
            {
                result += IsBareKey(entry.first) ? entry.first : CanonicalString(entry.first, true);
                result += " = ";
            }
            result += CanonicalValue(storage, entry.second);
            ++emitted;
        }
        return result + "}";
    }
    }
    return {};
}

std::string NormalizedNumber(std::string_view source)
{
    std::string text;
    text.reserve(source.size());
    for (const char value : source)
        if (value != '_')
            text.push_back(value);
    bool negative = false;
    if (!text.empty() && text.front() == '-')
    {
        negative = true;
        text.erase(text.begin());
    }
    const std::size_t exponentPosition = text.find_first_of("eE");
    std::int64_t exponent = 0;
    if (exponentPosition != std::string::npos)
    {
        std::string_view exponentText(text.data() + exponentPosition + 1, text.size() - exponentPosition - 1);
        if (exponentText.starts_with('+'))
            exponentText.remove_prefix(1);
        const auto parsed = std::from_chars(exponentText.data(), exponentText.data() + exponentText.size(), exponent);
        if (parsed.ec != std::errc{} || parsed.ptr != exponentText.data() + exponentText.size())
            return text;
        text.resize(exponentPosition);
    }
    const std::size_t decimalPoint = text.find('.');
    const std::size_t fractionalDigits = decimalPoint == std::string::npos ? 0 : text.size() - decimalPoint - 1;
    if (decimalPoint != std::string::npos)
        text.erase(decimalPoint, 1);
    const auto first = text.find_first_not_of('0');
    if (first == std::string::npos)
        return "0";
    text.erase(0, first);
    while (text.size() > 1 && text.back() == '0')
    {
        text.pop_back();
        ++exponent;
    }
    exponent -= static_cast<std::int64_t>(fractionalDigits);
    return (negative ? "-" : "+") + text + "e" + std::to_string(exponent);
}

template <typename Floating> bool DefinitelyUnderflowsToZero(std::string_view text)
{
    if (text.starts_with('-'))
        text.remove_prefix(1);
    const std::size_t exponentPosition = text.find_first_of("eE");
    const std::size_t coefficientEnd = exponentPosition == std::string_view::npos ? text.size() : exponentPosition;
    std::int64_t exponent = 0;
    if (exponentPosition != std::string_view::npos)
    {
        std::string_view exponentText = text.substr(exponentPosition + 1);
        bool exponentNegative = false;
        if (exponentText.starts_with('+'))
            exponentText.remove_prefix(1);
        else if (exponentText.starts_with('-'))
        {
            exponentNegative = true;
            exponentText.remove_prefix(1);
        }
        const auto parsed = std::from_chars(exponentText.data(), exponentText.data() + exponentText.size(), exponent);
        if (parsed.ec != std::errc{} || parsed.ptr != exponentText.data() + exponentText.size())
            return false;
        if (exponentNegative)
            exponent = -exponent;
    }

    const std::size_t decimalPoint = text.find('.');
    const std::size_t integerDigits
        = decimalPoint == std::string_view::npos || decimalPoint > coefficientEnd ? coefficientEnd : decimalPoint;
    std::size_t digitPosition = 0;
    std::size_t firstNonzero = 0;
    bool hasNonzero = false;
    for (std::size_t index = 0; index < coefficientEnd; ++index)
    {
        if (text[index] == '.')
            continue;
        if (text[index] != '0')
        {
            firstNonzero = digitPosition;
            hasNonzero = true;
            break;
        }
        ++digitPosition;
    }
    if (!hasNonzero)
        return true;

    const std::int64_t decimalOrder
        = exponent + static_cast<std::int64_t>(integerDigits) - static_cast<std::int64_t>(firstNonzero) - 1;
    const std::int64_t zeroRoundingLimit = static_cast<std::int64_t>(std::numeric_limits<Floating>::min_exponent10)
                                           - static_cast<std::int64_t>(std::numeric_limits<Floating>::max_digits10) - 2;
    return decimalOrder <= zeroRoundingLimit;
}

template <typename Floating> std::optional<Floating> ConvertFloating(const Number& number)
{
    std::string text;
    const std::string& lexeme = number.String();
    text.reserve(lexeme.size());
    for (char character : lexeme)
        if (character != '_')
            text.push_back(character);

    Floating value = 0;
    const auto converted = std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::general);
    if (converted.ec == std::errc{} && converted.ptr == text.data() + text.size() && std::isfinite(value))
        return value;
    if (converted.ec != std::errc::result_out_of_range || converted.ptr != text.data() + text.size())
        return std::nullopt;

    long double extended = 0;
    const auto extendedConversion
        = std::from_chars(text.data(), text.data() + text.size(), extended, std::chars_format::general);
    if (extendedConversion.ec == std::errc{} && extendedConversion.ptr == text.data() + text.size()
        && std::isfinite(extended))
    {
        value = static_cast<Floating>(extended);
        if (!std::isfinite(value))
            return std::nullopt;
        return value;
    }
    if (extendedConversion.ec == std::errc::result_out_of_range && extendedConversion.ptr == text.data() + text.size()
        && DefinitelyUnderflowsToZero<Floating>(text))
    {
        const Floating sign = !text.empty() && text.front() == '-' ? Floating{-1} : Floating{1};
        return std::copysign(Floating{0}, sign);
    }
    return std::nullopt;
}

class SemanticResolver
{
public:
    SemanticResolver(std::string_view source, CheckedBudget& budget)
        : m_limits(budget.limits), m_budget(budget), m_storage(std::make_shared<Storage>()),
          m_source(std::string(source))
    {
        if (!source.empty())
            m_storage->source.assign(source.data(), source.size());
        m_storage->limits = m_limits;
    }

    ResolveResult Run(const std::vector<AstDeclaration>& declarations)
    {
        for (std::size_t index = 0; index < declarations.size(); ++index)
        {
            if (m_defaultSeen)
            {
                Fail(ErrorCode::DefaultNotFinal, "default selector must be final", declarations[index].span);
                break;
            }
            const auto& declaration = declarations[index];
            if (!declaration.errors.empty())
            {
                m_errors.insert(m_errors.end(), declaration.errors.begin(), declaration.errors.end());
                break;
            }
            bool success = false;
            switch (declaration.kind)
            {
            case AstDeclarationKind::Constant:
                success = ResolveConstant(declaration);
                break;
            case AstDeclarationKind::Struct:
                success = ResolveStruct(declaration);
                break;
            case AstDeclarationKind::Type:
                success = ResolveTypeDeclaration(declaration);
                break;
            case AstDeclarationKind::Enum:
                success = ResolveEnum(declaration);
                break;
            case AstDeclarationKind::Default:
                success = ResolveDefault(
                    declaration, index, declarations.size(),
                    index + 1 < declarations.size() ? declarations[index + 1].span : declaration.span
                );
                break;
            case AstDeclarationKind::Invalid:
                success = Fail(ErrorCode::Syntax, "invalid declaration", declaration.span);
                break;
            }
            if (!success)
                break;
        }

        ResolveResult result;
        if (m_errors.empty())
            result.storage = std::shared_ptr<const Storage>(std::move(m_storage));
        result.diagnostics = std::move(m_errors);
        return result;
    }

private:
    struct ObjectLeaf
    {
        std::string label;
        std::string identity;
        bool map = false;
        StorageType type;
        std::vector<std::string> path;
    };

    bool Fail(ErrorCode code, std::string message, SourceSpan span, std::vector<SourceSpan> related = {})
    {
        Diagnostic diagnostic = MakeDiagnostic(code, std::move(message), span, std::move(related));
        std::string_view path = m_budget.path;
        if (path == "$")
            path = {};
        else if (path.starts_with("$/"))
            path.remove_prefix(1);
        diagnostic.path = std::string(path);
        m_budget.AddDiagnostic(m_errors, std::move(diagnostic));
        return false;
    }

    bool CheckBudget(BudgetResource resource, std::size_t amount, std::string_view message, SourceSpan span)
    {
        const auto failure = m_budget.Check(resource, amount, message, span);
        return !failure || Fail(failure->code, failure->message, failure->span);
    }

    bool ChargeBudget(BudgetResource resource, std::size_t amount, std::string_view message, SourceSpan span)
    {
        const auto failure = m_budget.Charge(resource, amount, message, span);
        return !failure || Fail(failure->code, failure->message, failure->span);
    }

    bool CheckName(std::string_view name, SourceSpan span)
    {
        if (name.empty() || IsReserved(name))
            return Fail(ErrorCode::Syntax, "invalid declaration name", span);
        if (IsBuiltin(name) || IsConstructor(name))
            return Fail(ErrorCode::UnknownType, "built-in name cannot be declared: " + std::string(name), span);
        const auto found = m_nameSpans.find(std::string(name));
        if (found != m_nameSpans.end())
            return Fail(
                ErrorCode::DuplicateDeclaration, "duplicate declaration: " + std::string(name), span, {found->second}
            );
        m_nameSpans.emplace(std::string(name), span);
        return true;
    }

    bool CheckStructConstConflict(std::string_view name, SourceSpan span, bool resolvingStruct)
    {
        bool conflict = m_constantByName.contains(std::string(name));
        if (!resolvingStruct)
        {
            const auto schema = m_schemaByName.find(std::string(name));
            conflict = schema != m_schemaByName.end() && m_storage->schemas[schema->second].kind == TypeKind::Struct;
        }
        if (!conflict)
            return true;
        const auto previous = m_nameSpans.find(std::string(name));
        return Fail(
            ErrorCode::StructConstConflict, "struct and const names conflict", span,
            previous == m_nameSpans.end() ? std::vector<SourceSpan>{} : std::vector<SourceSpan>{previous->second}
        );
    }

    std::optional<std::size_t> FindSchema(std::string_view name) const
    {
        const auto found = m_schemaByName.find(std::string(name));
        if (found == m_schemaByName.end())
            return std::nullopt;
        return found->second;
    }

    bool AddSchema(const AstDeclaration& declaration, TypeKind kind, std::size_t& index)
    {
        if (kind == TypeKind::Struct && !CheckStructConstConflict(declaration.name, declaration.nameSpan, true))
            return false;
        if (!CheckName(declaration.name, declaration.nameSpan))
            return false;
        StorageSchema schema;
        schema.name = declaration.name;
        schema.kind = kind;
        schema.span = declaration.span;
        index = m_storage->schemas.size();
        m_storage->schemas.push_back(std::move(schema));
        m_schemaByName.emplace(declaration.name, index);
        return true;
    }

    bool ResolveStruct(const AstDeclaration& declaration)
    {
        std::size_t schemaIndex = 0;
        if (!AddSchema(declaration, TypeKind::Struct, schemaIndex))
            return false;
        const PathScope schemaPath(m_budget, declaration.name);
        m_currentStruct = declaration.name;
        m_currentStructSchema = schemaIndex;
        m_currentStructDeclaration = &declaration;
        m_currentFieldDefaultStates.assign(declaration.fields.size(), 0);
        SourceSpan fieldLimitSpan = declaration.nameSpan;
        if (declaration.fields.size() > m_limits.maxStructFields)
        {
            const auto& firstExcessField = declaration.fields[m_limits.maxStructFields];
            fieldLimitSpan = FallbackSpan(
                firstExcessField.nameSpan,
                FallbackSpan(firstExcessField.span, FallbackSpan(declaration.nameSpan, declaration.span))
            );
        }
        if (!CheckBudget(
                BudgetResource::StructFields, declaration.fields.size(), "maximum struct field count exceeded",
                fieldLimitSpan
            ))
            return false;

        std::unordered_map<std::string, SourceSpan> fieldSpans;
        for (const auto& sourceField : declaration.fields)
        {
            const PathScope fieldPath(m_budget, sourceField.name);
            if (!sourceField.errors.empty())
            {
                m_errors.insert(m_errors.end(), sourceField.errors.begin(), sourceField.errors.end());
                m_currentStruct.clear();
                return false;
            }
            const auto duplicate = fieldSpans.find(sourceField.name);
            if (duplicate != fieldSpans.end())
            {
                m_currentStruct.clear();
                return Fail(
                    ErrorCode::DuplicateField,
                    "duplicate field '" + sourceField.name + "' in struct '" + declaration.name + "'",
                    sourceField.nameSpan, {duplicate->second}
                );
            }
            fieldSpans.emplace(sourceField.name, sourceField.nameSpan);
            if (!ChargeBudget(
                    BudgetResource::TotalStructFields, 1, "maximum total struct field count exceeded",
                    sourceField.nameSpan
                ))
            {
                m_currentStruct.clear();
                return false;
            }

            Storage::Field field;
            field.name = sourceField.name;
            field.span = sourceField.span;
            field.hasDefault = sourceField.defaultValue.has_value();
            if (sourceField.type)
            {
                const auto resolved = ResolveType(*sourceField.type, TypeContext::Field, 1);
                if (!resolved)
                {
                    m_currentStruct.clear();
                    return false;
                }
                field.type = *resolved;
                field.hasType = true;
                field.effectiveType = *resolved;
                field.hasEffectiveType = true;
                const bool unguarded = ContainsUnguardedSelf(field.type, declaration.name);
                if (m_typeGraphDepthExceeded)
                {
                    m_currentStruct.clear();
                    return Fail(ErrorCode::TypeLimit, "maximum type expression depth exceeded", sourceField.nameSpan);
                }
                if (unguarded)
                {
                    m_currentStruct.clear();
                    return Fail(
                        ErrorCode::UnguardedRecursion,
                        "unguarded self-reference to struct " + declaration.name + " in field '" + field.name + "'",
                        sourceField.nameSpan
                    );
                }
            }
            if (field.hasType && field.type.name == "optional" && field.hasDefault)
            {
                m_currentStruct.clear();
                return Fail(
                    ErrorCode::InvalidOptionalDefault, "optional field '" + field.name + "' cannot have a default",
                    sourceField.nameSpan
                );
            }
            if (!field.hasType && !field.hasDefault)
            {
                m_currentStruct.clear();
                return Fail(ErrorCode::Syntax, "struct field must have a type or default", sourceField.span);
            }
            m_storage->schemas[schemaIndex].fields.push_back(std::move(field));
        }
        for (std::size_t fieldIndex = 0; fieldIndex < declaration.fields.size(); ++fieldIndex)
        {
            if (declaration.fields[fieldIndex].defaultValue && !EnsureFieldDefault(schemaIndex, fieldIndex))
            {
                m_currentStruct.clear();
                m_currentStructDeclaration = nullptr;
                m_currentFieldDefaultStates.clear();
                m_currentStructSchema = std::numeric_limits<std::size_t>::max();
                return false;
            }
        }
        m_currentStruct.clear();
        m_currentStructDeclaration = nullptr;
        m_currentFieldDefaultStates.clear();
        m_currentStructSchema = std::numeric_limits<std::size_t>::max();
        m_storage->schemas[schemaIndex].span = declaration.span;
        m_storage->declarations.push_back(DeclarationInfo{
            DeclarationKind::Struct, declaration.name, declaration.span, m_storage->declarations.size(), {}
        });
        return true;
    }

    bool EnsureFieldDefault(std::size_t schemaIndex, std::size_t fieldIndex, std::size_t depth = 0)
    {
        if (schemaIndex != m_currentStructSchema || m_currentStructDeclaration == nullptr)
            return true;
        if (fieldIndex >= m_currentFieldDefaultStates.size() || fieldIndex >= m_currentStructDeclaration->fields.size())
            return false;
        const PathScope fieldPath(m_budget, m_storage->schemas[schemaIndex].fields[fieldIndex].name);
        if (!CheckBudget(
                BudgetResource::ValueDepth, depth, "maximum value depth exceeded",
                m_storage->schemas[schemaIndex].fields[fieldIndex].span
            ))
            return false;
        if (m_currentFieldDefaultStates[fieldIndex] == 2)
            return true;
        const auto& sourceField = m_currentStructDeclaration->fields[fieldIndex];
        if (!sourceField.defaultValue)
            return true;
        if (m_currentFieldDefaultStates[fieldIndex] == 1)
            return Fail(ErrorCode::TypeMismatch, "recursive struct defaults cannot be expanded", sourceField.span);
        m_currentFieldDefaultStates[fieldIndex] = 1;
        const auto defaultValue = BuildValue(*sourceField.defaultValue, depth, false);
        if (!defaultValue)
            return false;
        const auto fieldType = m_storage->schemas[schemaIndex].fields[fieldIndex].type;
        const bool hasType = m_storage->schemas[schemaIndex].fields[fieldIndex].hasType;
        if (hasType)
        {
            if (!Validate(*defaultValue, fieldType, depth))
                return false;
        }
        else if (ContainsEmptyCollection(*defaultValue))
        {
            return Fail(
                ErrorCode::EmptyInference, "empty array or object requires contextual type information",
                sourceField.defaultValue->span
            );
        }
        if (!hasType)
        {
            auto& field = m_storage->schemas[schemaIndex].fields[fieldIndex];
            field.effectiveType.name = InferType(*defaultValue);
            field.effectiveType.span = sourceField.defaultValue->span;
            field.hasEffectiveType = true;
        }
        if (!ChargePendingMapEntries(*defaultValue, sourceField.defaultValue->span))
            return false;
        auto& field = m_storage->schemas[schemaIndex].fields[fieldIndex];
        field.defaultValue = *defaultValue;
        m_currentFieldDefaultStates[fieldIndex] = 2;
        return true;
    }

    void CollectDirectReferences(const AstValue& value, std::vector<std::string>& references) const
    {
        struct Pending
        {
            const AstValue* value;
            std::size_t nextChild;
        };
        std::vector<Pending> pending;
        const AstValue* current = &value;
        while (current != nullptr)
        {
            if (current->kind == AstValueKind::Reference
                && std::find(references.begin(), references.end(), current->name) == references.end())
                references.push_back(current->name);
            if (!current->children.empty())
            {
                pending.push_back(Pending{current, 1});
                current = &current->children.front();
                continue;
            }
            current = nullptr;
            while (!pending.empty())
            {
                Pending& parent = pending.back();
                if (parent.nextChild < parent.value->children.size())
                {
                    current = &parent.value->children[parent.nextChild++];
                    break;
                }
                pending.pop_back();
            }
        }
    }

    bool ResolveTypeDeclaration(const AstDeclaration& declaration)
    {
        if (!declaration.type)
            return Fail(ErrorCode::Syntax, "type declaration has no type expression", declaration.span);
        const TypeKind placeholder = declaration.type->kind == AstTypeKind::Union ? TypeKind::Union : TypeKind::Alias;
        std::size_t schemaIndex = 0;
        if (!AddSchema(declaration, placeholder, schemaIndex))
            return false;
        const PathScope schemaPath(m_budget, declaration.name);
        const auto type = ResolveType(*declaration.type, TypeContext::Alias, 1, declaration.nameSpan);
        if (!type)
            return false;
        StorageType resolved = *type;
        if (resolved.isUnion)
        {
            if (ReferencesTypeName(resolved, declaration.name))
                return Fail(ErrorCode::UnknownType, "recursive type alias is not permitted", declaration.nameSpan);
            m_storage->schemas[schemaIndex].kind = TypeKind::Union;
        }
        else if (ReferencesTypeName(resolved, declaration.name))
            return Fail(ErrorCode::UnknownType, "recursive type alias is not permitted", declaration.nameSpan);
        m_storage->schemas[schemaIndex].type = std::move(resolved);
        if (m_storage->schemas[schemaIndex].kind == TypeKind::Union)
        {
            auto& schema = m_storage->schemas[schemaIndex];
            schema.requiresDiscriminator = schema.type.requiresDiscriminator;
            schema.discriminatorLabels = schema.type.discriminatorLabels;
            schema.discriminatorBranches = schema.type.discriminatorBranches;
            schema.discriminatorPaths = schema.type.discriminatorPaths;
        }
        m_storage->schemas[schemaIndex].span = declaration.span;
        m_storage->declarations.push_back(DeclarationInfo{
            DeclarationKind::Type, declaration.name, declaration.span, m_storage->declarations.size(), {}
        });
        return true;
    }

    bool ResolveEnum(const AstDeclaration& declaration)
    {
        std::size_t schemaIndex = 0;
        if (!AddSchema(declaration, TypeKind::Enum, schemaIndex))
            return false;
        const PathScope schemaPath(m_budget, declaration.name);
        static constexpr std::string_view integerTypes[]
            = {"int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64"};
        if (declaration.underlyingType != "string"
            && std::find(std::begin(integerTypes), std::end(integerTypes), declaration.underlyingType)
                   == std::end(integerTypes))
            return Fail(
                ErrorCode::UnknownType, "enum underlying type must be string or a sized integer",
                declaration.underlyingSpan
            );
        m_storage->schemas[schemaIndex].enumUnderlying = declaration.underlyingType;
        std::unordered_map<std::string, SourceSpan> memberSpans;
        std::unordered_map<std::string, SourceSpan> valueSpans;
        for (std::size_t memberIndex = 0; memberIndex < declaration.enumMembers.size(); ++memberIndex)
        {
            const auto& sourceMember = declaration.enumMembers[memberIndex];
            if (!CheckBudget(
                    BudgetResource::EnumMembers, memberIndex + 1, "maximum enum member count exceeded",
                    sourceMember.span
                ))
                return false;
            const PathScope memberPath(m_budget, sourceMember.name);
            if (!sourceMember.errors.empty())
            {
                m_errors.insert(m_errors.end(), sourceMember.errors.begin(), sourceMember.errors.end());
                return false;
            }
            const auto previousName = memberSpans.find(sourceMember.name);
            if (previousName != memberSpans.end())
                return Fail(
                    ErrorCode::DuplicateEnumMember, "duplicate enum member '" + sourceMember.name + "'",
                    sourceMember.nameSpan, {previousName->second}
                );
            if (!sourceMember.value
                || (sourceMember.value->kind != AstValueKind::String && sourceMember.value->kind != AstValueKind::Number
                ))
                return Fail(ErrorCode::Syntax, "enum member requires a string or number literal", sourceMember.span);
            const auto memberValue = BuildValue(*sourceMember.value, 0, false);
            if (!memberValue)
                return false;
            StorageType underlying;
            underlying.name = declaration.underlyingType;
            if (!Validate(*memberValue, underlying, 0))
                return false;
            const auto& value = m_storage->values[*memberValue];
            const std::string valueIdentity
                = value.kind == ValueKind::Number ? "n:" + NormalizedNumber(value.text) : "s:" + value.text;
            const auto previousValue = valueSpans.find(valueIdentity);
            if (previousValue != valueSpans.end())
                return Fail(
                    ErrorCode::DuplicateEnumMember, "duplicate normalized enum value in '" + declaration.name + "'",
                    sourceMember.value->span, {previousValue->second}
                );
            if (!ChargeBudget(
                    BudgetResource::TotalEnumMembers, 1, "maximum total enum member count exceeded",
                    sourceMember.nameSpan
                ))
                return false;
            memberSpans.emplace(sourceMember.name, sourceMember.nameSpan);
            valueSpans.emplace(valueIdentity, sourceMember.value->span);
            m_storage->schemas[schemaIndex].enumMembers.push_back(
                Storage::EnumMember{sourceMember.name, *memberValue, sourceMember.span}
            );
            m_storage->values[*memberValue].enumName = declaration.name;
            m_storage->values[*memberValue].enumMember = sourceMember.name;
        }
        m_storage->declarations.push_back(DeclarationInfo{
            DeclarationKind::Enum, declaration.name, declaration.span, m_storage->declarations.size(), {}
        });
        return true;
    }

    bool ResolveConstant(const AstDeclaration& declaration)
    {
        const PathScope valuesPath(m_budget, "values");
        const PathScope constantPath(m_budget, declaration.name);
        if (IsReserved(declaration.name) || IsBuiltin(declaration.name) || IsConstructor(declaration.name))
            return Fail(ErrorCode::Syntax, "invalid declaration name", declaration.nameSpan);
        if (!CheckStructConstConflict(declaration.name, declaration.nameSpan, false))
            return false;
        if (!CheckName(declaration.name, declaration.nameSpan))
            return false;
        std::optional<StorageType> declaredType;
        if (declaration.type)
        {
            const auto type = ResolveType(*declaration.type, TypeContext::Constant, 1);
            if (!type)
                return false;
            if (ContainsOptional(*type))
                return Fail(
                    ErrorCode::InvalidOptional, "optional may only be used as the outermost type of a struct field",
                    declaration.nameSpan
                );
            declaredType = *type;
        }
        if (declaration.values.size() != 1)
            return Fail(ErrorCode::Syntax, "constant declaration must have one value", declaration.span);
        std::vector<std::string> directReferences;
        CollectDirectReferences(declaration.values.front(), directReferences);
        m_directReference.clear();
        m_directReferenceSpan = {};
        const auto value = BuildValue(declaration.values.front(), 0, true);
        if (!value)
            return false;
        if (declaredType)
        {
            if (!Validate(*value, *declaredType, 0))
                return false;
        }
        else if (ContainsEmptyCollection(*value))
        {
            return Fail(
                ErrorCode::EmptyInference, "empty array or object requires an explicit contextual type",
                declaration.values.front().span
            );
        }
        if (!ChargePendingMapEntries(*value, declaration.span))
            return false;
        const std::size_t constantIndex = m_storage->constants.size();
        m_constantByName.emplace(declaration.name, constantIndex);
        m_storage->constants.emplace_back(declaration.name, *value);
        m_storage->declarations.push_back(DeclarationInfo{
            DeclarationKind::Constant, declaration.name, declaration.span, m_storage->declarations.size(),
            std::move(directReferences)
        });
        const std::string typeName = declaredType ? CanonicalType(*declaredType) : InferType(*value);
        m_storage->constantDeclaredTypes.push_back(declaredType ? typeName : std::string{});
        m_storage->constantReferences.push_back(m_directReference);
        m_storage->constantReferenceSpans.push_back(m_directReferenceSpan);
        if (m_directReference.empty() || declaredType)
        {
            auto& root = m_storage->values[*value];
            root.inferredType = typeName;
            if (declaredType)
                root.declaredType = typeName;
            if (root.origin.empty())
                root.origin = "literal";
        }
        return true;
    }

    bool ResolveDefault(
        const AstDeclaration& declaration, std::size_t index, std::size_t count, SourceSpan nextDeclarationSpan
    )
    {
        const PathScope defaultPath(m_budget, declaration.name);
        if (index + 1 != count)
            return Fail(ErrorCode::DefaultNotFinal, "default selector must be final", nextDeclarationSpan);
        const auto target = m_constantByName.find(declaration.name);
        if (target == m_constantByName.end())
            return Fail(
                ErrorCode::UnknownReference, "unknown default constant: " + declaration.name, declaration.nameSpan
            );
        if (m_defaultSeen)
            return Fail(ErrorCode::DuplicateDeclaration, "duplicate default selector", declaration.nameSpan);
        m_defaultSeen = true;
        m_storage->defaultName = declaration.name;
        m_storage->declarations.push_back(DeclarationInfo{
            DeclarationKind::Default, declaration.name, declaration.span, m_storage->declarations.size(), {}
        });
        return true;
    }

    enum class TypeContext
    {
        Constant,
        Alias,
        Field
    };

    std::optional<StorageType>
    ResolveType(const AstType& source, TypeContext context, std::size_t depth, SourceSpan duplicateBranchSpan = {})
    {
        if (!CheckBudget(BudgetResource::TypeDepth, depth, "maximum type expression depth exceeded", source.span)
            || !ChargeBudget(BudgetResource::TypeNodes, 1, "maximum type expression node count exceeded", source.span))
            return std::nullopt;
        if (source.kind == AstTypeKind::Invalid)
        {
            Fail(ErrorCode::Syntax, "invalid type expression", source.span);
            return std::nullopt;
        }
        if (source.kind == AstTypeKind::Optional && !source.arguments.empty()
            && source.arguments.front().kind == AstTypeKind::Optional)
        {
            const SourceSpan argumentSpan = source.arguments.front().span;
            const SourceSpan diagnosticSpan = argumentSpan.length == 0
                                                  ? argumentSpan
                                                  : m_source.Span(argumentSpan.offset + argumentSpan.length - 1, 1);
            Fail(ErrorCode::InvalidOptional, "optional cannot contain optional", diagnosticSpan);
            return std::nullopt;
        }
        StorageType type;
        type.span = source.span;
        switch (source.kind)
        {
        case AstTypeKind::Named:
            type.name = source.name;
            if (!IsBuiltin(type.name) && !FindSchema(type.name))
            {
                if (type.name == m_currentStruct && !m_currentStruct.empty())
                {
                    const auto currentIndex = FindSchema(type.name);
                    if (!currentIndex || m_storage->schemas[*currentIndex].kind != TypeKind::Struct)
                    {
                        Fail(ErrorCode::UnknownType, "recursive type alias is not permitted", source.span);
                        return std::nullopt;
                    }
                }
                else
                {
                    Fail(ErrorCode::UnknownType, "unknown type \"" + type.name + "\"", source.span);
                    return std::nullopt;
                }
            }
            if (!source.arguments.empty())
            {
                Fail(ErrorCode::TypeMismatch, "named types cannot have type arguments", source.span);
                return std::nullopt;
            }
            return type;
        case AstTypeKind::Array:
            type.name = "array";
            break;
        case AstTypeKind::Map:
            type.name = "map";
            break;
        case AstTypeKind::Tuple:
            type.name = "tuple";
            break;
        case AstTypeKind::Optional:
            type.name = "optional";
            break;
        case AstTypeKind::Union:
            type.name = "union";
            type.isUnion = true;
            break;
        case AstTypeKind::Invalid:
            break;
        }
        const std::size_t minimum = 1U;
        const std::size_t maximum = type.name == "tuple" || type.isUnion ? std::numeric_limits<std::size_t>::max() : 1U;
        if (source.arguments.size() < minimum || source.arguments.size() > maximum)
        {
            const SourceSpan aritySpan
                = source.span.length == 0 ? source.span : m_source.Span(source.span.offset + source.span.length - 1, 1);
            Fail(
                ErrorCode::TypeMismatch,
                type.name == "tuple" ? "tuple requires at least one type argument"
                                     : "type constructor requires exactly one argument",
                aritySpan
            );
            return std::nullopt;
        }
        if (type.isUnion)
        {
            if (source.arguments.size() < 2)
            {
                Fail(ErrorCode::TypeMismatch, "union requires at least two branches", source.span);
                return std::nullopt;
            }
            SourceSpan branchLimitSpan = source.span;
            if (source.arguments.size() > m_limits.maxUnionBranches)
                branchLimitSpan = FallbackSpan(source.arguments[m_limits.maxUnionBranches].span, source.span);
            if (!CheckBudget(
                    BudgetResource::UnionBranches, source.arguments.size(), "maximum union branch count exceeded",
                    branchLimitSpan
                ))
                return std::nullopt;
        }
        for (const auto& argument : source.arguments)
        {
            if (!PreflightTypeNodes(argument))
                return std::nullopt;
            const auto resolved = ResolveType(argument, context, depth + 1, duplicateBranchSpan);
            if (!resolved)
                return std::nullopt;
            type.arguments.push_back(*resolved);
        }
        if (type.isUnion && !ValidateUnionDefinition(type, source.span, duplicateBranchSpan))
            return std::nullopt;

        if (context == TypeContext::Constant)
            return type;

        if (type.name == "optional")
        {
            if (context != TypeContext::Field || ContainsOptional(type.arguments.front()))
            {
                Fail(
                    ErrorCode::InvalidOptional,
                    context == TypeContext::Field ? "optional cannot contain optional"
                                                  : "optional may only be used as the outermost type of a struct field",
                    source.span
                );
                return std::nullopt;
            }
        }
        else if (ContainsOptional(type))
        {
            Fail(
                ErrorCode::InvalidOptional, "optional may only be used as the outermost type of a struct field",
                source.span
            );
            return std::nullopt;
        }
        return type;
    }

    bool PreflightTypeNodes(const AstType& source)
    {
        std::vector<const AstType*> pending{&source};
        std::size_t count = 0;
        while (!pending.empty())
        {
            const AstType* current = pending.back();
            pending.pop_back();
            if (count != std::numeric_limits<std::size_t>::max())
                ++count;
            for (const auto& argument : current->arguments)
                pending.push_back(&argument);
        }
        const auto failure = m_budget.CheckCombined(
            BudgetResource::TypeNodes, m_budget.Used(BudgetResource::TypeNodes), count,
            "maximum type expression node count exceeded", source.span
        );
        return !failure || Fail(failure->code, failure->message, failure->span);
    }

    bool ContainsOptional(const StorageType& type) const
    {
        if (type.name == "optional")
            return true;
        for (const auto& argument : type.arguments)
            if (ContainsOptional(argument))
                return true;
        return false;
    }

    bool ReferencesTypeName(const StorageType& type, std::string_view name) const
    {
        std::vector<const StorageType*> pending{&type};
        while (!pending.empty())
        {
            const StorageType* current = pending.back();
            pending.pop_back();
            if (current->name == name)
                return true;
            for (const auto& argument : current->arguments)
                pending.push_back(&argument);
        }
        return false;
    }

    bool ContainsUnguardedSelf(const StorageType& type, std::string_view name) const
    {
        m_typeGraphDepthExceeded = false;
        struct WorkItem
        {
            const StorageType* type;
            bool guarded;
        };
        std::vector<WorkItem> pending{{&type, false}};
        while (!pending.empty())
        {
            const WorkItem item = pending.back();
            pending.pop_back();
            if (item.type->name == name && !item.guarded)
                return true;
            const bool collectionGuard = item.guarded || item.type->name == "array" || item.type->name == "map"
                                         || item.type->name == "optional";
            const bool unionHasNull = item.type->isUnion
                                      && std::any_of(
                                          item.type->arguments.begin(), item.type->arguments.end(),
                                          [&](const StorageType& branch) { return ContainsNullType(branch, 0); }
                                      );
            if (m_typeGraphDepthExceeded)
                return false;
            for (const auto& argument : item.type->arguments)
                pending.push_back(WorkItem{&argument, collectionGuard || unionHasNull});
        }
        return false;
    }

    bool ContainsNullType(const StorageType& type, std::size_t depth) const
    {
        struct WorkItem
        {
            const StorageType* type;
            std::size_t depth;
        };
        std::vector<WorkItem> pending{{&type, depth}};
        std::vector<std::size_t> visitedDepth(m_storage->schemas.size(), std::numeric_limits<std::size_t>::max());
        while (!pending.empty())
        {
            const WorkItem item = pending.back();
            pending.pop_back();
            if (m_budget.Check(BudgetResource::TypeDepth, item.depth, "maximum type expression depth exceeded"))
            {
                m_typeGraphDepthExceeded = true;
                return false;
            }
            if (item.type->name == "null")
                return true;
            for (const auto& argument : item.type->arguments)
                pending.push_back(WorkItem{&argument, item.depth + 1});
            const auto schemaIndex = FindSchema(item.type->name);
            if (!schemaIndex || visitedDepth[*schemaIndex] <= item.depth)
                continue;
            const auto& schema = m_storage->schemas[*schemaIndex];
            if (schema.kind == TypeKind::Alias || schema.kind == TypeKind::Union)
            {
                visitedDepth[*schemaIndex] = item.depth;
                pending.push_back(WorkItem{&schema.type, item.depth + 1});
            }
        }
        return false;
    }

    bool ValidateUnionDefinition(StorageType& type, SourceSpan span, SourceSpan duplicateBranchSpan)
    {
        std::vector<StorageType> flattened;
        for (const auto& branch : type.arguments)
        {
            if (branch.isUnion)
                flattened.insert(flattened.end(), branch.arguments.begin(), branch.arguments.end());
            else
                flattened.push_back(branch);
        }
        type.arguments = std::move(flattened);
        if (type.arguments.empty()
            || !CheckBudget(
                BudgetResource::UnionBranches, type.arguments.size(), "maximum union branch count exceeded",
                type.arguments.size() > m_limits.maxUnionBranches
                    ? FallbackSpan(type.arguments[m_limits.maxUnionBranches].span, span)
                    : span
            ))
            return false;
        for (std::size_t index = 0; index < type.arguments.size(); ++index)
        {
            const std::string identity = CanonicalType(type.arguments[index]);
            for (std::size_t prior = 0; prior < index; ++prior)
            {
                if (CanonicalType(type.arguments[prior]) == identity)
                    return Fail(
                        ErrorCode::DuplicateBranch, "duplicate union branch " + identity,
                        duplicateBranchSpan.length == 0 ? type.arguments[index].span : duplicateBranchSpan,
                        {type.arguments[prior].span}
                    );
            }
            if (!ChargeBudget(BudgetResource::TotalUnionBranches, 1, "maximum total union branch count exceeded", span))
                return false;
        }
        std::vector<ObjectLeaf> leaves;
        m_typeGraphDepthExceeded = false;
        for (const auto& branch : type.arguments)
            CollectObjectLeaves(branch, leaves, 0, {});
        if (m_typeGraphDepthExceeded)
            return Fail(ErrorCode::TypeLimit, "maximum type expression depth exceeded", span);
        bool overlap = false;
        for (std::size_t left = 0; left < leaves.size(); ++left)
        {
            for (std::size_t right = left + 1; right < leaves.size(); ++right)
            {
                if ((leaves[left].map && leaves[right].map)
                    || (!leaves[left].map && !leaves[right].map && leaves[left].identity == leaves[right].identity))
                    overlap = true;
            }
        }
        type.requiresDiscriminator = overlap;
        type.discriminatorLabels.clear();
        type.discriminatorBranches.clear();
        type.discriminatorPaths.clear();
        if (!overlap)
            return true;
        for (const auto& leaf : leaves)
        {
            if (leaf.label.empty())
                return Fail(
                    ErrorCode::InvalidDiscriminator, "overlapping object union branch has no stable label", span
                );
            if (std::find(type.discriminatorLabels.begin(), type.discriminatorLabels.end(), leaf.label)
                != type.discriminatorLabels.end())
                return Fail(
                    ErrorCode::InvalidDiscriminator, "duplicate object union discriminator label: " + leaf.label, span
                );
            type.discriminatorLabels.push_back(leaf.label);
            type.discriminatorBranches.push_back(leaf.type);
            auto path = leaf.path;
            path.push_back(leaf.label);
            type.discriminatorPaths.push_back(std::move(path));
        }
        return true;
    }

    bool IsMapType(const StorageType& type, std::size_t depth = 0) const
    {
        if (m_budget.Check(BudgetResource::TypeDepth, depth, "maximum type expression depth exceeded"))
        {
            m_typeGraphDepthExceeded = true;
            return false;
        }
        if (type.name == "map")
            return true;
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return false;
        const auto& schema = m_storage->schemas[*schemaIndex];
        if (schema.kind == TypeKind::Alias)
            return IsMapType(schema.type, depth + 1);
        return false;
    }

    bool IsStructType(const StorageType& type, std::string& identity, std::size_t depth = 0) const
    {
        if (m_budget.Check(BudgetResource::TypeDepth, depth, "maximum type expression depth exceeded"))
        {
            m_typeGraphDepthExceeded = true;
            return false;
        }
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return false;
        const auto& schema = m_storage->schemas[*schemaIndex];
        if (schema.kind == TypeKind::Struct)
        {
            identity = schema.name;
            return true;
        }
        return schema.kind == TypeKind::Alias && IsStructType(schema.type, identity, depth + 1);
    }

    std::string BranchIdentity(const StorageType& type) const
    {
        if (type.isUnion || !type.arguments.empty())
            return CanonicalType(type);
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return type.name;
        const auto& schema = m_storage->schemas[*schemaIndex];
        switch (schema.kind)
        {
        case TypeKind::Boolean:
        case TypeKind::String:
        case TypeKind::Number:
        case TypeKind::Array:
        case TypeKind::Map:
        case TypeKind::Tuple:
            return type.name;
        case TypeKind::Alias:
            return "alias:" + schema.name;
        case TypeKind::Struct:
            return "struct:" + schema.name;
        case TypeKind::Enum:
            return "enum:" + schema.name;
        case TypeKind::Union:
            return "union:" + schema.name;
        case TypeKind::Unknown:
            return type.name;
        }
        return type.name;
    }

    bool IsUnionType(const StorageType& type, std::size_t depth = 0) const
    {
        if (m_budget.Check(BudgetResource::TypeDepth, depth, "maximum type expression depth exceeded"))
        {
            m_typeGraphDepthExceeded = true;
            return false;
        }
        if (type.isUnion)
            return true;
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return false;
        const auto& schema = m_storage->schemas[*schemaIndex];
        return schema.kind == TypeKind::Union
               || (schema.kind == TypeKind::Alias && IsUnionType(schema.type, depth + 1));
    }

    void CollectObjectLeaves(
        const StorageType& type, std::vector<ObjectLeaf>& leaves, std::size_t depth, std::vector<std::string> path
    ) const
    {
        if (m_budget.Check(BudgetResource::TypeDepth, depth, "maximum type expression depth exceeded"))
        {
            m_typeGraphDepthExceeded = true;
            return;
        }
        if (type.isUnion)
        {
            for (const auto& branch : type.arguments)
                CollectObjectLeaves(branch, leaves, depth + 1, path);
            return;
        }
        if (type.name == "map")
        {
            leaves.push_back(ObjectLeaf{"", "map", true, type, std::move(path)});
            return;
        }
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return;
        const auto& schema = m_storage->schemas[*schemaIndex];
        if (schema.kind == TypeKind::Union)
        {
            path.push_back(schema.name);
            for (const auto& branch : schema.type.arguments)
                CollectObjectLeaves(branch, leaves, depth + 1, path);
        }
        else if (schema.kind == TypeKind::Struct)
        {
            leaves.push_back(ObjectLeaf{schema.name, schema.name, false, type, std::move(path)});
        }
        else if (schema.kind == TypeKind::Alias)
        {
            if (IsUnionType(schema.type))
            {
                path.push_back(schema.name);
                CollectObjectLeaves(schema.type, leaves, depth + 1, std::move(path));
            }
            else if (IsMapType(schema.type))
            {
                leaves.push_back(ObjectLeaf{schema.name, "map", true, type, std::move(path)});
            }
            else
            {
                std::string structIdentity;
                if (IsStructType(schema.type, structIdentity))
                    leaves.push_back(ObjectLeaf{schema.name, structIdentity, false, type, std::move(path)});
            }
        }
    }

    std::optional<std::size_t> StoreNode(StorageNode node, SourceSpan span)
    {
        if (node.span.length == 0)
            node.span = span;
        const std::size_t id = m_storage->values.size();
        m_storage->values.push_back(std::move(node));
        return id;
    }

    bool CheckString(std::string_view value, SourceSpan span, std::string_view kind)
    {
        return CheckBudget(
            BudgetResource::StringBytes, value.size(), "maximum " + std::string(kind) + " size exceeded", span
        );
    }

    bool CheckNumber(std::string_view lexeme, SourceSpan span)
    {
        std::size_t digits = 0;
        for (const char value : lexeme)
            if (value >= '0' && value <= '9')
                ++digits;
        if (!CheckBudget(BudgetResource::NumberDigits, digits, "maximum numeric digit count exceeded", span))
            return false;
        const std::size_t exponentPosition = lexeme.find_first_of("eE");
        if (exponentPosition == std::string_view::npos)
            return true;
        std::size_t index = exponentPosition + 1;
        bool negative = false;
        if (index < lexeme.size() && (lexeme[index] == '+' || lexeme[index] == '-'))
        {
            negative = lexeme[index] == '-';
            ++index;
        }
        std::size_t exponent = 0;
        for (; index < lexeme.size(); ++index)
        {
            if (lexeme[index] == '_')
                continue;
            if (lexeme[index] < '0' || lexeme[index] > '9')
                continue;
            const std::size_t digit = static_cast<std::size_t>(lexeme[index] - '0');
            const std::size_t limit = m_limits.maxNumberExponent;
            if (exponent > limit / 10 || (exponent == limit / 10 && digit > limit % 10))
                return Fail(ErrorCode::InputLimit, "maximum numeric exponent exceeded", span);
            exponent = exponent * 10 + digit;
        }
        static_cast<void>(negative);
        return CheckBudget(BudgetResource::NumberExponent, exponent, "maximum numeric exponent exceeded", span);
    }

    std::optional<std::size_t> BuildValue(const AstValue& source, std::size_t depth, bool directReference)
    {
        if (!CheckBudget(BudgetResource::ValueDepth, depth, "maximum value depth exceeded", source.span))
            return std::nullopt;
        if (!source.errors.empty())
        {
            m_errors.insert(m_errors.end(), source.errors.begin(), source.errors.end());
            return std::nullopt;
        }
        if (source.kind == AstValueKind::Reference)
        {
            const auto found = m_constantByName.find(source.name);
            if (found == m_constantByName.end())
            {
                Fail(ErrorCode::UnknownReference, "unknown or forward constant reference: " + source.name, source.span);
                return std::nullopt;
            }
            if (!ChargeBudget(BudgetResource::References, 1, "maximum constant reference work exceeded", source.span))
                return std::nullopt;
            const std::size_t target = m_storage->constants[found->second].second;
            const auto copy = CloneTree(target, depth, source.span);
            if (!copy)
                return std::nullopt;
            auto& root = m_storage->values[*copy];
            root.origin = "const reference";
            if (root.reference.empty())
                root.reference = source.name;
            root.span = source.span;
            if (directReference)
            {
                m_directReference = source.name;
                m_directReferenceSpan = source.span;
            }
            return copy;
        }
        if (source.kind == AstValueKind::Invalid)
        {
            Fail(ErrorCode::Syntax, "invalid value", source.span);
            return std::nullopt;
        }
        if (!ChargeBudget(BudgetResource::ValueNodes, 1, "maximum semantic value node count exceeded", source.span))
            return std::nullopt;
        if (source.kind == AstValueKind::StructInstantiation)
            return BuildStructValue(source, depth);

        StorageNode node;
        node.span = source.span;
        node.origin = "literal";
        switch (source.kind)
        {
        case AstValueKind::Null:
            node.kind = ValueKind::Null;
            node.inferredType = "null";
            break;
        case AstValueKind::Boolean:
            node.kind = ValueKind::Boolean;
            node.boolean = source.boolean;
            node.inferredType = "bool";
            break;
        case AstValueKind::String:
            if (!source.hasCookedString)
            {
                Fail(ErrorCode::InvalidEscape, "invalid string literal", source.span);
                return std::nullopt;
            }
            if (!CheckString(source.cookedString, source.span, "string"))
                return std::nullopt;
            node.kind = ValueKind::String;
            node.text = source.cookedString;
            node.inferredType = "string";
            break;
        case AstValueKind::Number:
        {
            const std::string_view lexeme = source.rawLexeme;
            if (!CheckNumber(lexeme, source.span))
                return std::nullopt;
            const auto number = Number::Parse(lexeme);
            if (!number)
            {
                Fail(ErrorCode::InvalidNumber, number.Error().message, source.span);
                return std::nullopt;
            }
            node.kind = ValueKind::Number;
            node.text = number.Value().String();
            node.inferredType = "number";
            break;
        }
        case AstValueKind::Array:
        {
            node.kind = ValueKind::Array;
            const SourceSpan arrayLimitSpan = source.children.size() > m_limits.maxArrayEntries
                                                  ? source.children[m_limits.maxArrayEntries].span
                                                  : source.span;
            if (!CheckBudget(
                    BudgetResource::ArrayEntries, source.children.size(), "maximum array entry count exceeded",
                    arrayLimitSpan
                ))
                return std::nullopt;
            for (std::size_t index = 0; index < source.children.size(); ++index)
            {
                const PathScope itemPath(m_budget, std::to_string(index));
                const auto childId = BuildValue(source.children[index], depth + 1, false);
                if (!childId)
                    return std::nullopt;
                if (!ChargeBudget(
                        BudgetResource::TotalArrayEntries, 1, "maximum total array entry count exceeded", source.span
                    ))
                    return std::nullopt;
                node.children.push_back(*childId);
            }
            node.inferredType = InferArrayType(node.children);
            node.mixedCollection = IsMixedArray(node.children);
            break;
        }
        case AstValueKind::Object:
            return BuildObjectValue(source, depth);
        case AstValueKind::Reference:
        case AstValueKind::StructInstantiation:
        case AstValueKind::Invalid:
            Fail(ErrorCode::Syntax, "invalid value", source.span);
            return std::nullopt;
        }
        return StoreNode(std::move(node), source.span);
    }

    std::optional<std::size_t> BuildObjectValue(const AstValue& source, std::size_t depth)
    {
        StorageNode node;
        node.kind = ValueKind::Object;
        node.span = source.span;
        node.origin = "literal";
        const bool hasDiscriminatorCandidate
            = !source.entries.empty() && source.entries.front().stringKey && source.entries.front().key == "$type";
        const std::size_t logicalEntryCount = source.entries.size() - (hasDiscriminatorCandidate ? 1U : 0U);
        SourceSpan mapLimitSpan = source.span;
        if (logicalEntryCount > m_limits.maxMapEntries)
        {
            const std::size_t firstExcessIndex = m_limits.maxMapEntries + (hasDiscriminatorCandidate ? 1U : 0U);
            const auto& firstExcessEntry = source.entries[firstExcessIndex];
            mapLimitSpan = firstExcessEntry.span;
            if (firstExcessEntry.valueIndex < source.children.size())
                mapLimitSpan = FallbackSpan(source.children[firstExcessEntry.valueIndex].span, mapLimitSpan);
            mapLimitSpan = FallbackSpan(mapLimitSpan, source.span);
        }
        if (!CheckBudget(
                BudgetResource::MapEntries, logicalEntryCount, "maximum map entry count exceeded", mapLimitSpan
            ))
            return std::nullopt;
        std::size_t keyBytes = 0;
        std::unordered_map<std::string, SourceSpan> seen;
        for (std::size_t index = 0; index < source.entries.size(); ++index)
        {
            const auto& sourceEntry = source.entries[index];
            {
                const PathScope entryPath(m_budget, sourceEntry.key);
                if (sourceEntry.malformed || sourceEntry.valueIndex >= source.children.size())
                {
                    Fail(ErrorCode::Syntax, "malformed object entry", sourceEntry.span);
                    return std::nullopt;
                }
                if (!CheckString(sourceEntry.key, sourceEntry.keySpan, "object key"))
                    return std::nullopt;
            }
            if (const auto failure = m_budget.CheckCombined(
                    BudgetResource::KeyBytes, keyBytes, sourceEntry.key.size(), "maximum object key bytes exceeded",
                    sourceEntry.keySpan
                ))
            {
                Fail(failure->code, failure->message, failure->span);
                return std::nullopt;
            }
            keyBytes += sourceEntry.key.size();
            const PathScope entryPath(m_budget, sourceEntry.key);
            const auto duplicate = seen.find(sourceEntry.key);
            if (duplicate != seen.end())
            {
                FailOptionalNode(
                    ErrorCode::DuplicateKey, "duplicate object key '" + sourceEntry.key + "'", sourceEntry.keySpan,
                    duplicate->second
                );
                return std::nullopt;
            }
            seen.emplace(sourceEntry.key, sourceEntry.keySpan);
            const auto child = BuildValue(source.children[sourceEntry.valueIndex], depth + 1, false);
            if (!child)
                return std::nullopt;
            const bool discriminatorCandidate = index == 0 && sourceEntry.stringKey && sourceEntry.key == "$type";
            const std::size_t logicalCount = node.entries.size() - (node.pendingTypeEntry ? 1U : 0U);
            if (!discriminatorCandidate && logicalCount >= m_limits.maxMapEntries)
            {
                Fail(ErrorCode::InputLimit, "maximum map entry count exceeded", sourceEntry.keySpan);
                return std::nullopt;
            }
            if (!discriminatorCandidate
                && !ChargeBudget(
                    BudgetResource::TotalMapEntries, 1, "maximum total map entry count exceeded", sourceEntry.keySpan
                ))
                return std::nullopt;
            node.entries.emplace_back(sourceEntry.key, *child);
            node.entryKeySpans.push_back(sourceEntry.keySpan);
            node.entryKeyQuoted.push_back(sourceEntry.stringKey);
            node.entryExtra.push_back(false);
            if (discriminatorCandidate)
                node.pendingTypeEntry = true;
        }
        node.inferredType = InferMapType(node.entries, node.pendingTypeEntry);
        node.mixedCollection = IsMixedMap(node.entries, node.pendingTypeEntry);
        return StoreNode(std::move(node), source.span);
    }

    std::optional<std::size_t> BuildStructValue(const AstValue& source, std::size_t depth)
    {
        const auto schemaIndex = FindSchema(source.name);
        if (!schemaIndex || m_storage->schemas[*schemaIndex].kind != TypeKind::Struct)
        {
            Fail(ErrorCode::UnknownStruct, "unknown struct type '" + source.name + "'", source.span);
            return std::nullopt;
        }
        const auto& schema = m_storage->schemas[*schemaIndex];
        struct SuppliedField
        {
            std::string key;
            std::size_t value = 0;
            SourceSpan keySpan;
            bool quoted = false;
        };
        std::vector<SuppliedField> supplied;
        std::unordered_map<std::string, SourceSpan> seen;
        std::size_t keyBytes = 0;
        for (const auto& sourceEntry : source.entries)
        {
            {
                const PathScope fieldPath(m_budget, sourceEntry.key);
                if (sourceEntry.malformed || sourceEntry.valueIndex >= source.children.size())
                {
                    Fail(ErrorCode::Syntax, "malformed struct field", sourceEntry.span);
                    return std::nullopt;
                }
                if (!CheckString(sourceEntry.key, sourceEntry.keySpan, "struct field name"))
                    return std::nullopt;
            }
            if (const auto failure = m_budget.CheckCombined(
                    BudgetResource::KeyBytes, keyBytes, sourceEntry.key.size(), "maximum object key bytes exceeded",
                    sourceEntry.keySpan
                ))
            {
                Fail(failure->code, failure->message, failure->span);
                return std::nullopt;
            }
            keyBytes += sourceEntry.key.size();
            const PathScope fieldPath(m_budget, sourceEntry.key);
            const auto duplicate = seen.find(sourceEntry.key);
            if (duplicate != seen.end())
            {
                FailOptionalNode(
                    ErrorCode::DuplicateField,
                    "duplicate field '" + sourceEntry.key + "' in struct '" + source.name + "'", sourceEntry.keySpan,
                    duplicate->second
                );
                return std::nullopt;
            }
            seen.emplace(sourceEntry.key, sourceEntry.keySpan);
            const auto field = std::find_if(
                schema.fields.begin(), schema.fields.end(),
                [&](const Storage::Field& candidate) { return candidate.name == sourceEntry.key; }
            );
            if (field == schema.fields.end() && !source.forced)
            {
                FailOptionalNode(
                    ErrorCode::UnknownField,
                    "field '" + sourceEntry.key + "' not defined in struct '" + source.name + "'", sourceEntry.keySpan
                );
                return std::nullopt;
            }
            const auto value = BuildValue(source.children[sourceEntry.valueIndex], depth + 1, false);
            if (!value)
                return std::nullopt;
            if (field != schema.fields.end() && field->hasType && !Validate(*value, field->type, depth + 1))
                return std::nullopt;
            supplied.push_back(SuppliedField{sourceEntry.key, *value, sourceEntry.keySpan, sourceEntry.stringKey});
        }

        StorageNode node;
        node.kind = ValueKind::Object;
        node.structName = source.name;
        node.forced = source.forced;
        node.origin = "struct instantiation";
        node.inferredType = source.name;
        node.span = source.span;
        for (std::size_t fieldIndex = 0; fieldIndex < schema.fields.size(); ++fieldIndex)
        {
            const auto& field = schema.fields[fieldIndex];
            const PathScope fieldPath(m_budget, field.name);
            if (!field.hasDefault)
                continue;
            if (!EnsureFieldDefault(*schemaIndex, fieldIndex, depth + 1))
                return std::nullopt;
            const auto defaultValue = m_storage->schemas[*schemaIndex].fields[fieldIndex].defaultValue;
            const auto copy = CloneTree(defaultValue, depth + 1, source.span);
            if (!copy)
                return std::nullopt;
            node.entries.emplace_back(field.name, *copy);
            node.entryKeySpans.push_back(field.span);
            node.entryKeyQuoted.push_back(false);
            node.entryExtra.push_back(false);
        }
        for (const auto& item : supplied)
        {
            const auto field = std::find_if(
                schema.fields.begin(), schema.fields.end(),
                [&](const Storage::Field& candidate) { return candidate.name == item.key; }
            );
            if (field != schema.fields.end() && field->hasDefault)
            {
                const auto existing = std::find_if(
                    node.entries.begin(), node.entries.end(), [&](const auto& entry) { return entry.first == item.key; }
                );
                if (existing == node.entries.end())
                {
                    node.entries.emplace_back(item.key, item.value);
                    node.entryKeySpans.push_back(item.keySpan);
                    node.entryKeyQuoted.push_back(item.quoted);
                    node.entryExtra.push_back(false);
                    continue;
                }
                const std::size_t entryIndex = static_cast<std::size_t>(existing - node.entries.begin());
                existing->second = item.value;
                node.entryKeySpans[entryIndex] = item.keySpan;
                node.entryKeyQuoted[entryIndex] = item.quoted;
            }
            else
            {
                node.entries.emplace_back(item.key, item.value);
                node.entryKeySpans.push_back(item.keySpan);
                node.entryKeyQuoted.push_back(item.quoted);
                node.entryExtra.push_back(field == schema.fields.end());
            }
        }
        for (const auto& field : schema.fields)
        {
            const PathScope fieldPath(m_budget, field.name);
            const auto found = std::find_if(
                supplied.begin(), supplied.end(), [&](const SuppliedField& item) { return item.key == field.name; }
            );
            if (found != supplied.end() || field.hasDefault)
                continue;
            if (field.hasType && field.type.name == "optional")
            {
                node.absentFields.push_back(field.name);
            }
            else if (field.hasType)
            {
                Fail(
                    ErrorCode::MissingField, "missing required field '" + field.name + "' in struct " + source.name,
                    source.span, {field.span}
                );
                return std::nullopt;
            }
        }
        if (!CheckBudget(
                BudgetResource::StructFields, node.entries.size(), "maximum struct field count exceeded", source.span
            )
            || !ChargeBudget(
                BudgetResource::TotalStructFields, node.entries.size(), "maximum total struct field count exceeded",
                source.span
            )
            || !ChargeBudget(
                BudgetResource::TotalMapEntries, node.entries.size(), "maximum total map entry count exceeded",
                source.span
            ))
            return std::nullopt;
        return StoreNode(std::move(node), source.span);
    }

    bool FailOptionalNode(
        ErrorCode code, std::string message, SourceSpan span, std::optional<SourceSpan> related = std::nullopt
    )
    {
        std::vector<SourceSpan> relatedSpans;
        if (related)
            relatedSpans.push_back(*related);
        Fail(code, std::move(message), span, std::move(relatedSpans));
        return false;
    }

    std::optional<std::size_t> CloneTree(std::size_t sourceId, std::size_t depth, SourceSpan referenceSpan)
    {
        if (sourceId >= m_storage->values.size())
        {
            Fail(ErrorCode::TypeMismatch, "invalid semantic value reference", referenceSpan);
            return std::nullopt;
        }
        if (!CheckBudget(BudgetResource::ValueDepth, depth, "maximum value depth exceeded", referenceSpan))
            return std::nullopt;
        if (!ChargeBudget(BudgetResource::ValueNodes, 1, "maximum semantic value node count exceeded", referenceSpan))
            return std::nullopt;
        const StorageNode original = m_storage->values[sourceId];
        StorageNode copy = original;
        copy.children.clear();
        copy.entries.clear();
        for (const std::size_t child : original.children)
        {
            const auto childCopy = CloneTree(child, depth + 1, referenceSpan);
            if (!childCopy)
                return std::nullopt;
            copy.children.push_back(*childCopy);
        }
        for (const auto& entry : original.entries)
        {
            const auto childCopy = CloneTree(entry.second, depth + 1, referenceSpan);
            if (!childCopy)
                return std::nullopt;
            copy.entries.emplace_back(entry.first, *childCopy);
        }
        const auto cloned = StoreNode(std::move(copy), referenceSpan);
        if (!cloned)
            return std::nullopt;
        if (!ChargeCollectionNode(*cloned, referenceSpan))
            return std::nullopt;
        return cloned;
    }

    bool ChargeCollectionNode(std::size_t id, SourceSpan span)
    {
        if (id >= m_storage->values.size())
            return true;
        const auto& node = m_storage->values[id];
        if (node.kind == ValueKind::Array)
        {
            if (!CheckBudget(
                    BudgetResource::ArrayEntries, node.children.size(), "maximum expanded array entry count exceeded",
                    span
                )
                || !ChargeBudget(
                    BudgetResource::TotalArrayEntries, node.children.size(),
                    "maximum expanded array entry count exceeded", span
                ))
                return false;
        }
        if (node.kind == ValueKind::Object)
        {
            const std::size_t count = node.entries.size() - (node.pendingTypeEntry ? 1U : 0U);
            if ((!node.structName.empty()
                 && !CheckBudget(
                     BudgetResource::StructFields, count, "maximum expanded struct field count exceeded", span
                 ))
                || (node.structName.empty()
                    && !CheckBudget(
                        BudgetResource::MapEntries, count, "maximum expanded map entry count exceeded", span
                    ))
                || !ChargeBudget(
                    BudgetResource::TotalMapEntries, count, "maximum expanded map entry count exceeded", span
                ))
                return false;
            if (!node.structName.empty())
            {
                if (!ChargeBudget(
                        BudgetResource::TotalStructFields, count, "maximum expanded struct field count exceeded", span
                    ))
                    return false;
            }
        }
        return true;
    }

    bool ChargePendingMapEntries(std::size_t root, SourceSpan span)
    {
        std::vector<std::size_t> pending{root};
        while (!pending.empty())
        {
            const std::size_t id = pending.back();
            pending.pop_back();
            if (id >= m_storage->values.size())
                continue;
            auto& node = m_storage->values[id];
            if (node.pendingTypeEntry)
            {
                if (!CheckBudget(
                        BudgetResource::MapEntries, node.entries.size(), "maximum map entry count exceeded", span
                    )
                    || !ChargeBudget(BudgetResource::TotalMapEntries, 1, "maximum map entry count exceeded", span))
                    return false;
                node.pendingTypeEntry = false;
                node.inferredType = InferMapType(node.entries, false);
                node.mixedCollection = IsMixedMap(node.entries, false);
            }
            pending.insert(pending.end(), node.children.begin(), node.children.end());
            for (const auto& entry : node.entries)
                pending.push_back(entry.second);
        }
        return true;
    }

    bool ContainsEmptyCollection(std::size_t root) const
    {
        std::vector<std::size_t> pending{root};
        while (!pending.empty())
        {
            const std::size_t id = pending.back();
            pending.pop_back();
            if (id >= m_storage->values.size())
                continue;
            const auto& node = m_storage->values[id];
            if (node.declaredType.empty()
                && ((node.kind == ValueKind::Array && node.children.empty())
                    || (node.kind == ValueKind::Object && node.entries.empty() && node.structName.empty())))
                return true;
            pending.insert(pending.end(), node.children.begin(), node.children.end());
            for (const auto& entry : node.entries)
                pending.push_back(entry.second);
        }
        return false;
    }

    std::string InferType(std::size_t id) const
    {
        if (id >= m_storage->values.size())
            return "any";
        const auto& node = m_storage->values[id];
        if (!node.inferredType.empty())
            return node.inferredType;
        switch (node.kind)
        {
        case ValueKind::Null:
            return "null";
        case ValueKind::Boolean:
            return "bool";
        case ValueKind::String:
            return "string";
        case ValueKind::Number:
            return "number";
        case ValueKind::Array:
            return InferArrayType(node.children);
        case ValueKind::Object:
            if (!node.structName.empty())
                return node.structName;
            return InferMapType(node.entries, node.pendingTypeEntry);
        }
        return "any";
    }

    std::string InferArrayType(const std::vector<std::size_t>& children) const
    {
        if (children.empty())
            return "array<any>";
        std::string memberType;
        for (const std::size_t child : children)
        {
            const std::string current = InferType(child);
            if (memberType.empty())
                memberType = current;
            else if (memberType != current)
                return "array<any>";
        }
        return "array<" + memberType + ">";
    }

    bool IsMixedArray(const std::vector<std::size_t>& children) const
    {
        if (children.size() < 2)
            return false;
        const std::string first = InferType(children.front());
        for (std::size_t index = 1; index < children.size(); ++index)
            if (InferType(children[index]) != first)
                return true;
        return false;
    }

    std::string
    InferMapType(const std::vector<std::pair<std::string, std::size_t>>& entries, bool pendingTypeEntry) const
    {
        const std::size_t begin = pendingTypeEntry && !entries.empty() ? 1U : 0U;
        if (entries.size() == begin)
            return "map<any>";
        std::string valueType;
        for (std::size_t index = begin; index < entries.size(); ++index)
        {
            const std::string current = InferType(entries[index].second);
            if (valueType.empty())
                valueType = current;
            else if (valueType != current)
                return "map<any>";
        }
        return "map<" + valueType + ">";
    }

    bool IsMixedMap(const std::vector<std::pair<std::string, std::size_t>>& entries, bool pendingTypeEntry) const
    {
        const std::size_t begin = pendingTypeEntry && !entries.empty() ? 1U : 0U;
        if (entries.size() - begin < 2)
            return false;
        const std::string first = InferType(entries[begin].second);
        for (std::size_t index = begin + 1; index < entries.size(); ++index)
            if (InferType(entries[index].second) != first)
                return true;
        return false;
    }

    SourceSpan TypeMismatchSpan(std::size_t valueId) const
    {
        if (valueId >= m_storage->values.size())
            return {};
        const SourceSpan span = m_storage->values[valueId].span;
        if (m_storage->values[valueId].kind != ValueKind::String || span.offset >= m_storage->source.size()
            || m_storage->source[span.offset] != '"')
            return span;
        return SourceSpan{span.offset + 1, span.length > 0 ? span.length - 1 : 0, span.line, span.column + 1};
    }

    bool IsStringContentSpan(SourceSpan span) const
    {
        return span.offset > 0 && span.offset <= m_storage->source.size() && m_storage->source[span.offset - 1] == '"';
    }

    bool FailTypeMismatch(std::size_t valueId, std::string message)
    {
        return Fail(ErrorCode::TypeMismatch, std::move(message), TypeMismatchSpan(valueId));
    }

    void RepositionLastTypeMismatch(SourceSpan containerSpan)
    {
        if (m_errors.empty())
            return;
        auto& diagnostic = m_errors.back();
        if (diagnostic.code != ErrorCode::TypeMismatch || IsStringContentSpan(diagnostic.span))
            return;
        diagnostic.span = containerSpan;
    }

    bool Validate(
        std::size_t valueId, const StorageType& type, std::size_t depth, bool ignoreFirstEntry = false,
        std::string_view declaredName = {}
    )
    {
        if (valueId >= m_storage->values.size())
            return Fail(ErrorCode::TypeMismatch, "invalid value", type.span);
        if (!CheckBudget(
                BudgetResource::ValueDepth, depth, "maximum validation depth exceeded", m_storage->values[valueId].span
            ))
            return false;
        if (!ChargeValidationWork(m_storage->values[valueId].span))
            return false;
        if (type.isUnion)
            return ValidateUnion(valueId, type, depth, ignoreFirstEntry, declaredName);
        if (type.name == "optional")
        {
            if (type.arguments.size() != 1)
                return Fail(ErrorCode::InvalidOptional, "invalid optional type", type.span);
            return Validate(valueId, type.arguments.front(), depth + 1, ignoreFirstEntry, declaredName);
        }
        if (type.name == "array" || type.name == "map" || type.name == "tuple")
        {
            if (type.name != "tuple" && type.arguments.size() != 1)
                return Fail(ErrorCode::TypeMismatch, "invalid composite type", type.span);
            auto& value = m_storage->values[valueId];
            if (type.name == "array")
            {
                if (value.kind != ValueKind::Array)
                    return FailTypeMismatch(valueId, "value does not match type " + CanonicalType(type));
                if (value.children.empty() && type.arguments.front().name == "any")
                    return Fail(
                        ErrorCode::EmptyInference, "empty array requires a contextual array or tuple type", value.span
                    );
                if (value.origin == "const reference" && value.mixedCollection && type.arguments.front().name != "any")
                    return Fail(
                        ErrorCode::TypeMismatch, "mixed array cannot be narrowed to " + CanonicalType(type), value.span
                    );
                for (std::size_t index = 0; index < value.children.size(); ++index)
                {
                    const PathScope itemPath(m_budget, std::to_string(index));
                    if (!Validate(value.children[index], type.arguments.front(), depth + 1))
                    {
                        RepositionLastTypeMismatch(value.span);
                        return false;
                    }
                }
            }
            else if (type.name == "map")
            {
                if (value.kind != ValueKind::Object || !value.structName.empty())
                    return FailTypeMismatch(valueId, "value does not match type " + CanonicalType(type));
                const std::size_t begin = ignoreFirstEntry ? 1U : 0U;
                if (value.entries.size() == begin && type.arguments.front().name == "any")
                    return Fail(
                        ErrorCode::EmptyInference, "empty map requires a contextual map or struct type", value.span
                    );
                if (value.origin == "const reference" && value.mixedCollection && type.arguments.front().name != "any")
                    return Fail(
                        ErrorCode::TypeMismatch, "mixed map cannot be narrowed to " + CanonicalType(type), value.span
                    );
                for (std::size_t index = begin; index < value.entries.size(); ++index)
                {
                    const PathScope entryPath(m_budget, value.entries[index].first);
                    if (!Validate(value.entries[index].second, type.arguments.front(), depth + 1))
                    {
                        RepositionLastTypeMismatch(value.span);
                        return false;
                    }
                }
            }
            else
            {
                if (value.kind != ValueKind::Array || value.children.size() != type.arguments.size())
                    return FailTypeMismatch(valueId, "value does not match type " + CanonicalType(type));
                for (std::size_t index = 0; index < type.arguments.size(); ++index)
                {
                    const PathScope itemPath(m_budget, std::to_string(index));
                    if (!Validate(value.children[index], type.arguments[index], depth + 1))
                    {
                        RepositionLastTypeMismatch(value.span);
                        return false;
                    }
                }
            }
            value.declaredType = CanonicalType(type);
            value.inferredType = CanonicalType(type);
            return true;
        }
        if (IsBuiltin(type.name))
        {
            if (type.name == "any"
                && ((m_storage->values[valueId].kind == ValueKind::Array && m_storage->values[valueId].children.empty())
                    || (m_storage->values[valueId].kind == ValueKind::Object
                        && m_storage->values[valueId].structName.empty() && m_storage->values[valueId].entries.empty())
                ))
                return Fail(
                    ErrorCode::EmptyInference,
                    m_storage->values[valueId].kind == ValueKind::Array
                        ? "empty array requires a contextual array or tuple type"
                        : "empty map requires a contextual map or struct type",
                    m_storage->values[valueId].span
                );
            if (IsIntegerType(type.name) || type.name == "float32" || type.name == "float64")
            {
                const auto& node = m_storage->values[valueId];
                if (node.kind != ValueKind::Number)
                    return FailTypeMismatch(valueId, "value of category does not match " + type.name);
                const auto number = Number::Parse(node.text);
                if (!number || !NumericMatches(number.Value(), type.name))
                    return Fail(
                        ErrorCode::NumericRange, "number \"" + node.text + "\" is outside " + type.name + " range",
                        node.span
                    );
                auto& validated = m_storage->values[valueId];
                validated.canonicalZero = false;
                if (type.name == "float32")
                {
                    const auto floating = ConvertFloating<float>(number.Value());
                    validated.canonicalZero = floating && *floating == 0.0F;
                }
                else if (type.name == "float64")
                {
                    const auto floating = ConvertFloating<double>(number.Value());
                    validated.canonicalZero = floating && *floating == 0.0;
                }
            }
            else if (!MatchBuiltin(valueId, type.name))
            {
                return FailTypeMismatch(valueId, "value does not match type " + type.name);
            }
            auto& node = m_storage->values[valueId];
            node.declaredType = declaredName.empty() ? std::string{} : std::string(declaredName);
            node.inferredType = CanonicalType(type);
            return true;
        }
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return Fail(ErrorCode::UnknownType, "unknown type \"" + type.name + "\"", type.span);
        const auto& schema = m_storage->schemas[*schemaIndex];
        if (schema.kind == TypeKind::Alias)
        {
            if (!Validate(valueId, schema.type, depth + 1, ignoreFirstEntry, schema.name))
                return false;
            auto& node = m_storage->values[valueId];
            node.declaredType = std::string(declaredName.empty() ? schema.name : declaredName);
            node.inferredType = std::string(declaredName.empty() ? schema.name : declaredName);
            return true;
        }
        if (schema.kind == TypeKind::Union)
        {
            if (!ValidateUnion(valueId, schema.type, depth + 1, ignoreFirstEntry, schema.name))
                return false;
            auto& node = m_storage->values[valueId];
            node.declaredType = std::string(declaredName.empty() ? schema.name : declaredName);
            node.inferredType = std::string(declaredName.empty() ? schema.name : declaredName);
            return true;
        }
        if (schema.kind == TypeKind::Struct)
        {
            if (m_storage->values[valueId].kind != ValueKind::Object
                || m_storage->values[valueId].structName != schema.name)
                return FailTypeMismatch(valueId, "value does not match struct " + schema.name);
            auto& node = m_storage->values[valueId];
            node.declaredType = std::string(declaredName.empty() ? schema.name : declaredName);
            node.inferredType = std::string(declaredName.empty() ? schema.name : declaredName);
            return true;
        }
        if (schema.kind == TypeKind::Enum)
        {
            const std::string valueIdentity = ValueIdentity(valueId);
            const auto member = std::find_if(
                schema.enumMembers.begin(), schema.enumMembers.end(),
                [&](const Storage::EnumMember& candidate) { return ValueIdentity(candidate.value) == valueIdentity; }
            );
            if (member == schema.enumMembers.end())
                return Fail(
                    ErrorCode::TypeMismatch, "value is not a member of enum " + schema.name,
                    m_storage->values[valueId].span
                );
            auto& node = m_storage->values[valueId];
            node.enumName = schema.name;
            node.enumMember = member->name;
            node.declaredType = std::string(declaredName.empty() ? schema.name : declaredName);
            node.inferredType = std::string(declaredName.empty() ? schema.name : declaredName);
            return true;
        }
        return Fail(ErrorCode::TypeMismatch, "unsupported type " + type.name, m_storage->values[valueId].span);
    }

    bool ValidateUnion(
        std::size_t valueId, const StorageType& type, std::size_t depth, bool ignoreFirstEntry,
        std::string_view declaredName
    )
    {
        if (valueId >= m_storage->values.size())
            return false;
        auto& node = m_storage->values[valueId];
        if (type.requiresDiscriminator && node.kind == ValueKind::Object)
        {
            if (!node.structName.empty())
                return Fail(
                    ErrorCode::InvalidDiscriminator, "struct instantiations cannot carry object union metadata",
                    node.span
                );
            if (node.unionDiscriminator.empty() || node.pendingTypeEntry)
            {
                if (node.entries.empty() || node.entries.front().first != "$type" || node.entryKeySpans.empty()
                    || node.entryKeyQuoted.empty() || !node.entryKeyQuoted.front())
                    return Fail(
                        ErrorCode::InvalidDiscriminator, "object union requires a leading quoted $type discriminator",
                        node.span
                    );
                const std::size_t labelId = node.entries.front().second;
                if (labelId >= m_storage->values.size() || m_storage->values[labelId].kind != ValueKind::String
                    || m_storage->values[labelId].origin == "const reference")
                    return Fail(
                        ErrorCode::InvalidDiscriminator, "object union discriminator value must be a string literal",
                        node.entryKeySpans.front()
                    );
                const std::string label = m_storage->values[labelId].text;
                if (label.empty())
                    return Fail(
                        ErrorCode::InvalidDiscriminator, "object union discriminator label must not be empty", node.span
                    );
                const auto found = std::find(type.discriminatorLabels.begin(), type.discriminatorLabels.end(), label);
                if (found == type.discriminatorLabels.end())
                    return Fail(
                        ErrorCode::UnknownDiscriminator, "unknown object union discriminator: " + label, node.span
                    );
                const std::size_t branchIndex = static_cast<std::size_t>(found - type.discriminatorLabels.begin());
                const SourceSpan discriminatorSpan = node.entryKeySpans.front();
                if (!ChargeUnionWork(node.span))
                    return false;
                if (!Match(valueId, type.discriminatorBranches[branchIndex], depth + 1, true))
                {
                    if (!m_errors.empty() || m_matchAmbiguous)
                        return false;
                    return Fail(
                        ErrorCode::DiscriminatorMismatch, "object does not match discriminator branch: " + label,
                        node.span
                    );
                }
                if (!Validate(valueId, type.discriminatorBranches[branchIndex], depth + 1, true, label))
                    return false;
                node.entries.erase(node.entries.begin());
                if (!node.entryKeySpans.empty())
                    node.entryKeySpans.erase(node.entryKeySpans.begin());
                if (!node.entryKeyQuoted.empty())
                    node.entryKeyQuoted.erase(node.entryKeyQuoted.begin());
                if (!node.entryExtra.empty())
                    node.entryExtra.erase(node.entryExtra.begin());
                node.pendingTypeEntry = false;
                node.unionDiscriminator = label;
                node.unionDiscriminatorSpan = discriminatorSpan;
                if (type.discriminatorBranches.size() > branchIndex)
                    node.unionPath = type.discriminatorPaths[branchIndex];
                node.unionBranch = BranchIdentity(type.discriminatorBranches[branchIndex]);
                const std::string typeName = declaredName.empty() ? CanonicalType(type) : std::string(declaredName);
                node.inferredType = typeName;
                node.declaredType = typeName;
                return true;
            }
            const auto found
                = std::find(type.discriminatorLabels.begin(), type.discriminatorLabels.end(), node.unionDiscriminator);
            if (found == type.discriminatorLabels.end())
                return Fail(
                    ErrorCode::UnknownDiscriminator, "unknown object union discriminator: " + node.unionDiscriminator,
                    node.span
                );
            const std::size_t branchIndex = static_cast<std::size_t>(found - type.discriminatorLabels.begin());
            if (!ChargeUnionWork(node.span))
                return false;
            if (!Match(valueId, type.discriminatorBranches[branchIndex], depth + 1, ignoreFirstEntry))
            {
                if (!m_errors.empty() || m_matchAmbiguous)
                    return false;
                return Fail(
                    ErrorCode::DiscriminatorMismatch,
                    "object does not match discriminator branch: " + node.unionDiscriminator, node.span
                );
            }
            if (!Validate(
                    valueId, type.discriminatorBranches[branchIndex], depth + 1, ignoreFirstEntry,
                    node.unionDiscriminator
                ))
                return false;
            if (branchIndex < type.discriminatorPaths.size())
                node.unionPath = type.discriminatorPaths[branchIndex];
            node.unionBranch = BranchIdentity(type.discriminatorBranches[branchIndex]);
            if (!declaredName.empty())
                node.declaredType = std::string(declaredName);
            return true;
        }

        std::size_t matches = 0;
        std::size_t selected = 0;
        bool nestedAmbiguous = false;
        for (std::size_t index = 0; index < type.arguments.size(); ++index)
        {
            if (!ChargeUnionWork(node.span))
                return false;
            m_matchAmbiguous = false;
            const bool matched = Match(valueId, type.arguments[index], depth + 1, ignoreFirstEntry);
            if (!m_errors.empty())
                return false;
            if (m_matchAmbiguous)
            {
                nestedAmbiguous = true;
                continue;
            }
            if (matched)
            {
                ++matches;
                selected = index;
            }
        }
        if (nestedAmbiguous || matches > 1)
            return Fail(
                ErrorCode::AmbiguousType,
                "value matches multiple branches of "
                    + std::string(declaredName.empty() ? CanonicalType(type) : declaredName),
                node.span
            );
        if (matches == 0)
            return Fail(
                ErrorCode::TypeMismatch,
                "value does not match exactly one branch of "
                    + std::string(declaredName.empty() ? CanonicalType(type) : declaredName),
                node.span
            );
        if (!Validate(valueId, type.arguments[selected], depth + 1, ignoreFirstEntry))
            return false;
        auto& validated = m_storage->values[valueId];
        validated.unionBranch = CanonicalType(type.arguments[selected]);
        validated.unionPath = {validated.unionBranch};
        const std::string typeName = declaredName.empty() ? CanonicalType(type) : std::string(declaredName);
        validated.declaredType = typeName;
        validated.inferredType = typeName;
        return true;
    }

    bool ChargeUnionWork(SourceSpan span)
    {
        return ChargeBudget(BudgetResource::UnionWork, 1, "maximum union validation work exceeded", span);
    }

    bool ChargeValidationWork(SourceSpan span)
    {
        return ChargeBudget(BudgetResource::ValidationWork, 1, "maximum type validation work exceeded", span);
    }

    bool Match(std::size_t valueId, const StorageType& type, std::size_t depth, bool ignoreFirstEntry = false)
    {
        if (!m_errors.empty() || valueId >= m_storage->values.size())
            return false;
        if (!CheckBudget(
                BudgetResource::ValueDepth, depth, "maximum validation depth exceeded", m_storage->values[valueId].span
            ))
            return false;
        if (!ChargeValidationWork(m_storage->values[valueId].span))
            return false;
        const auto& value = m_storage->values[valueId];
        if (type.isUnion)
            return MatchUnion(valueId, type, depth, ignoreFirstEntry);
        if (type.name == "optional")
            return type.arguments.size() == 1 && Match(valueId, type.arguments.front(), depth + 1, ignoreFirstEntry);
        if (IsBuiltin(type.name))
        {
            if (type.name == "any")
            {
                if (value.kind == ValueKind::Array)
                    return !value.children.empty();
                if (value.kind == ValueKind::Object)
                    return !value.entries.empty() || !value.structName.empty();
                return true;
            }
            if (IsIntegerType(type.name) || type.name == "float32" || type.name == "float64")
            {
                if (value.kind != ValueKind::Number)
                    return false;
                const auto number = Number::Parse(value.text);
                return number && NumericMatches(number.Value(), type.name);
            }
            if (type.name == "null")
                return value.kind == ValueKind::Null;
            if (type.name == "bool")
                return value.kind == ValueKind::Boolean;
            if (type.name == "string")
                return value.kind == ValueKind::String;
            if (type.name == "number")
                return value.kind == ValueKind::Number;
        }
        if (type.name == "array")
        {
            if (value.kind != ValueKind::Array || type.arguments.size() != 1)
                return false;
            if (value.children.empty() && type.arguments.front().name == "any")
                return false;
            if (value.mixedCollection && type.arguments.front().name != "any")
                return false;
            return std::all_of(
                value.children.begin(), value.children.end(),
                [&](std::size_t child) { return Match(child, type.arguments.front(), depth + 1); }
            );
        }
        if (type.name == "map")
        {
            if (value.kind != ValueKind::Object || !value.structName.empty() || type.arguments.size() != 1)
                return false;
            const std::size_t begin = ignoreFirstEntry ? 1U : 0U;
            if (value.entries.size() == begin && type.arguments.front().name == "any")
                return false;
            if (value.mixedCollection && type.arguments.front().name != "any")
                return false;
            for (std::size_t index = begin; index < value.entries.size(); ++index)
                if (!Match(value.entries[index].second, type.arguments.front(), depth + 1))
                    return false;
            return true;
        }
        if (type.name == "tuple")
        {
            if (value.kind != ValueKind::Array || value.children.size() != type.arguments.size())
                return false;
            for (std::size_t index = 0; index < type.arguments.size(); ++index)
                if (!Match(value.children[index], type.arguments[index], depth + 1))
                    return false;
            return true;
        }
        const auto schemaIndex = FindSchema(type.name);
        if (!schemaIndex)
            return false;
        const auto& schema = m_storage->schemas[*schemaIndex];
        if (schema.kind == TypeKind::Alias)
            return Match(valueId, schema.type, depth + 1, ignoreFirstEntry);
        if (schema.kind == TypeKind::Union)
            return MatchUnion(valueId, schema.type, depth + 1, ignoreFirstEntry);
        if (schema.kind == TypeKind::Struct)
            return value.kind == ValueKind::Object && value.structName == schema.name;
        if (schema.kind == TypeKind::Enum)
        {
            const std::string identity = ValueIdentity(valueId);
            return std::any_of(
                schema.enumMembers.begin(), schema.enumMembers.end(),
                [&](const Storage::EnumMember& member) { return ValueIdentity(member.value) == identity; }
            );
        }
        return false;
    }

    bool MatchUnion(std::size_t valueId, const StorageType& type, std::size_t depth, bool ignoreFirstEntry)
    {
        if (valueId >= m_storage->values.size())
            return false;
        const auto& value = m_storage->values[valueId];
        if (type.requiresDiscriminator && value.kind == ValueKind::Object)
        {
            if (!value.structName.empty())
                return false;
            std::string label;
            bool skipMetadata = ignoreFirstEntry;
            if (!value.unionDiscriminator.empty() && !value.pendingTypeEntry)
                label = value.unionDiscriminator;
            else if (value.pendingTypeEntry && !value.entries.empty() && value.entryKeyQuoted.front()
                     && value.entries.front().first == "$type")
            {
                const std::size_t valueIdForLabel = value.entries.front().second;
                if (valueIdForLabel >= m_storage->values.size())
                    return false;
                const auto& labelNode = m_storage->values[valueIdForLabel];
                if (labelNode.kind != ValueKind::String || labelNode.origin == "const reference")
                    return false;
                label = labelNode.text;
                skipMetadata = true;
            }
            else
                return false;
            const auto found = std::find(type.discriminatorLabels.begin(), type.discriminatorLabels.end(), label);
            if (found == type.discriminatorLabels.end())
                return false;
            const std::size_t branchIndex = static_cast<std::size_t>(found - type.discriminatorLabels.begin());
            if (!ChargeUnionWork(value.span))
                return false;
            const bool matches = Match(valueId, type.discriminatorBranches[branchIndex], depth + 1, skipMetadata);
            if (m_matchAmbiguous)
                return false;
            return matches;
        }
        std::size_t matches = 0;
        bool nestedAmbiguous = false;
        for (const auto& branch : type.arguments)
        {
            if (!ChargeUnionWork(value.span))
                return false;
            m_matchAmbiguous = false;
            const bool branchMatches = Match(valueId, branch, depth + 1, ignoreFirstEntry);
            if (!m_errors.empty())
                return false;
            if (m_matchAmbiguous)
            {
                nestedAmbiguous = true;
                continue;
            }
            if (branchMatches)
                ++matches;
        }
        if (nestedAmbiguous || matches > 1)
        {
            m_matchAmbiguous = true;
            return false;
        }
        return matches == 1;
    }

    bool MatchBuiltin(std::size_t valueId, std::string_view name)
    {
        const auto& value = m_storage->values[valueId];
        if (name == "any")
        {
            if (value.kind == ValueKind::Array)
                return !value.children.empty();
            if (value.kind == ValueKind::Object)
                return !value.entries.empty() || !value.structName.empty();
            return true;
        }
        if (name == "null")
            return value.kind == ValueKind::Null;
        if (name == "bool")
            return value.kind == ValueKind::Boolean;
        if (name == "string")
            return value.kind == ValueKind::String;
        if (name == "number")
            return value.kind == ValueKind::Number;
        return false;
    }

    bool NumericMatches(const Number& number, std::string_view type) const
    {
        if (IsIntegerType(type))
        {
            if (!number.IsIntegral())
                return false;
            if (type.starts_with("uint"))
            {
                const auto value = number.Uint64();
                if (!value)
                    return false;
                const unsigned bits = type.ends_with("64")   ? 64U
                                      : type.ends_with("32") ? 32U
                                      : type.ends_with("16") ? 16U
                                                             : 8U;
                if (bits == 64)
                    return true;
                return value.Value() < (std::uint64_t{1} << bits);
            }
            const auto value = number.Int64();
            if (!value)
                return false;
            const unsigned bits = type.ends_with("64")   ? 64U
                                  : type.ends_with("32") ? 32U
                                  : type.ends_with("16") ? 16U
                                                         : 8U;
            if (bits == 64)
                return true;
            const std::int64_t bound = std::int64_t{1} << (bits - 1U);
            return value.Value() >= -bound && value.Value() < bound;
        }
        if (type == "float32")
            return ConvertFloating<float>(number).has_value();
        if (type == "float64")
            return ConvertFloating<double>(number).has_value();
        return false;
    }

    std::string ValueIdentity(std::size_t valueId) const
    {
        if (valueId >= m_storage->values.size())
            return {};
        const auto& node = m_storage->values[valueId];
        if (node.kind == ValueKind::Number)
            return "n:" + NormalizedNumber(node.text);
        if (node.kind == ValueKind::String)
            return "s:" + node.text;
        if (node.kind == ValueKind::Boolean)
            return node.boolean ? "b:true" : "b:false";
        if (node.kind == ValueKind::Null)
            return "null";
        return CanonicalValue(m_storage, valueId);
    }

    bool m_defaultSeen = false;
    bool m_matchAmbiguous = false;
    mutable bool m_typeGraphDepthExceeded = false;
    std::size_t m_currentStructSchema = std::numeric_limits<std::size_t>::max();
    std::string m_currentStruct;
    const AstDeclaration* m_currentStructDeclaration = nullptr;
    std::vector<unsigned char> m_currentFieldDefaultStates;
    std::string m_directReference;
    SourceSpan m_directReferenceSpan;
    const Limits& m_limits;
    CheckedBudget& m_budget;
    std::shared_ptr<Storage> m_storage;
    lexer::Source m_source;
    std::vector<Diagnostic> m_errors;
    std::unordered_map<std::string, std::size_t> m_schemaByName;
    std::unordered_map<std::string, std::size_t> m_constantByName;
    std::unordered_map<std::string, SourceSpan> m_nameSpans;
};

} // namespace

ResolveResult Resolve(const std::vector<ast::Declaration>& declarations, std::string_view source, CheckedBudget& budget)
{
    return SemanticResolver(source, budget).Run(declarations);
}

} // namespace tlps::detail::resolver
