#include "tlps/document.hpp"

#include "tlps/detail/budget.hpp"
#include "tlps/encode.hpp"
#include "internal/storage.hpp"
#include "internal/syntax.hpp"
#include "resolver/resolver.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <ios>
#include <istream>
#include <new>
#include <ostream>
#include <string>
#include <utility>

namespace tlps
{
namespace
{

Diagnostic MakeError(ErrorCode code, std::string message, SourceSpan span = {})
{
    return Diagnostic{code, span, std::move(message), {}};
}

bool IsReservedWord(std::string_view word)
{
    static constexpr std::string_view words[] = {"const", "struct", "type", "enum", "default", "true", "false", "null"};
    return std::find(std::begin(words), std::end(words), word) != std::end(words);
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
    if (key.empty() || IsReservedWord(key))
        return false;
    const auto isStart
        = [](char value) { return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || value == '_'; };
    if (!isStart(key.front()))
        return false;
    return std::all_of(
        key.begin() + 1, key.end(), [&](char value) { return isStart(value) || (value >= '0' && value <= '9'); }
    );
}

std::string CanonicalValue(const std::shared_ptr<const detail::Storage>& storage, std::size_t id)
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
        return value.text;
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
            result += IsBareKey(entry.first) ? entry.first : CanonicalString(entry.first, true);
            result += value.structName.empty() ? ": " : " = ";
            result += CanonicalValue(storage, entry.second);
            ++emitted;
        }
        return result + "}";
    }
    }
    return {};
}

std::string CanonicalType(const detail::Storage::TypeExpr& type)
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

const detail::Storage::Schema*
ResolveUnionSchema(const std::shared_ptr<const detail::Storage>& storage, std::size_t index)
{
    if (!storage || index >= storage->schemas.size())
        return nullptr;
    std::size_t current = index;
    for (std::size_t depth = 0; depth <= storage->schemas.size(); ++depth)
    {
        const auto& schema = storage->schemas[current];
        if (schema.kind == TypeKind::Union)
            return &schema;
        if (schema.kind != TypeKind::Alias)
            return nullptr;
        const auto found = std::find_if(
            storage->schemas.begin(), storage->schemas.end(),
            [&](const auto& candidate) { return candidate.name == schema.type.name; }
        );
        if (found == storage->schemas.end())
            return nullptr;
        current = static_cast<std::size_t>(found - storage->schemas.begin());
    }
    return nullptr;
}

bool AppendText(
    std::string& output, std::string_view text, detail::CheckedBudget& budget, Diagnostic& error, SourceSpan span = {}
)
{
    return budget.AppendOutput(output, text, span, error);
}

bool AppendCanonicalString(
    std::string& output, std::string_view value, bool escapeControlsAsHex, detail::CheckedBudget& budget,
    Diagnostic& error
)
{
    if (!AppendText(output, "\"", budget, error))
        return false;
    static constexpr char hex[] = "0123456789ABCDEF";
    for (const char character : value)
    {
        std::string_view escaped;
        switch (character)
        {
        case '"':
            escaped = "\\\"";
            break;
        case '\\':
            escaped = "\\\\";
            break;
        case '\n':
            escaped = "\\n";
            break;
        case '\r':
            escaped = "\\r";
            break;
        case '\t':
            escaped = "\\t";
            break;
        case '\b':
            escaped = "\\b";
            break;
        case '\f':
            escaped = "\\f";
            break;
        default:
            if (static_cast<unsigned char>(character) < 0x20U)
            {
                const auto byte = static_cast<unsigned char>(character);
                const std::string encoded = std::string(escapeControlsAsHex ? "\\x" : "\\u00")
                                            + hex[(byte >> 4U) & 0x0fU] + hex[byte & 0x0fU];
                if (!AppendText(output, encoded, budget, error))
                    return false;
                continue;
            }
            if (!AppendText(output, std::string_view(&character, 1), budget, error))
                return false;
            continue;
        }
        if (!AppendText(output, escaped, budget, error))
            return false;
    }
    return AppendText(output, "\"", budget, error);
}

