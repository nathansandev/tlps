#include <tlps/document.hpp>

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace fs = std::filesystem;

namespace
{

struct Fixture
{
    std::string stem;
    fs::path source;
    fs::path values;
    fs::path error;
    fs::path output;
    fs::path limits;
};

const std::vector<std::string> categories{"valid", "invalid", "canonical", "limits"};
const std::vector<std::string> suffixes{".expected.values", ".expected.error", ".expected.output", ".limits"};

std::string ReadFile(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot read " + path.string());
    std::ostringstream contents;
    contents << input.rdbuf();
    if (!input.good() && !input.eof())
        throw std::runtime_error("failed reading " + path.string());
    return contents.str();
}

std::string ReadRequired(const fs::path& path)
{
    if (path.empty() || !fs::is_regular_file(path))
        throw std::runtime_error("missing required fixture companion " + path.string());
    return ReadFile(path);
}

std::pair<std::string, bool> SplitCompanion(const std::string& file)
{
    for (const auto& suffix : suffixes)
    {
        if (file.size() > suffix.size() && file.ends_with(suffix))
            return {file.substr(0, file.size() - suffix.size()), true};
    }
    return {{}, false};
}

std::vector<Fixture> Discover(const fs::path& root, const std::string& category)
{
    if (std::find(categories.begin(), categories.end(), category) == categories.end())
        throw std::runtime_error("unknown fixture category " + category);
    const auto directory = root / category;
    if (!fs::is_directory(directory))
        throw std::runtime_error("missing fixture directory " + directory.string());

    std::map<std::string, Fixture> fixtures;
    std::set<std::string> sourceStems;
    for (const auto& entry : fs::directory_iterator(directory))
    {
        if (!entry.is_regular_file())
            throw std::runtime_error("unsupported fixture entry " + entry.path().string());
        const auto name = entry.path().filename().string();
        if (name.ends_with(".tlps"))
        {
            const auto stem = name.substr(0, name.size() - 5);
            if (stem.empty() || !sourceStems.insert(stem).second)
                throw std::runtime_error("invalid or duplicate source fixture " + name);
            fixtures[stem] = Fixture{stem, entry.path()};
        }
    }
    for (const auto& entry : fs::directory_iterator(directory))
    {
        const auto name = entry.path().filename().string();
        if (name.ends_with(".tlps"))
            continue;
        const auto [stem, recognized] = SplitCompanion(name);
        if (!recognized)
            throw std::runtime_error("unsupported fixture companion " + name);
        if (!sourceStems.contains(stem))
            throw std::runtime_error("companion has no source fixture: " + name);
        auto& fixture = fixtures.at(stem);
        const auto path = entry.path();
        if (name.ends_with(".expected.values"))
            fixture.values = path;
        else if (name.ends_with(".expected.error"))
            fixture.error = path;
        else if (name.ends_with(".expected.output"))
            fixture.output = path;
        else
            fixture.limits = path;
    }
    if (fixtures.empty())
        throw std::runtime_error("no fixtures discovered in " + directory.string());

    for (const auto& [stem, fixture] : fixtures)
    {
        const bool hasValues = !fixture.values.empty();
        const bool hasError = !fixture.error.empty();
        const bool hasOutput = !fixture.output.empty();
        const bool hasLimits = !fixture.limits.empty();
        const bool validLayout = category == "valid"       ? hasValues && !hasError && !hasOutput && !hasLimits
                                 : category == "invalid"   ? hasError && !hasValues && !hasOutput && !hasLimits
                                 : category == "canonical" ? hasValues && hasOutput && !hasError && !hasLimits
                                                           : hasLimits && hasValues != hasError && !hasOutput;
        if (!validLayout)
            throw std::runtime_error("invalid companion set for " + category + "/" + stem);
        if (hasValues)
            static_cast<void>(ReadRequired(fixture.values));
        if (hasError)
            static_cast<void>(ReadRequired(fixture.error));
        if (hasOutput)
            static_cast<void>(ReadRequired(fixture.output));
        if (hasLimits)
            static_cast<void>(ReadRequired(fixture.limits));
    }

    std::vector<Fixture> result;
    for (auto& [stem, fixture] : fixtures)
    {
        static_cast<void>(stem);
        result.push_back(std::move(fixture));
    }
    return result;
}

std::map<std::string, std::string> ReadKeyValues(const fs::path& path)
{
    std::map<std::string, std::string> fields;
    std::istringstream input(ReadRequired(path));
    std::string line;
    while (std::getline(input, line))
    {
        if (line.empty())
            continue;
        const auto separator = line.find('=');
        if (separator == std::string::npos || separator == 0)
            throw std::runtime_error("malformed key/value record in " + path.string());
        const auto key = line.substr(0, separator);
        if (!fields.emplace(key, line.substr(separator + 1)).second)
            throw std::runtime_error("duplicate key " + key + " in " + path.string());
    }
    return fields;
}

std::size_t ParseLimit(const std::string& text, const fs::path& path)
{
    std::size_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        throw std::runtime_error("invalid limit value in " + path.string());
    return value;
}

tlps::Limits ReadLimits(const fs::path& path)
{
    auto limits = tlps::Limits{};
    const auto fields = ReadKeyValues(path);
    const std::map<std::string, std::size_t*> supported{
        {"max_input_bytes", &limits.maxInputBytes},
        {"max_output_bytes", &limits.maxOutputBytes},
        {"max_tokens", &limits.maxTokens},
        {"max_depth", &limits.maxDepth},
        {"max_type_depth", &limits.maxTypeDepth},
        {"max_type_nodes", &limits.maxTypeNodes},
        {"max_declarations", &limits.maxDeclarations},
        {"max_identifier_bytes", &limits.maxIdentifierBytes},
        {"max_struct_fields", &limits.maxStructFields},
        {"max_map_entries", &limits.maxMapEntries},
        {"max_array_entries", &limits.maxArrayEntries},
        {"max_string_bytes", &limits.maxStringBytes},
        {"max_key_bytes", &limits.maxKeyBytes},
        {"max_value_nodes", &limits.maxValueNodes},
        {"max_enum_members", &limits.maxEnumMembers},
        {"max_union_branches", &limits.maxUnionBranches},
        {"max_total_struct_fields", &limits.maxTotalStructFields},
        {"max_total_enum_members", &limits.maxTotalEnumMembers},
        {"max_total_union_branches", &limits.maxTotalUnionBranches},
        {"max_total_array_entries", &limits.maxTotalArrayEntries},
        {"max_total_map_entries", &limits.maxTotalMapEntries},
        {"max_const_reference_work", &limits.maxConstReferenceWork},
        {"max_reference_work", &limits.maxReferenceWork},
        {"max_validation_work", &limits.maxValidationWork},
        {"max_union_work", &limits.maxUnionWork},
        {"max_diagnostics", &limits.maxDiagnostics},
        {"max_diagnostic_records", &limits.maxDiagnosticRecords},
        {"max_related_spans", &limits.maxRelatedSpans},
        {"max_conversion_nodes", &limits.maxConversionNodes},
        {"max_number_digits", &limits.maxNumberDigits},
        {"max_number_exponent", &limits.maxNumberExponent}
    };
    for (const auto& [key, text] : fields)
    {
        const auto found = supported.find(key);
        if (found == supported.end())
            throw std::runtime_error("unsupported limit " + key + " in " + path.string());
        const auto value = ParseLimit(text, path);
        *found->second = value;
        if (key == "max_reference_work")
            limits.maxConstReferenceWork = value;
        else if (key == "max_diagnostic_records")
            limits.maxDiagnostics = value;
    }
    return limits;
}

std::string ErrorCategory(const tlps::Diagnostic& diagnostic, const std::string& source)
{
    auto message = diagnostic.message;
    std::transform(
        message.begin(), message.end(), message.begin(),
        [](unsigned char value) { return static_cast<char>(std::tolower(value)); }
    );
    const auto contains = [&](std::string_view text) { return message.find(text) != std::string::npos; };
    if (contains("byte order mark"))
        return "bom";
    if (contains("non-ascii identifier"))
        return "non-ascii-identifier";
    if (contains("unterminated string"))
        return "unterminated-string";
    if (contains("unterminated block comment"))
        return "unterminated-comment";
    if (contains("unescaped control"))
        return "unescaped-control";
    if (contains("unicode scalar") || contains("surrogate"))
        return "non-scalar-escape";
    if (contains("truncated numeric escape"))
        return "truncated-numeric-escape";
    if (contains("invalid numeric escape"))
        return "invalid-numeric-escape";
    if (contains("truncated escape"))
        return "truncated-escape";
    if (contains("unknown escape"))
        return "unknown-escape";
    if (contains("enum members require semicolon"))
        return "enum-separator";
    if (diagnostic.code == tlps::ErrorCode::TypeMismatch && contains("value is not a member of enum "))
        return "enum-value-mismatch";
    if (diagnostic.code == tlps::ErrorCode::StructConstConflict)
        return "struct-const-conflict";
    if (contains("unknown default constant"))
        return "default-target";
    if (contains("default target"))
        return "default-target";
    if (contains("reserved") && contains("name"))
        return "reserved-name";
    if (contains("invalid declaration name"))
        return "reserved-name";
    if (diagnostic.code == tlps::ErrorCode::Syntax && contains("expected map key, got default"))
        return "reserved-object-key";
    if (contains("reserved") && contains("key"))
        return "reserved-object-key";
    if (contains("forward constant reference") && diagnostic.span.offset <= source.size()
        && diagnostic.span.length <= source.size() - diagnostic.span.offset)
    {
        const auto referencedName = std::string_view(source).substr(diagnostic.span.offset, diagnostic.span.length);
        if (!referencedName.empty())
        {
            auto declaration = source.find("const", diagnostic.span.offset + diagnostic.span.length);
            while (declaration != std::string::npos)
            {
                const auto keywordEnd = declaration + 5;
                const bool keywordBoundary
                    = (declaration == 0
                       || !(
                           std::isalnum(static_cast<unsigned char>(source[declaration - 1]))
                           || source[declaration - 1] == '_'
                       ))
                      && (keywordEnd == source.size()
                          || !(
                              std::isalnum(static_cast<unsigned char>(source[keywordEnd])) || source[keywordEnd] == '_'
                          ));
                auto nameStart = keywordEnd;
                while (nameStart < source.size() && std::isspace(static_cast<unsigned char>(source[nameStart])))
                    ++nameStart;
                if (keywordBoundary
                    && std::string_view(source).substr(nameStart, referencedName.size()) == referencedName)
                {
                    auto nameEnd = nameStart + referencedName.size();
                    const bool nameBoundary
                        = nameEnd == source.size()
                          || !(std::isalnum(static_cast<unsigned char>(source[nameEnd])) || source[nameEnd] == '_');
                    while (nameEnd < source.size() && std::isspace(static_cast<unsigned char>(source[nameEnd])))
                        ++nameEnd;
                    if (nameBoundary && nameEnd < source.size() && source[nameEnd] == '=')
                        return "forward-reference";
                }
                declaration = source.find("const", keywordEnd);
            }
        }
    }
    if (contains("expected ,") || contains("expected ','"))
        return "missing-comma";
    if (contains("duplicate struct"))
        return "duplicate-struct";
    if (diagnostic.code == tlps::ErrorCode::DuplicateDeclaration && diagnostic.span.offset <= source.size())
    {
        const auto lineStart
            = diagnostic.span.offset == 0 ? std::string::npos : source.rfind('\n', diagnostic.span.offset - 1);
        const auto declarationStart = lineStart == std::string::npos ? 0 : lineStart + 1;
        auto declaration = std::string_view(source).substr(declarationStart, diagnostic.span.offset - declarationStart);
        while (!declaration.empty() && std::isspace(static_cast<unsigned char>(declaration.front())))
            declaration.remove_prefix(1);
        if (declaration.starts_with("struct "))
            return "duplicate-struct";
    }
    if (contains("struct") && contains("conflict"))
        return "struct-const-conflict";
    if (contains("type arity") || contains("type requires") || contains("type constructor requires"))
        return "type-arity";
    if (contains("expected literal value"))
        return "invalid-value";
    if (contains("illegal character"))
        return "invalid-declaration";
    using tlps::ErrorCode;
    switch (diagnostic.code)
    {
    case ErrorCode::InputLimit:
    case ErrorCode::OutputLimit:
    case ErrorCode::TokenLimit:
    case ErrorCode::ValueLimit:
    case ErrorCode::TypeLimit:
    case ErrorCode::ValidationLimit:
    case ErrorCode::UnionLimit:
    case ErrorCode::ReferenceLimit:
    case ErrorCode::DiagnosticLimit:
        return "resource-limit";
    case ErrorCode::InvalidNumber:
        return "invalid-number";
    case ErrorCode::InvalidUtf8:
        return "invalid-utf8";
    case ErrorCode::DuplicateDeclaration:
        return "duplicate-declaration";
    case ErrorCode::UnknownReference:
        return "invalid-value";
    case ErrorCode::TypeMismatch:
        return "type-mismatch";
    case ErrorCode::NumericRange:
        return "numeric-range";
    case ErrorCode::UnknownType:
        return "unknown-type";
    case ErrorCode::MissingField:
        return "missing-required-field";
    case ErrorCode::AmbiguousType:
        return "ambiguous-type";
    case ErrorCode::InvalidDiscriminator:
        return "invalid-discriminator";
    case ErrorCode::UnknownDiscriminator:
        return "unknown-discriminator";
    case ErrorCode::DiscriminatorMismatch:
        return "discriminator-mismatch";
    case ErrorCode::DuplicateField:
        return "duplicate-field";
    case ErrorCode::UnknownField:
        return "unknown-field";
    case ErrorCode::UnknownStruct:
        return "unknown-struct";
    case ErrorCode::DuplicateKey:
        return "duplicate-key";
    case ErrorCode::DuplicateEnumMember:
        return "duplicate-enum-member";
    case ErrorCode::DuplicateBranch:
        return "duplicate-union-branch";
    case ErrorCode::EmptyInference:
        return "empty-inference";
    case ErrorCode::InvalidOptional:
        return "invalid-optional";
    case ErrorCode::InvalidOptionalDefault:
        return "invalid-optional-default";
    case ErrorCode::UnguardedRecursion:
        return "unguarded-recursion";
    case ErrorCode::DefaultNotFinal:
        return "default-not-final";
    default:
        return "invalid-declaration";
    }
}

void CheckRelatedExpectation(
    const std::string& encoded, const tlps::Diagnostic& diagnostic, const std::string& source, const Fixture& fixture
);

void CheckError(const Fixture& fixture, const std::string& source, const std::vector<tlps::Diagnostic>& diagnostics)
{
    const auto expected = ReadKeyValues(fixture.error);
    static const std::set<std::string> supported{"category",   "code",       "severity", "phase",    "origin",
                                                 "offset",     "end_offset", "line",     "end_line", "column",
                                                 "end_column", "path",       "cause",    "related"};
    for (const auto& [key, value] : expected)
    {
        static_cast<void>(value);
        if (!supported.contains(key))
            throw std::runtime_error("unsupported error expectation field " + key + " in " + fixture.error.string());
    }
    for (const auto* field : {"category", "offset", "line", "column"})
        if (!expected.contains(field))
            throw std::runtime_error("error expectation lacks " + std::string(field));
    const bool hasEndOffset = expected.contains("end_offset");
    if (hasEndOffset != expected.contains("end_line") || hasEndOffset != expected.contains("end_column"))
        throw std::runtime_error("end position fields must be supplied together in " + fixture.error.string());
    const tlps::Diagnostic* selected = nullptr;
    for (const auto& diagnostic : diagnostics)
        if (ErrorCategory(diagnostic, source) == expected.at("category"))
        {
            selected = &diagnostic;
            break;
        }
    if (selected == nullptr)
        throw std::runtime_error("error category mismatch for " + fixture.stem);
    const auto check = [&](const char* key, std::size_t actual)
    {
        if (!expected.contains(key) || ParseLimit(expected.at(key), fixture.error) != actual)
            throw std::runtime_error("error " + std::string(key) + " mismatch for " + fixture.stem);
    };
    check("offset", selected->span.offset);
    check("line", selected->span.line);
    check("column", selected->span.column);
    const auto codeName = [&]() -> std::string
    {
        switch (selected->code)
        {
        case tlps::ErrorCode::Syntax:
            return "TLPS1001";
        case tlps::ErrorCode::InvalidNumber:
            return "TLPS1002";
        case tlps::ErrorCode::DuplicateDeclaration:
            return "TLPS3001";
        case tlps::ErrorCode::StructConstConflict:
            return "TLPS3006";
        case tlps::ErrorCode::UnknownReference:
            return "TLPS4003";
        case tlps::ErrorCode::InputLimit:
            return "TLPS7001";
        case tlps::ErrorCode::TokenLimit:
            return "TLPS7003";
        case tlps::ErrorCode::ValueLimit:
            return "TLPS7004";
        case tlps::ErrorCode::TypeLimit:
            return "TLPS7001";
        case tlps::ErrorCode::ValidationLimit:
            return "TLPS7006";
        case tlps::ErrorCode::UnionLimit:
            return "TLPS7007";
        case tlps::ErrorCode::ReferenceLimit:
            return "TLPS7008";
        case tlps::ErrorCode::DiagnosticLimit:
            return "TLPS7009";
        case tlps::ErrorCode::OutputLimit:
            return "TLPS7010";
        case tlps::ErrorCode::TypeMismatch:
            return "TLPS6001";
        case tlps::ErrorCode::NumericRange:
            return "TLPS6002";
        case tlps::ErrorCode::UnknownType:
            return "TLPS2001";
        case tlps::ErrorCode::MissingField:
            return "TLPS2003";
        case tlps::ErrorCode::UnknownField:
            return "TLPS2004";
        default:
            return {};
        }
    };
    const auto phaseName = [&]() -> std::string
    {
        if (selected->code == tlps::ErrorCode::InputLimit)
            return selected->message.find("numeric") != std::string::npos ? "syntax" : "resolution";
        switch (selected->code)
        {
        case tlps::ErrorCode::Syntax:
        case tlps::ErrorCode::InvalidNumber:
        case tlps::ErrorCode::TokenLimit:
            return "syntax";
        case tlps::ErrorCode::UnknownReference:
        case tlps::ErrorCode::DuplicateDeclaration:
        case tlps::ErrorCode::StructConstConflict:
        case tlps::ErrorCode::ValueLimit:
        case tlps::ErrorCode::TypeLimit:
        case tlps::ErrorCode::ReferenceLimit:
            return "resolution";
        case tlps::ErrorCode::TypeMismatch:
        case tlps::ErrorCode::NumericRange:
        case tlps::ErrorCode::MissingField:
        case tlps::ErrorCode::UnknownField:
            return "validation";
        default:
            return {};
        }
    };
    const auto expectText = [&](const char* key, const std::string& actual)
    {
        if (expected.contains(key) && (actual.empty() || expected.at(key) != actual))
            throw std::runtime_error("error " + std::string(key) + " mismatch for " + fixture.stem);
    };
    expectText("code", codeName());
    expectText("severity", std::string(tlps::DiagnosticSeverityName(selected->severity)));
    expectText("phase", phaseName());
    expectText("path", selected->path);
    if (expected.contains("origin"))
        throw std::runtime_error("C++ diagnostics do not expose an origin field for " + fixture.stem);
    if (expected.contains("cause"))
    {
        static const std::map<tlps::ErrorCode, std::string> causes{
            {tlps::ErrorCode::UnknownReference, "ErrUnknownReference"},
            {tlps::ErrorCode::NumericRange, "ErrNumericRange"},
            {tlps::ErrorCode::UnknownField, "ErrUnknownField"},
            {tlps::ErrorCode::DuplicateDeclaration, "ErrDuplicateDeclaration"},
            {tlps::ErrorCode::DuplicateField, "ErrDuplicateField"},
            {tlps::ErrorCode::UnknownType, "ErrUnknownType"},
            {tlps::ErrorCode::UnknownStruct, "ErrUnknownStruct"},
            {tlps::ErrorCode::DuplicateKey, "ErrDuplicateKey"},
            {tlps::ErrorCode::DuplicateEnumMember, "ErrDuplicateEnumMember"},
            {tlps::ErrorCode::MissingField, "ErrMissingRequiredField"}
        };
        const auto found = causes.find(selected->code);
        if (found == causes.end() || found->second != expected.at("cause"))
            throw std::runtime_error("error cause mismatch for " + fixture.stem);
    }
    if (hasEndOffset)
    {
        const auto endOffset = selected->span.offset + selected->span.length;
        check("end_offset", endOffset);
        std::size_t line = selected->span.line;
        std::size_t column = selected->span.column;
        const auto limit = std::min(endOffset, source.size());
        for (std::size_t i = selected->span.offset; i < limit; ++i)
        {
            if (source[i] == '\n')
            {
                ++line;
                column = 1;
            }
            else if ((static_cast<unsigned char>(source[i]) & 0xc0U) != 0x80U)
                ++column;
        }
        check("end_line", line);
        check("end_column", column);
    }
    if (expected.contains("related"))
        CheckRelatedExpectation(expected.at("related"), *selected, source, fixture);
}

struct JsonNumber
{
    std::string text;
    bool operator==(const JsonNumber&) const = default;
};

struct Json
{
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;
    std::variant<std::nullptr_t, bool, std::string, JsonNumber, Array, Object> value = nullptr;

