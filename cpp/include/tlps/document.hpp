#ifndef TLPS_DOCUMENT_HPP
#define TLPS_DOCUMENT_HPP

#include "tlps/diagnostic.hpp"
#include "tlps/result.hpp"
#include "tlps/schema.hpp"
#include "tlps/value.hpp"

#include <cstddef>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tlps
{

struct Limits
{
    std::size_t maxInputBytes = 10U * 1024U * 1024U;
    std::size_t maxOutputBytes = 10U * 1024U * 1024U;
    std::size_t maxDepth = 128;
    std::size_t maxDeclarations = 10000;
    std::size_t maxArrayEntries = 100000;
    std::size_t maxMapEntries = 100000;
    std::size_t maxStringBytes = 1024U * 1024U;
    std::size_t maxStructFields = 1024;
    std::size_t maxTokens = 2U * 1000U * 1000U;
    std::size_t maxTypeDepth = 128;
    std::size_t maxTypeNodes = 100000;
    std::size_t maxIdentifierBytes = 1024U * 1024U;
    std::size_t maxKeyBytes = 10U * 1024U * 1024U;
    std::size_t maxValueNodes = 1000000;
    std::size_t maxEnumMembers = 10000;
    std::size_t maxUnionBranches = 1024;
    std::size_t maxTotalStructFields = 100000;
    std::size_t maxTotalEnumMembers = 100000;
    std::size_t maxTotalUnionBranches = 100000;
    std::size_t maxTotalArrayEntries = 1000000;
    std::size_t maxTotalMapEntries = 1000000;
    std::size_t maxConstReferenceWork = 1000000;
    std::size_t maxReferenceWork = 1000000;
    std::size_t maxValidationWork = 10000000;
    std::size_t maxUnionWork = 10000000;
    std::size_t maxDiagnostics = 128;
    std::size_t maxDiagnosticRecords = 128;
    std::size_t maxRelatedSpans = 256;
    std::size_t maxConversionNodes = 1000000;
    std::size_t maxNumberDigits = 1000000;
    std::size_t maxNumberExponent = 1000000;
};

struct ParseOptions
{
    Limits limits;
};

enum class DeclarationKind
{
    Constant,
    Struct,
    Type,
    Enum,
    Default
};

struct DeclarationInfo
{
    DeclarationKind kind = DeclarationKind::Constant;
    std::string name;
    SourceSpan span;
    std::size_t index = 0;
    std::vector<std::string> directReferences;
};

namespace detail
{
struct Storage;
class NativeDocumentFactory;
} // namespace detail

class Parser;

class Document
{
public:
    Document() = default;
    std::vector<std::string_view> Names() const;
    std::vector<DeclarationInfo> Declarations() const;
    std::vector<SchemaView> Schemas() const;
    std::optional<SchemaView> FindSchema(std::string_view name) const;
    std::optional<ValueView> FindValue(std::string_view name) const;
    std::optional<ValueView> DefaultValue() const;
    std::optional<std::string_view> DefaultName() const noexcept;
    std::string_view Source() const noexcept;
    Result<std::string, Diagnostic> Canonical() const;

private:
    explicit Document(std::shared_ptr<const detail::Storage> storage);
    std::shared_ptr<const detail::Storage> m_storage;
    friend Result<Document, std::vector<Diagnostic>> Parse(std::string_view, ParseOptions);
    friend class Parser;
    friend class detail::NativeDocumentFactory;
};

Result<Document, std::vector<Diagnostic>> Parse(std::string_view source, ParseOptions options = {});
Result<Document, std::vector<Diagnostic>> Parse(std::istream& source, ParseOptions options = {});

} // namespace tlps

namespace tlps
{

Result<Document, std::vector<Diagnostic>> parse(std::string_view source, ParseOptions options = {});
Result<Document, std::vector<Diagnostic>> parse(std::istream& source, ParseOptions options = {});
Result<std::string, Diagnostic> canonical(const Document& document);
std::optional<ValueView> find_value(const Document& document, std::string_view name);
std::optional<SchemaView> find_schema(const Document& document, std::string_view name);

} // namespace tlps

inline tlps::Result<tlps::Document, std::vector<tlps::Diagnostic>>
tlps::parse(std::string_view source, tlps::ParseOptions options)
{
    return tlps::Parse(source, options);
}

inline tlps::Result<tlps::Document, std::vector<tlps::Diagnostic>>
tlps::parse(std::istream& source, tlps::ParseOptions options)
{
    return tlps::Parse(source, options);
}

inline tlps::Result<std::string, tlps::Diagnostic> tlps::canonical(const tlps::Document& document)
{
    return document.Canonical();
}

inline std::optional<tlps::ValueView> tlps::find_value(const tlps::Document& document, std::string_view name)
{
    return document.FindValue(name);
}

inline std::optional<tlps::SchemaView> tlps::find_schema(const tlps::Document& document, std::string_view name)
{
    return document.FindSchema(name);
}

#endif