bool AppendCanonicalValue(
    const std::shared_ptr<const detail::Storage>& storage, std::size_t id, std::string& output,
    detail::CheckedBudget& budget, Diagnostic& error
)
{
    if (!storage || id >= storage->values.size())
        return true;
    const auto& value = storage->values[id];
    switch (value.kind)
    {
    case ValueKind::Null:
        return AppendText(output, "null", budget, error);
    case ValueKind::Boolean:
        return AppendText(output, value.boolean ? "true" : "false", budget, error);
    case ValueKind::String:
        return AppendCanonicalString(output, value.text, false, budget, error);
    case ValueKind::Number:
        return AppendText(output, value.canonicalZero ? "0" : value.text, budget, error);
    case ValueKind::Array:
        if (!AppendText(output, "[", budget, error))
            return false;
        for (std::size_t index = 0; index < value.children.size(); ++index)
        {
            if ((index != 0 && !AppendText(output, ", ", budget, error))
                || !AppendCanonicalValue(storage, value.children[index], output, budget, error))
                return false;
        }
        return AppendText(output, "]", budget, error);
    case ValueKind::Object:
        if (!AppendText(
                output, value.structName.empty() ? "{" : value.structName + (value.forced ? "!{" : "{"), budget, error
            ))
            return false;
        {
            std::size_t emitted = 0;
            if (value.structName.empty() && !value.unionDiscriminator.empty())
            {
                if (!AppendCanonicalString(output, "$type", false, budget, error)
                    || !AppendText(output, ": ", budget, error)
                    || !AppendCanonicalString(output, value.unionDiscriminator, false, budget, error))
                    return false;
                emitted = 1;
            }
            for (const auto& entry : value.entries)
            {
                if ((emitted != 0 && !AppendText(output, ", ", budget, error))
                    || (IsBareKey(entry.first) ? !AppendText(output, entry.first, budget, error)
                                               : !AppendCanonicalString(output, entry.first, true, budget, error))
                    || !AppendText(output, value.structName.empty() ? ": " : " = ", budget, error)
                    || !AppendCanonicalValue(storage, entry.second, output, budget, error))
                    return false;
                ++emitted;
            }
        }
        return AppendText(output, "}", budget, error);
    }
    return true;
}

bool AppendCanonicalType(
    const detail::Storage::TypeExpr& type, std::string& output, detail::CheckedBudget& budget, Diagnostic& error
)
{
    if (type.isUnion)
    {
        for (std::size_t index = 0; index < type.arguments.size(); ++index)
            if ((index != 0 && !AppendText(output, " | ", budget, error))
                || !AppendCanonicalType(type.arguments[index], output, budget, error))
                return false;
        return true;
    }
    if (!AppendText(output, type.name, budget, error))
        return false;
    if (type.arguments.empty())
        return true;
    if (!AppendText(output, "<", budget, error))
        return false;
    for (std::size_t index = 0; index < type.arguments.size(); ++index)
        if ((index != 0 && !AppendText(output, ", ", budget, error))
            || !AppendCanonicalType(type.arguments[index], output, budget, error))
            return false;
    return AppendText(output, ">", budget, error);
}

bool AppendCanonicalSchema(
    const std::shared_ptr<const detail::Storage>& storage, const detail::Storage::Schema& schema, std::string& output,
    detail::CheckedBudget& budget, Diagnostic& error
)
{
    if (schema.kind == TypeKind::Enum)
    {
        if (!AppendText(output, "enum " + schema.name + ": " + schema.enumUnderlying + " {\n", budget, error))
            return false;
        for (const auto& member : schema.enumMembers)
            if (!AppendText(output, "    " + member.name + " = ", budget, error)
                || !AppendCanonicalValue(storage, member.value, output, budget, error)
                || !AppendText(output, ";\n", budget, error))
                return false;
        return AppendText(output, "};\n", budget, error);
    }
    if (schema.kind == TypeKind::Struct)
    {
        if (!AppendText(output, "struct " + schema.name + " {\n", budget, error))
            return false;
        for (const auto& field : schema.fields)
        {
            if (!AppendText(output, "    " + field.name, budget, error)
                || (field.hasType
                    && (!AppendText(output, ": ", budget, error)
                        || !AppendCanonicalType(field.type, output, budget, error)))
                || (field.hasDefault
                    && (!AppendText(output, " = ", budget, error)
                        || !AppendCanonicalValue(storage, field.defaultValue, output, budget, error)))
                || !AppendText(output, ";\n", budget, error))
                return false;
        }
        return AppendText(output, "};\n", budget, error);
    }
    return AppendText(output, "type " + schema.name + " = ", budget, error)
           && AppendCanonicalType(schema.type, output, budget, error) && AppendText(output, ";\n", budget, error);
}