    bool operator==(const Json& other) const
    {
        return value == other.value;
    }
};

class JsonParser
{
public:
    explicit JsonParser(std::string_view input) : m_input(input)
    {
    }

    Json Parse()
    {
        auto value = ParseValue();
        SkipSpace();
        if (m_position != m_input.size())
            Fail("trailing JSON data");
        return value;
    }

private:
    [[noreturn]] void Fail(std::string_view message) const
    {
        throw std::runtime_error("invalid JSON at byte " + std::to_string(m_position) + ": " + std::string(message));
    }

    void SkipSpace()
    {
        while (m_position < m_input.size()
               && (m_input[m_position] == ' ' || m_input[m_position] == '\r' || m_input[m_position] == '\n'
                   || m_input[m_position] == '\t'))
            ++m_position;
    }

    static void AppendUtf8(std::string& output, std::uint32_t scalar)
    {
        if (scalar <= 0x7f)
            output.push_back(static_cast<char>(scalar));
        else if (scalar <= 0x7ff)
        {
            output.push_back(static_cast<char>(0xc0U | (scalar >> 6U)));
            output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
        }
        else if (scalar <= 0xffff)
        {
            output.push_back(static_cast<char>(0xe0U | (scalar >> 12U)));
            output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
        }
        else
        {
            output.push_back(static_cast<char>(0xf0U | (scalar >> 18U)));
            output.push_back(static_cast<char>(0x80U | ((scalar >> 12U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
        }
    }

    std::uint32_t Hex4()
    {
        if (m_position + 4 > m_input.size())
            Fail("truncated unicode escape");
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index)
        {
            const char c = m_input[m_position++];
            value <<= 4U;
            if (c >= '0' && c <= '9')
                value |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                value |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                value |= static_cast<std::uint32_t>(c - 'A' + 10);
            else
                Fail("invalid unicode escape");
        }
        return value;
    }

    std::string ParseString()
    {
        if (m_input[m_position++] != '"')
            Fail("expected string");
        std::string output;
        while (m_position < m_input.size())
        {
            const unsigned char c = static_cast<unsigned char>(m_input[m_position++]);
            if (c == '"')
                return output;
            if (c < 0x20)
                Fail("unescaped control character");
            if (c != '\\')
            {
                output.push_back(static_cast<char>(c));
                continue;
            }
            if (m_position == m_input.size())
                Fail("truncated escape");
            switch (m_input[m_position++])
            {
            case '"':
                output.push_back('"');
                break;
            case '\\':
                output.push_back('\\');
                break;
            case '/':
                output.push_back('/');
                break;
            case 'b':
                output.push_back('\b');
                break;
            case 'f':
                output.push_back('\f');
                break;
            case 'n':
                output.push_back('\n');
                break;
            case 'r':
                output.push_back('\r');
                break;
            case 't':
                output.push_back('\t');
                break;
            case 'u':
            {
                auto scalar = Hex4();
                if (scalar >= 0xd800 && scalar <= 0xdbff)
                {
                    if (m_position + 2 > m_input.size() || m_input[m_position++] != '\\'
                        || m_input[m_position++] != 'u')
                        Fail("missing low surrogate");
                    const auto low = Hex4();
                    if (low < 0xdc00 || low > 0xdfff)
                        Fail("invalid low surrogate");
                    scalar = 0x10000U + ((scalar - 0xd800U) << 10U) + (low - 0xdc00U);
                }
                else if (scalar >= 0xdc00 && scalar <= 0xdfff)
                    Fail("unexpected low surrogate");
                AppendUtf8(output, scalar);
                break;
            }
            default:
                Fail("invalid escape");
            }
        }
        Fail("unterminated string");
    }

    Json ParseValue()
    {
        SkipSpace();
        if (m_position == m_input.size())
            Fail("expected value");
        const char c = m_input[m_position];
        if (c == '"')
            return Json{ParseString()};
        if (c == '{')
        {
            ++m_position;
            Json::Object object;
            SkipSpace();
            if (m_position < m_input.size() && m_input[m_position] == '}')
            {
                ++m_position;
                return Json{std::move(object)};
            }
            while (true)
            {
                SkipSpace();
                if (m_position == m_input.size() || m_input[m_position] != '"')
                    Fail("expected object key");
                auto key = ParseString();
                SkipSpace();
                if (m_position == m_input.size() || m_input[m_position++] != ':')
                    Fail("expected colon");
                if (!object.emplace(std::move(key), ParseValue()).second)
                    Fail("duplicate object key");
                SkipSpace();
                if (m_position == m_input.size())
                    Fail("unterminated object");
                if (m_input[m_position++] == '}')
                    break;
                if (m_input[m_position - 1] != ',')
                    Fail("expected comma");
            }
            return Json{std::move(object)};
        }
        if (c == '[')
        {
            ++m_position;
            Json::Array array;
            SkipSpace();
            if (m_position < m_input.size() && m_input[m_position] == ']')
            {
                ++m_position;
                return Json{std::move(array)};
            }
            while (true)
            {
                array.push_back(ParseValue());
                SkipSpace();
                if (m_position == m_input.size())
                    Fail("unterminated array");
                if (m_input[m_position++] == ']')
                    break;
                if (m_input[m_position - 1] != ',')
                    Fail("expected comma");
            }
            return Json{std::move(array)};
        }
        if (m_input.substr(m_position, 4) == "null")
        {
            m_position += 4;
            return Json{};
        }
        if (m_input.substr(m_position, 4) == "true")
        {
            m_position += 4;
            return Json{true};
        }
        if (m_input.substr(m_position, 5) == "false")
        {
            m_position += 5;
            return Json{false};
        }
        const auto begin = m_position;
        if (m_input[m_position] == '-')
            ++m_position;
        if (m_position == m_input.size() || !std::isdigit(static_cast<unsigned char>(m_input[m_position])))
            Fail("invalid number");
        if (m_input[m_position] == '0')
            ++m_position;
        else
            while (m_position < m_input.size() && std::isdigit(static_cast<unsigned char>(m_input[m_position])))
                ++m_position;
        if (m_position < m_input.size() && m_input[m_position] == '.')
        {
            ++m_position;
            const auto fraction = m_position;
            while (m_position < m_input.size() && std::isdigit(static_cast<unsigned char>(m_input[m_position])))
                ++m_position;
            if (fraction == m_position)
                Fail("invalid number fraction");
        }
        if (m_position < m_input.size() && (m_input[m_position] == 'e' || m_input[m_position] == 'E'))
        {
            ++m_position;
            if (m_position < m_input.size() && (m_input[m_position] == '+' || m_input[m_position] == '-'))
                ++m_position;
            const auto exponent = m_position;
            while (m_position < m_input.size() && std::isdigit(static_cast<unsigned char>(m_input[m_position])))
                ++m_position;
            if (exponent == m_position)
                Fail("invalid number exponent");
        }
        return Json{JsonNumber{std::string(m_input.substr(begin, m_position - begin))}};
    }

    std::string_view m_input;
    std::size_t m_position = 0;
};

using SemanticRecord = std::tuple<std::string, std::string, Json>;

void CheckRelatedExpectation(
    const std::string& encoded, const tlps::Diagnostic& diagnostic, const std::string& source, const Fixture& fixture
)
{
    const auto expectedJson = JsonParser(encoded).Parse();
    if (!std::holds_alternative<Json::Array>(expectedJson.value))
        throw std::runtime_error("related expectation must be a JSON array in " + fixture.error.string());
    const auto& expected = std::get<Json::Array>(expectedJson.value);
    if (expected.size() != diagnostic.related.size())
        throw std::runtime_error("related span count differs for " + fixture.stem);
    std::string expectedLabel;
    if (diagnostic.code == tlps::ErrorCode::DuplicateDeclaration)
        expectedLabel = "first declaration";
    else if (!expected.empty())
        throw std::runtime_error("no source-grounded related-span label mapping for " + fixture.stem);
    const std::set<std::string> fields{"offset", "end_offset", "line", "column", "end_line", "end_column", "label"};
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        if (!std::holds_alternative<Json::Object>(expected[i].value))
            throw std::runtime_error("related span record must be an object in " + fixture.error.string());
        const auto& object = std::get<Json::Object>(expected[i].value);
        if (object.size() != fields.size())
            throw std::runtime_error("related span record has missing or unknown fields in " + fixture.error.string());
        for (const auto& [key, value] : object)
        {
            static_cast<void>(value);
            if (!fields.contains(key))
                throw std::runtime_error("unknown related span field " + key + " in " + fixture.error.string());
        }
        const auto span = diagnostic.related[i];
        const auto endOffset = span.offset + span.length;
        std::size_t endLine = span.line;
        std::size_t endColumn = span.column;
        for (std::size_t at = span.offset; at < std::min(endOffset, source.size()); ++at)
        {
            if (source[at] == '\n')
            {
                ++endLine;
                endColumn = 1;
            }
            else if ((static_cast<unsigned char>(source[at]) & 0xc0U) != 0x80U)
                ++endColumn;
        }
        const std::map<std::string, std::size_t> actual{{"offset", span.offset}, {"end_offset", endOffset},
                                                        {"line", span.line},     {"column", span.column},
                                                        {"end_line", endLine},   {"end_column", endColumn}};
        for (const auto& [key, value] : actual)
        {
            const auto found = object.find(key);
            if (found == object.end() || !std::holds_alternative<JsonNumber>(found->second.value)
                || ParseLimit(std::get<JsonNumber>(found->second.value).text, fixture.error) != value)
                throw std::runtime_error(
                    "related span " + std::to_string(i + 1) + " " + key + " differs for " + fixture.stem
                );
        }
        const auto label = object.find("label");
        if (label == object.end() || !std::holds_alternative<std::string>(label->second.value)
            || std::get<std::string>(label->second.value) != expectedLabel)
            throw std::runtime_error("related span " + std::to_string(i + 1) + " label differs for " + fixture.stem);
    }
}

Json JString(std::string_view value)
{
    return Json{std::string(value)};
}
Json JBool(bool value)
{
    return Json{value};
}
Json JNumber(std::size_t value)
{
    return Json{JsonNumber{std::to_string(value)}};
}
Json JArray(const std::vector<Json>& values)
{
    return Json{values};
}

Json::Object& Fields(Json& json)
{
    return std::get<Json::Object>(json.value);
}
Json::Array& Items(Json& json)
{
    return std::get<Json::Array>(json.value);
}

void AddField(Json& object, std::string key, Json value)
{
    Fields(object).emplace(std::move(key), std::move(value));
}

std::string EscapePath(std::string_view value)
{
    std::string escaped;
    for (const unsigned char c : value)
    {
        if (c == '~')
            escaped += "~0";
        else if (c == '/')
            escaped += "~1";
        else if (c < 0x20)
        {
            constexpr char hex[] = "0123456789abcdef";
            escaped += "\\u00";
            escaped.push_back(hex[c >> 4U]);
            escaped.push_back(hex[c & 0x0fU]);
        }
        else
            escaped.push_back(static_cast<char>(c));
    }
    return escaped;
}

std::string KindName(tlps::ValueKind kind)
{
    switch (kind)
    {
    case tlps::ValueKind::Null:
        return "null";
    case tlps::ValueKind::Boolean:
        return "bool";
    case tlps::ValueKind::String:
        return "string";
    case tlps::ValueKind::Number:
        return "number";
    case tlps::ValueKind::Array:
        return "array";
    case tlps::ValueKind::Object:
        return "object";
    }
    throw std::runtime_error("unknown public value kind");
}

std::string SchemaKind(tlps::TypeKind kind)
{
    switch (kind)
    {
    case tlps::TypeKind::Struct:
        return "struct";
    case tlps::TypeKind::Enum:
        return "enum";
    case tlps::TypeKind::Union:
        return "union";
    case tlps::TypeKind::Alias:
        return "alias";
    default:
        return "unknown";
    }
}

Json ValueSummary(
    const tlps::ValueView& value, bool includeTypeMetadata = true, bool includeAliasTypeMetadata = false,
    bool includeOrigin = true
)
{
    Json data{Json::Object{}};
    const auto kind = value.Kind();
    AddField(data, "category", JString(KindName(kind)));
    if (includeTypeMetadata || kind == tlps::ValueKind::Null || kind == tlps::ValueKind::Array
        || kind == tlps::ValueKind::Object)
        AddField(data, "type", JString(value.InferredType()));
    if (kind == tlps::ValueKind::String)
        AddField(data, "value", JString(value.AsString().Value()));
    else if (kind == tlps::ValueKind::Number)
    {
        const auto number = value.AsNumber().Value();
        AddField(data, "lexeme", JString(number.String()));
        AddField(data, "canonical", JString(number.Canonical()));
    }
    else if (kind == tlps::ValueKind::Boolean)
        AddField(data, "value", JBool(value.AsBool().Value()));
    else if (kind == tlps::ValueKind::Array)
    {
        AddField(data, "length", JNumber(value.Size()));
        if (value.InferredType().starts_with("array<"))
            AddField(data, "mixed", JBool(value.InferredType() == "array<any>"));
    }
    else if (kind == tlps::ValueKind::Object)
    {
        std::vector<Json> keys;
        for (const auto key : value.Keys())
            keys.push_back(JString(key));
        AddField(data, "keys", JArray(keys));
        if (value.InferredType().starts_with("map<"))
            AddField(data, "mixed", JBool(value.InferredType() == "map<any>"));
    }
    if (includeTypeMetadata || includeAliasTypeMetadata)
    {
        auto declaredType = value.DeclaredType();
        if (declaredType.empty() && kind != tlps::ValueKind::Array && kind != tlps::ValueKind::Object
            && value.InferredType() != KindName(kind))
            declaredType = value.InferredType();
        if (!declaredType.empty() && (value.StructName().empty() || declaredType != value.StructName()))
            AddField(data, "declared_type", JString(declaredType));
    }
    if (!value.EnumName().empty())
        AddField(data, "enum", JString(value.EnumName()));
    if (!value.EnumMember().empty())
        AddField(data, "member", JString(value.EnumMember()));
    if (!value.StructName().empty())
    {
        AddField(data, "struct", JString(value.StructName()));
        if (value.Reference().empty())
        {
            AddField(data, "forced", JBool(value.IsForcedInstantiation()));
            std::vector<Json> absent;
            for (const auto name : value.AbsentFields())
                absent.push_back(JString(name));
            AddField(data, "absent_fields", JArray(absent));
        }
    }
    if (!value.UnionBranch().empty())
    {
        std::string dynamicType;
        const auto unionPath = value.UnionPath();
        if (!unionPath.empty())
            dynamicType = unionPath.back();
        else
        {
            dynamicType = value.UnionBranch();
            if (dynamicType.starts_with("alias:"))
                dynamicType.erase(0, 6);
        }
        AddField(data, "dynamic_type", JString(dynamicType));
        AddField(data, "union_branch", JString(value.UnionBranch()));
    }
    if (!value.Reference().empty())
        AddField(data, "reference", JString(value.Reference()));
    if (includeOrigin && value.Origin() == "const reference")
        AddField(data, "origin", JString(value.Origin()));
    if (value.IsExtra())
        AddField(data, "extra", JBool(true));
    if (!value.UnionDiscriminator().empty())
    {
        const auto span = value.UnionDiscriminatorSpan();
        Json position{Json::Object{}};
        AddField(position, "line", JNumber(span.line));
        AddField(position, "column", JNumber(span.column));
        AddField(position, "offset", JNumber(span.offset));
        AddField(data, "discriminator", JString(value.UnionDiscriminator()));
        AddField(data, "contract_version", JString("v0.4.0"));
        AddField(data, "discriminator_key", JString("$type"));
        AddField(data, "discriminator_position", std::move(position));
        std::vector<Json> path;
        for (const auto name : value.UnionPath())
            path.push_back(JString(name));
        if (!path.empty())
            AddField(data, "selected_branch", path.back());
        else if (!value.UnionBranch().empty())
        {
            std::string branch(value.UnionBranch());
            if (branch.starts_with("alias:"))
                branch.erase(0, 6);
            AddField(data, "selected_branch", JString(branch));
        }
        AddField(data, "union_path", JArray(path));
    }
    return data;
}

void AddValueRecords(
    std::vector<SemanticRecord>& records, const tlps::ValueView& value, const std::string& path, bool root
)
{
    records.emplace_back("value", path, ValueSummary(value, true, false, root));
    if (!value.Reference().empty() && (!root || !value.StructName().empty()))
        return;
    if (value.Kind() == tlps::ValueKind::Array)
    {
        for (std::size_t index = 0; index < value.Size(); ++index)
            AddValueRecords(records, value.At(index).Value(), path + "/" + std::to_string(index), false);
    }
    else if (value.Kind() == tlps::ValueKind::Object)
    {
        for (std::size_t index = 0; index < value.Size(); ++index)
        {
            const auto entry = value.EntryAt(index).Value();
            AddValueRecords(records, entry.second, path + "/" + EscapePath(entry.first), false);
        }
    }
}

std::vector<std::string> TypeDependencies(std::string_view type, const std::set<std::string>& names)
{
    std::vector<std::string> result;
    for (std::size_t i = 0; i < type.size();)
    {
        if (!((type[i] >= 'A' && type[i] <= 'Z') || (type[i] >= 'a' && type[i] <= 'z') || type[i] == '_'))
        {
            ++i;
            continue;
        }
        const auto start = i++;
        while (i < type.size()
               && ((type[i] >= 'A' && type[i] <= 'Z') || (type[i] >= 'a' && type[i] <= 'z')
                   || (type[i] >= '0' && type[i] <= '9') || type[i] == '_'))
            ++i;
        std::string name(type.substr(start, i - start));
        if (names.contains(name) && std::find(result.begin(), result.end(), name) == result.end())
            result.push_back(std::move(name));
    }
    return result;
}

std::vector<std::string>
ResolvedTypeDependencies(std::string_view type, const tlps::Document& document, const std::set<std::string>& names)
{
    std::vector<std::string> result;
    std::set<std::string> visited;
    const auto visit = [&](const auto& self, std::string_view expression) -> void
    {
        for (const auto& name : TypeDependencies(expression, names))
        {
            if (std::find(result.begin(), result.end(), name) == result.end())
                result.push_back(name);
            if (!visited.insert(name).second)
                continue;
            const auto schema = document.FindSchema(name);
            if (schema && (schema->Kind() == tlps::TypeKind::Alias || schema->Kind() == tlps::TypeKind::Union))
                self(self, schema->UnderlyingType());
        }
    };
    visit(visit, type);
    return result;
}

std::vector<SemanticRecord> SemanticRecords(const tlps::Document& document)
{
    std::vector<SemanticRecord> records;
    Json documentData{Json::Object{}};
    AddField(documentData, "version", JString("v0.3.0"));
    AddField(documentData, "root_kind", JString("object"));
    std::vector<Json> constants;
    std::set<std::string> names;
    for (const auto name : document.Names())
    {
        constants.push_back(JString(name));
        names.emplace(name);
    }
    AddField(documentData, "constants", JArray(constants));
    if (const auto defaultName = document.DefaultName())
        AddField(documentData, "default", JString(*defaultName));
    else
        AddField(documentData, "default", Json{});
    records.emplace_back("document", "", std::move(documentData));

    const auto declarations = document.Declarations();
    std::set<std::string> typeNames;
    for (const auto& declaration : declarations)
        if (declaration.kind == tlps::DeclarationKind::Struct || declaration.kind == tlps::DeclarationKind::Type
            || declaration.kind == tlps::DeclarationKind::Enum)
            typeNames.insert(declaration.name);
    for (const auto& declaration : declarations)
    {
        const auto schema = document.FindSchema(declaration.name);
        if (!schema)
            continue;
        const std::string kind = SchemaKind(schema->Kind());
        Json data{Json::Object{}};
        AddField(data, "kind", JString(kind));
        AddField(data, "name", JString(declaration.name));
        AddField(data, "identity", JString(kind + ":" + declaration.name));
        if (schema->Kind() == tlps::TypeKind::Struct)
        {
            std::vector<Json> fieldNames;
            for (std::size_t i = 0; i < schema->FieldCount(); ++i)
                fieldNames.push_back(JString(schema->FieldName(i)));
            AddField(data, "fields", JArray(fieldNames));
            records.emplace_back("schema", "/types/" + EscapePath(declaration.name), std::move(data));
            for (std::size_t i = 0; i < schema->FieldCount(); ++i)
            {
                Json field{Json::Object{}};
                AddField(field, "name", JString(schema->FieldName(i)));
                AddField(field, "type", JString(schema->FieldType(i)));
                AddField(field, "required", JBool(schema->FieldRequired(i)));
                AddField(field, "optional", JBool(schema->FieldOptional(i)));
                AddField(field, "has_default", JBool(schema->FieldHasDefault(i)));
                if (schema->FieldHasDefault(i))
                {
                    const auto fieldDefault = schema->FieldDefault(i);
                    AddField(field, "default", ValueSummary(*fieldDefault, false));
                }
                records.emplace_back(
                    "field", "/types/" + EscapePath(declaration.name) + "/fields/" + EscapePath(schema->FieldName(i)),
                    std::move(field)
                );
            }
        }
        else if (schema->Kind() == tlps::TypeKind::Enum)
        {
            AddField(data, "underlying", JString(schema->UnderlyingType()));
            std::vector<Json> members;
            for (std::size_t i = 0; i < schema->EnumMemberCount(); ++i)
                members.push_back(JString(schema->EnumMemberName(i)));
            AddField(data, "members", JArray(members));
            records.emplace_back("schema", "/types/" + EscapePath(declaration.name), std::move(data));
            for (std::size_t i = 0; i < schema->EnumMemberCount(); ++i)
            {
                const auto parsed = tlps::Parse("const __tlps_enum_value = " + schema->EnumMemberValue(i) + ";");
                if (!parsed)
                    throw std::runtime_error("cannot project enum member value from public API");
                Json member{Json::Object{}};
                AddField(member, "name", JString(schema->EnumMemberName(i)));
                AddField(member, "value", ValueSummary(*parsed.Value().FindValue("__tlps_enum_value"), false));
                records.emplace_back(
                    "enum-member", "/types/" + EscapePath(declaration.name) + "/members/" + std::to_string(i),
                    std::move(member)
                );
            }
        }
        else if (schema->Kind() == tlps::TypeKind::Union)
        {
            std::vector<Json> branches;
            if (schema->UnionRequiresDiscriminator())
            {
                const auto underlying = schema->UnderlyingType();
                std::size_t start = 0;
                while (start <= underlying.size())
                {
                    const auto separator = underlying.find(" | ", start);
                    branches.push_back(JString(
                        std::string_view(underlying)
                            .substr(start, separator == std::string::npos ? std::string::npos : separator - start)
                    ));
                    if (separator == std::string::npos)
                        break;
                    start = separator + 3;
                }
            }
            else
                for (std::size_t i = 0; i < schema->UnionBranchCount(); ++i)
                    branches.push_back(JString(schema->UnionBranchType(i)));
            AddField(data, "branches", JArray(branches));
            if (schema->UnionRequiresDiscriminator())
            {
                AddField(data, "contract_version", JString("v0.4.0"));
                AddField(data, "discriminator_required", JBool(true));
                AddField(data, "discriminator_key", JString(schema->DiscriminatorKey()));
                std::vector<Json> labels;
                for (std::size_t i = 0; i < schema->UnionBranchCount(); ++i)
                {
                    const auto branchPath = schema->UnionBranchPath(i);
                    const auto label = branchPath.empty() ? schema->UnionBranchName(i) : branchPath.back();
                    if (!label.empty()
                        && std::none_of(
                            labels.begin(), labels.end(),
                            [&](const Json& item) { return std::get<std::string>(item.value) == label; }
                        ))
                        labels.push_back(JString(label));
                }
                AddField(data, "branch_labels", JArray(labels));
            }
            records.emplace_back("schema", "/types/" + EscapePath(declaration.name), std::move(data));
        }
        else
        {
            AddField(data, "underlying", JString(schema->UnderlyingType()));
            records.emplace_back("schema", "/types/" + EscapePath(declaration.name), std::move(data));
        }
    }

    for (const auto& declaration : declarations)
    {
        const auto schema = document.FindSchema(declaration.name);
        const auto value = document.FindValue(declaration.name);
        const std::string kind = declaration.kind == tlps::DeclarationKind::Constant ? "const"
                                 : declaration.kind == tlps::DeclarationKind::Struct ? "struct"
                                 : declaration.kind == tlps::DeclarationKind::Type   ? "type"
                                 : declaration.kind == tlps::DeclarationKind::Enum   ? "enum"
                                                                                     : "default";
        Json data{Json::Object{}};
        AddField(data, "index", JNumber(declaration.index));
        AddField(data, "kind", JString(kind));
        AddField(data, "name", JString(declaration.name));
        if (declaration.kind == tlps::DeclarationKind::Constant)
        {
            AddField(
                data, "declared_type", value && !value->DeclaredType().empty() ? JString(value->DeclaredType()) : Json{}
            );
            AddField(data, "inferred_type", value ? JString(value->InferredType()) : Json{});
            std::vector<Json> dependencies;
            if (value)
                for (const auto& reference : declaration.directReferences)
                    dependencies.push_back(JString(reference));
            AddField(data, "dependencies", JArray(dependencies));
            if (value && !value->Reference().empty())
                AddField(data, "reference", JString(value->Reference()));
            AddField(data, "value_path", JString("/values/" + EscapePath(declaration.name)));
        }
        else if (declaration.kind == tlps::DeclarationKind::Default)
        {
            AddField(data, "dependencies", JArray({JString(declaration.name)}));
        }
        else
        {
            if (declaration.kind == tlps::DeclarationKind::Struct)
                AddField(data, "declared_type", Json{});
            else if (declaration.kind == tlps::DeclarationKind::Enum)
                AddField(data, "declared_type", JString(schema->UnderlyingType()));
            else
                AddField(data, "declared_type", JString(schema->UnderlyingType()));
            AddField(data, "inferred_type", JString(declaration.name));
            std::vector<Json> dependencies;
            if (declaration.kind == tlps::DeclarationKind::Type)
                for (const auto& dependency : ResolvedTypeDependencies(schema->UnderlyingType(), document, typeNames))
                    dependencies.push_back(JString(dependency));
            AddField(data, "dependencies", JArray(dependencies));
        }
        records.emplace_back("declaration", "/declarations/" + std::to_string(declaration.index), std::move(data));
        if (declaration.kind == tlps::DeclarationKind::Constant && value)
            AddValueRecords(records, *value, "/values/" + EscapePath(declaration.name), true);
    }
    return records;
}

std::vector<SemanticRecord> ReadExpectedValues(const fs::path& path)
{
    const auto contents = ReadRequired(path);
    std::istringstream input(contents);
    std::string line;
    std::size_t lineNumber = 0;
    std::vector<SemanticRecord> records;
    while (std::getline(input, line))
    {
        ++lineNumber;
        if (line.empty())
            continue;
        const auto first = line.find('\t');
        const auto second = first == std::string::npos ? first : line.find('\t', first + 1);
        if (first == std::string::npos || second == std::string::npos || first == 0 || second + 1 >= line.size())
            throw std::runtime_error(
                "malformed semantic record at " + path.string() + ":" + std::to_string(lineNumber)
            );
        const auto kind = line.substr(0, first);
        const auto recordPath = line.substr(first + 1, second - first - 1);
        if (kind != "document" && kind != "schema" && kind != "field" && kind != "enum-member" && kind != "declaration"
            && kind != "value")
            throw std::runtime_error("unknown semantic record kind " + kind + " in " + path.string());
        auto data = JsonParser(std::string_view(line).substr(second + 1)).Parse();
        if (!std::holds_alternative<Json::Object>(data.value))
            throw std::runtime_error("semantic record data must be a JSON object in " + path.string());
        records.emplace_back(kind, recordPath, std::move(data));
    }
    if (records.empty())
        throw std::runtime_error("semantic companion contains no records: " + path.string());
    return records;
}

void CheckSemanticCompanion(const fs::path& path, const tlps::Document& document)
{
    const auto expected = ReadExpectedValues(path);
    const auto actual = SemanticRecords(document);
    if (expected.size() != actual.size())
        throw std::runtime_error(
            path.string() + " has " + std::to_string(expected.size()) + " semantic records, C++ produced "
            + std::to_string(actual.size())
        );
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        if (std::get<0>(expected[i]) != std::get<0>(actual[i]) || std::get<1>(expected[i]) != std::get<1>(actual[i]))
            throw std::runtime_error(
                "semantic record " + std::to_string(i + 1) + " kind/path mismatch in " + path.string()
            );
        if (!(std::get<2>(expected[i]) == std::get<2>(actual[i])))
            throw std::runtime_error(
                "semantic record " + std::to_string(i + 1) + " JSON values mismatch at " + std::get<1>(expected[i])
                + " in " + path.string()
            );
    }
}

void Run(const Fixture& fixture, const std::string& category)
{
    const auto source = ReadRequired(fixture.source);
    tlps::ParseOptions options;
    if (!fixture.limits.empty())
        options.limits = ReadLimits(fixture.limits);
    const auto parsed = tlps::Parse(source, options);
    const bool expectsError = category == "invalid" || (category == "limits" && !fixture.error.empty());
    if (expectsError)
    {
        if (parsed)
            throw std::runtime_error("expected a diagnostic for " + fixture.stem);
        CheckError(fixture, source, parsed.Error());
        return;
    }
    if (!parsed)
    {
        const auto& diagnostic = parsed.Error().front();
        throw std::runtime_error(
            "unexpected parse error in " + fixture.stem + ": " + tlps::RenderDiagnostic(diagnostic, source)
        );
    }
    if (!fixture.values.empty())
        CheckSemanticCompanion(fixture.values, parsed.Value());
    if (category == "canonical")
    {
        const auto expected = ReadRequired(fixture.output);
        const auto actual = parsed.Value().Canonical();
        if (!actual || actual.Value() != expected)
            throw std::runtime_error("canonical output mismatch for " + fixture.stem);
        const auto replayed = tlps::Parse(actual.Value());
        if (!replayed || !replayed.Value().Canonical() || replayed.Value().Canonical().Value() != expected)
            throw std::runtime_error("canonical replay failed for " + fixture.stem);
    }
}

void SelfTest(const fs::path& root)
{
    std::size_t total = 0;
    for (const auto& category : categories)
        total += Discover(root, category).size();
    if (total == 0)
        throw std::runtime_error("no shared specification fixtures discovered");
}

} // namespace

int main(int argc, char** argv)
{
    try
    {
        if (argc != 3)
            throw std::runtime_error("usage: tlps_cpp_spec_runner <selftest|category> <fixture-root>");
        const fs::path root(argv[2]);
        const std::string command(argv[1]);
        if (command == "selftest")
            SelfTest(root);
        else
            for (const auto& fixture : Discover(root, command))
                Run(fixture, command);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