bool AppendCanonicalDeclaration(
    const std::shared_ptr<const detail::Storage>& storage, const DeclarationInfo& declaration, std::string& output,
    detail::CheckedBudget& budget, Diagnostic& error, std::size_t& schemaIndex, std::size_t& constantIndex
)
{
    switch (declaration.kind)
    {
    case DeclarationKind::Struct:
    case DeclarationKind::Type:
    case DeclarationKind::Enum:
    {
        if (schemaIndex >= storage->schemas.size())
            return true;
        return AppendCanonicalSchema(storage, storage->schemas[schemaIndex++], output, budget, error);
    }
    case DeclarationKind::Constant:
    {
        if (constantIndex >= storage->constants.size())
            return true;
        const auto& constant = storage->constants[constantIndex];
        const std::size_t index = constantIndex++;
        if (!AppendText(output, "const " + declaration.name, budget, error))
            return false;
        if (index < storage->constantDeclaredTypes.size() && !storage->constantDeclaredTypes[index].empty()
            && !AppendText(output, ": " + storage->constantDeclaredTypes[index], budget, error))
            return false;
        if (!AppendText(output, " = ", budget, error))
            return false;
        if (index < storage->constantReferences.size() && !storage->constantReferences[index].empty())
        {
            if (!AppendText(output, storage->constantReferences[index], budget, error))
                return false;
        }
        else if (!AppendCanonicalValue(storage, constant.second, output, budget, error))
            return false;
        return AppendText(output, ";\n", budget, error);
    }
    case DeclarationKind::Default:
        return AppendText(output, "default " + declaration.name + ";\n", budget, error);
    }
    return true;
}

} // namespace

Document::Document(std::shared_ptr<const detail::Storage> storage) : m_storage(std::move(storage))
{
}

std::vector<std::string_view> Document::Names() const
{
    std::vector<std::string_view> names;
    if (m_storage)
    {
        names.reserve(m_storage->constants.size());
        for (const auto& entry : m_storage->constants)
            names.push_back(entry.first);
    }
    return names;
}

std::vector<DeclarationInfo> Document::Declarations() const
{
    if (!m_storage)
        return {};
    return m_storage->declarations;
}

std::vector<SchemaView> Document::Schemas() const
{
    std::vector<SchemaView> schemas;
    if (m_storage)
    {
        schemas.reserve(m_storage->schemas.size());
        for (std::size_t index = 0; index < m_storage->schemas.size(); ++index)
            schemas.emplace_back(SchemaView(m_storage, index));
    }
    return schemas;
}

std::optional<SchemaView> Document::FindSchema(std::string_view name) const
{
    if (!m_storage)
        return std::nullopt;
    for (std::size_t index = 0; index < m_storage->schemas.size(); ++index)
        if (m_storage->schemas[index].name == name)
            return SchemaView(m_storage, index);
    return std::nullopt;
}

std::optional<ValueView> Document::FindValue(std::string_view name) const
{
    if (!m_storage)
        return std::nullopt;
    const auto found = std::find_if(
        m_storage->constants.begin(), m_storage->constants.end(), [&](const auto& entry) { return entry.first == name; }
    );
    if (found == m_storage->constants.end())
        return std::nullopt;
    const auto index = static_cast<std::size_t>(found - m_storage->constants.begin());
    return ValueView(m_storage, found->second, index);
}

std::optional<ValueView> Document::DefaultValue() const
{
    if (!m_storage || !m_storage->defaultName)
        return std::nullopt;
    return FindValue(*m_storage->defaultName);
}

std::optional<std::string_view> Document::DefaultName() const noexcept
{
    if (!m_storage || !m_storage->defaultName)
        return std::nullopt;
    return *m_storage->defaultName;
}

std::string_view Document::Source() const noexcept
{
    return m_storage ? std::string_view(m_storage->source) : std::string_view{};
}

Result<std::string, Diagnostic> Document::Canonical() const
{
    if (!m_storage)
        return Result<std::string, Diagnostic>::Success({});
    detail::CheckedBudget budget(m_storage->limits);
    std::string result;
    Diagnostic error;
    std::size_t schemaIndex = 0;
    std::size_t constantIndex = 0;
    for (const auto& declaration : m_storage->declarations)
    {
        if (!AppendCanonicalDeclaration(m_storage, declaration, result, budget, error, schemaIndex, constantIndex))
            return Result<std::string, Diagnostic>::Failure(std::move(error));
    }
    return Result<std::string, Diagnostic>::Success(std::move(result));
}

Result<Document, std::vector<Diagnostic>> Parse(std::string_view source, ParseOptions options)
{
    detail::CheckedBudget budget(options.limits);
    auto syntax = detail::BuildSyntaxPipeline(source, budget);
    if (syntax.error)
        return Result<Document, std::vector<Diagnostic>>::Failure({std::move(*syntax.error)});
    if (!syntax.diagnostics.empty())
        return Result<Document, std::vector<Diagnostic>>::Failure(std::move(syntax.diagnostics));

    auto resolved = detail::resolver::Resolve(syntax.ast, source, budget);
    if (!resolved.diagnostics.empty())
        return Result<Document, std::vector<Diagnostic>>::Failure(std::move(resolved.diagnostics));
    return Result<Document, std::vector<Diagnostic>>::Success(Document(std::move(resolved.storage)));
}

Result<Document, std::vector<Diagnostic>> Parse(std::istream& input, ParseOptions options)
{
    detail::CheckedBudget budget(options.limits);
    const std::size_t maximum = budget.limits.maxInputBytes;
    std::array<char, 8192> buffer{};
    std::string source;
    while (true)
    {
        const std::size_t remaining = maximum - source.size();
        const std::size_t request = remaining < buffer.size() ? remaining + 1 : buffer.size();
        try
        {
            input.read(buffer.data(), static_cast<std::streamsize>(request));
        }
        catch (const std::bad_alloc&)
        {
            throw;
        }
        catch (...)
        {
            if (!input.eof() || input.bad())
                return Result<Document, std::vector<Diagnostic>>::Failure(
                    {MakeError(ErrorCode::StreamError, "input stream failed")}
                );
        }

        const std::streamsize count = input.gcount();
        if (count < 0)
            return Result<Document, std::vector<Diagnostic>>::Failure(
                {MakeError(ErrorCode::StreamError, "input stream failed")}
            );
        const std::size_t read = static_cast<std::size_t>(count);
        if (read > remaining)
            return Result<Document, std::vector<Diagnostic>>::Failure(
                {MakeError(ErrorCode::InputLimit, "maximum input size exceeded")}
            );
        source.append(buffer.data(), read);

        if (input.bad())
            return Result<Document, std::vector<Diagnostic>>::Failure(
                {MakeError(ErrorCode::StreamError, "input stream failed")}
            );
        if (input.eof())
            break;
        if (input.fail() || read == 0)
            return Result<Document, std::vector<Diagnostic>>::Failure(
                {MakeError(ErrorCode::StreamError, "input stream failed")}
            );
    }
    return Parse(source, std::move(options));
}

Result<void, Diagnostic> WriteCanonical(const Document& document, std::ostream& output)
{
    const auto canonical = document.Canonical();
    if (!canonical)
        return Result<void, Diagnostic>::Failure(canonical.Error());
    try
    {
        const auto& bytes = canonical.Value();
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!output)
            return Result<void, Diagnostic>::Failure(MakeError(ErrorCode::StreamError, "canonical output stream failed")
            );
    }
    catch (const std::ios_base::failure&)
    {
        return Result<void, Diagnostic>::Failure(MakeError(ErrorCode::StreamError, "canonical output stream failed"));
    }
    catch (...)
    {
        return Result<void, Diagnostic>::Failure(MakeError(ErrorCode::StreamError, "canonical output stream failed"));
    }
    return Result<void, Diagnostic>::Success(nullptr);
}

ValueView::ValueView(
    std::shared_ptr<const detail::Storage> storage, std::size_t id, std::optional<std::size_t> constantIndex, bool extra
)
    : m_storage(std::move(storage)), m_id(id), m_constantIndex(constantIndex), m_extra(extra)
{
}

ValueKind ValueView::Kind() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return ValueKind::Null;
    return m_storage->values[m_id].kind;
}

Result<bool, Diagnostic> ValueView::AsBool() const
{
    if (Kind() != ValueKind::Boolean)
        return Result<bool, Diagnostic>::Failure(MakeError(ErrorCode::InvalidAccess, "value is not boolean"));
    return Result<bool, Diagnostic>::Success(m_storage->values[m_id].boolean);
}

Result<std::string_view, Diagnostic> ValueView::AsString() const
{
    if (Kind() != ValueKind::String)
        return Result<std::string_view, Diagnostic>::Failure(
            MakeError(ErrorCode::InvalidAccess, "value is not a string")
        );
    return Result<std::string_view, Diagnostic>::Success(m_storage->values[m_id].text);
}

Result<Number, Diagnostic> ValueView::AsNumber() const
{
    if (Kind() != ValueKind::Number)
        return Result<Number, Diagnostic>::Failure(MakeError(ErrorCode::InvalidAccess, "value is not a number"));
    return Number::Parse(m_storage->values[m_id].text);
}

std::size_t ValueView::Size() const noexcept
{
    if (Kind() == ValueKind::Array)
        return m_storage->values[m_id].children.size();
    if (Kind() == ValueKind::Object)
        return m_storage->values[m_id].entries.size();
    return 0;
}

std::string_view ValueView::StructName() const noexcept
{
    return m_storage && m_id < m_storage->values.size() ? std::string_view(m_storage->values[m_id].structName)
                                                        : std::string_view{};
}

bool ValueView::IsForcedInstantiation() const noexcept
{
    return m_storage && m_id < m_storage->values.size() && m_storage->values[m_id].forced;
}

bool ValueView::IsExtra() const noexcept
{
    return m_extra;
}

bool ValueView::IsFieldAbsent(std::string_view name) const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return false;
    const auto& absent = m_storage->values[m_id].absentFields;
    return std::find(absent.begin(), absent.end(), name) != absent.end();
}

std::vector<std::string_view> ValueView::AbsentFields() const
{
    std::vector<std::string_view> result;
    if (!m_storage || m_id >= m_storage->values.size())
        return result;
    const auto& absent = m_storage->values[m_id].absentFields;
    result.reserve(absent.size());
    for (const auto& name : absent)
        result.push_back(name);
    return result;
}

std::string_view ValueView::DeclaredType() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    if (m_constantIndex && *m_constantIndex < m_storage->constantDeclaredTypes.size()
        && !m_storage->constantDeclaredTypes[*m_constantIndex].empty())
        return m_storage->constantDeclaredTypes[*m_constantIndex];
    return m_storage->values[m_id].declaredType;
}

std::string_view ValueView::InferredType() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    return m_storage->values[m_id].inferredType;
}

std::string_view ValueView::EnumName() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    return m_storage->values[m_id].enumName;
}

std::string_view ValueView::EnumMember() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    return m_storage->values[m_id].enumMember;
}

std::string_view ValueView::UnionBranch() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    return m_storage->values[m_id].unionBranch;
}

std::vector<std::string_view> ValueView::UnionPath() const
{
    std::vector<std::string_view> result;
    if (!m_storage || m_id >= m_storage->values.size())
        return result;
    const auto& path = m_storage->values[m_id].unionPath;
    result.reserve(path.size());
    for (const auto& branch : path)
        result.push_back(branch);
    return result;
}

std::string_view ValueView::UnionDiscriminator() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    return m_storage->values[m_id].unionDiscriminator;
}

SourceSpan ValueView::UnionDiscriminatorSpan() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    return m_storage->values[m_id].unionDiscriminatorSpan;
}

std::string_view ValueView::Origin() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    if (m_constantIndex && *m_constantIndex < m_storage->constantReferences.size()
        && !m_storage->constantReferences[*m_constantIndex].empty())
        return "const reference";
    return m_storage->values[m_id].origin;
}

std::string_view ValueView::Reference() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    if (m_constantIndex && *m_constantIndex < m_storage->constantReferences.size())
        return m_storage->constantReferences[*m_constantIndex];
    return m_storage->values[m_id].reference;
}

std::vector<std::string_view> ValueView::Keys() const
{
    std::vector<std::string_view> result;
    if (Kind() != ValueKind::Object)
        return result;
    const auto& entries = m_storage->values[m_id].entries;
    result.reserve(entries.size());
    for (const auto& entry : entries)
        result.push_back(entry.first);
    return result;
}

Result<ValueView, Diagnostic> ValueView::At(std::size_t index) const
{
    if (Kind() != ValueKind::Array || index >= m_storage->values[m_id].children.size())
        return Result<ValueView, Diagnostic>::Failure(MakeError(ErrorCode::InvalidAccess, "array index is out of range")
        );
    return Result<ValueView, Diagnostic>::Success(ValueView(m_storage, m_storage->values[m_id].children[index]));
}

Result<std::pair<std::string_view, ValueView>, Diagnostic> ValueView::EntryAt(std::size_t index) const
{
    if (Kind() != ValueKind::Object || index >= m_storage->values[m_id].entries.size())
        return Result<std::pair<std::string_view, ValueView>, Diagnostic>::Failure(
            MakeError(ErrorCode::InvalidAccess, "object entry is out of range")
        );
    const auto& entry = m_storage->values[m_id].entries[index];
    const auto& node = m_storage->values[m_id];
    const bool extra = index < node.entryExtra.size() && node.entryExtra[index];
    return Result<std::pair<std::string_view, ValueView>, Diagnostic>::Success(
        {entry.first, ValueView(m_storage, entry.second, std::nullopt, extra)}
    );
}

std::optional<ValueView> ValueView::Find(std::string_view key) const
{
    if (Kind() != ValueKind::Object)
        return std::nullopt;
    const auto& entries = m_storage->values[m_id].entries;
    const auto found
        = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.first == key; });
    if (found == entries.end())
        return std::nullopt;
    const auto index = static_cast<std::size_t>(found - entries.begin());
    const auto& node = m_storage->values[m_id];
    const bool extra = index < node.entryExtra.size() && node.entryExtra[index];
    return ValueView(m_storage, found->second, std::nullopt, extra);
}

SourceSpan ValueView::Span() const noexcept
{
    if (!m_storage || m_id >= m_storage->values.size())
        return {};
    if (m_constantIndex && *m_constantIndex < m_storage->constantReferenceSpans.size()
        && !m_storage->constantReferences[*m_constantIndex].empty())
        return m_storage->constantReferenceSpans[*m_constantIndex];
    return m_storage->values[m_id].span;
}

SchemaView::SchemaView(std::shared_ptr<const detail::Storage> storage, std::size_t index)
    : m_storage(std::move(storage)), m_index(index)
{
}

std::string_view SchemaView::Name() const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size())
        return {};
    return m_storage->schemas[m_index].name;
}

TypeKind SchemaView::Kind() const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size())
        return TypeKind::Unknown;
    return m_storage->schemas[m_index].kind;
}

std::size_t SchemaView::FieldCount() const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size())
        return 0;
    return m_storage->schemas[m_index].fields.size();
}

std::string_view SchemaView::FieldName(std::size_t index) const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].fields.size())
        return {};
    return m_storage->schemas[m_index].fields[index].name;
}

std::string SchemaView::FieldType(std::size_t index) const
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].fields.size())
        return {};
    const auto& field = m_storage->schemas[m_index].fields[index];
    if (field.hasType)
        return CanonicalType(field.type);
    return field.hasEffectiveType ? CanonicalType(field.effectiveType) : std::string{};
}

bool SchemaView::FieldRequired(std::size_t index) const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].fields.size())
        return false;
    const auto& field = m_storage->schemas[m_index].fields[index];
    return field.hasType && !field.hasDefault && field.type.name != "optional";
}

bool SchemaView::FieldOptional(std::size_t index) const noexcept
{
    return m_storage && m_index < m_storage->schemas.size() && index < m_storage->schemas[m_index].fields.size()
           && m_storage->schemas[m_index].fields[index].hasType
           && m_storage->schemas[m_index].fields[index].type.name == "optional";
}

bool SchemaView::FieldHasDefault(std::size_t index) const noexcept
{
    return m_storage && m_index < m_storage->schemas.size() && index < m_storage->schemas[m_index].fields.size()
           && m_storage->schemas[m_index].fields[index].hasDefault;
}

std::optional<ValueView> SchemaView::FieldDefault(std::size_t index) const
{
    if (!FieldHasDefault(index))
        return std::nullopt;
    return ValueView(m_storage, m_storage->schemas[m_index].fields[index].defaultValue);
}

SourceSpan SchemaView::FieldSpan(std::size_t index) const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].fields.size())
        return {};
    return m_storage->schemas[m_index].fields[index].span;
}

std::string SchemaView::UnderlyingType() const
{
    if (!m_storage || m_index >= m_storage->schemas.size())
        return {};
    const auto& schema = m_storage->schemas[m_index];
    if (schema.kind == TypeKind::Enum)
        return schema.enumUnderlying;
    if (schema.kind == TypeKind::Alias || schema.kind == TypeKind::Union)
        return CanonicalType(schema.type);
    return {};
}

bool SchemaView::UnionRequiresDiscriminator() const noexcept
{
    const auto* schema = ResolveUnionSchema(m_storage, m_index);
    return schema && schema->requiresDiscriminator;
}

std::string_view SchemaView::DiscriminatorKey() const noexcept
{
    return UnionRequiresDiscriminator() ? std::string_view("$type") : std::string_view{};
}

std::size_t SchemaView::UnionBranchCount() const noexcept
{
    const auto* schema = ResolveUnionSchema(m_storage, m_index);
    if (!schema)
        return 0;
    return schema->requiresDiscriminator ? schema->discriminatorLabels.size() : schema->type.arguments.size();
}

std::string_view SchemaView::UnionBranchName(std::size_t index) const noexcept
{
    const auto* schema = ResolveUnionSchema(m_storage, m_index);
    if (!schema)
        return {};
    if (schema->requiresDiscriminator)
        return index < schema->discriminatorLabels.size() ? std::string_view(schema->discriminatorLabels[index])
                                                          : std::string_view{};
    return index < schema->type.arguments.size() ? std::string_view(schema->type.arguments[index].name)
                                                 : std::string_view{};
}

std::string SchemaView::UnionBranchType(std::size_t index) const
{
    const auto* schema = ResolveUnionSchema(m_storage, m_index);
    if (!schema)
        return {};
    if (schema->requiresDiscriminator)
        return index < schema->discriminatorBranches.size() ? CanonicalType(schema->discriminatorBranches[index])
                                                            : std::string{};
    return index < schema->type.arguments.size() ? CanonicalType(schema->type.arguments[index]) : std::string{};
}

SourceSpan SchemaView::UnionBranchSpan(std::size_t index) const noexcept
{
    const auto* schema = ResolveUnionSchema(m_storage, m_index);
    if (!schema)
        return {};
    if (schema->requiresDiscriminator)
        return index < schema->discriminatorBranches.size() ? schema->discriminatorBranches[index].span : SourceSpan{};
    return index < schema->type.arguments.size() ? schema->type.arguments[index].span : SourceSpan{};
}

std::vector<std::string_view> SchemaView::UnionBranchPath(std::size_t index) const
{
    std::vector<std::string_view> result;
    const auto* schema = ResolveUnionSchema(m_storage, m_index);
    if (!schema || !schema->requiresDiscriminator || index >= schema->discriminatorPaths.size())
        return result;
    const auto& path = schema->discriminatorPaths[index];
    result.reserve(path.size());
    for (const auto& name : path)
        result.push_back(name);
    return result;
}

std::size_t SchemaView::EnumMemberCount() const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size())
        return 0;
    return m_storage->schemas[m_index].enumMembers.size();
}

std::string_view SchemaView::EnumMemberName(std::size_t index) const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].enumMembers.size())
        return {};
    return m_storage->schemas[m_index].enumMembers[index].name;
}

std::string SchemaView::EnumMemberValue(std::size_t index) const
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].enumMembers.size())
        return {};
    return CanonicalValue(m_storage, m_storage->schemas[m_index].enumMembers[index].value);
}

SourceSpan SchemaView::EnumMemberSpan(std::size_t index) const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size() || index >= m_storage->schemas[m_index].enumMembers.size())
        return {};
    return m_storage->schemas[m_index].enumMembers[index].span;
}

SourceSpan SchemaView::Span() const noexcept
{
    if (!m_storage || m_index >= m_storage->schemas.size())
        return {};
    return m_storage->schemas[m_index].span;
}

} // namespace tlps
