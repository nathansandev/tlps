#ifndef TLPS_VALUE_HPP
#define TLPS_VALUE_HPP

#include "tlps/number.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tlps
{

namespace detail
{
struct Storage;
struct ValueNode;
class NativeDocumentFactory;
} // namespace detail

enum class ValueKind
{
    Null,
    Boolean,
    String,
    Number,
    Array,
    Object
};

class ValueView
{
public:
    ValueView() = default;
    ValueKind Kind() const noexcept;
    Result<bool, Diagnostic> AsBool() const;
    Result<std::string_view, Diagnostic> AsString() const;
    Result<Number, Diagnostic> AsNumber() const;
    std::size_t Size() const noexcept;
    std::string_view StructName() const noexcept;
    bool IsForcedInstantiation() const noexcept;
    bool IsExtra() const noexcept;
    bool IsFieldAbsent(std::string_view name) const noexcept;
    std::vector<std::string_view> AbsentFields() const;
    std::string_view DeclaredType() const noexcept;
    std::string_view InferredType() const noexcept;
    std::string_view EnumName() const noexcept;
    std::string_view EnumMember() const noexcept;
    std::string_view UnionBranch() const noexcept;
    std::vector<std::string_view> UnionPath() const;
    std::string_view UnionDiscriminator() const noexcept;
    SourceSpan UnionDiscriminatorSpan() const noexcept;
    std::string_view Origin() const noexcept;
    std::string_view Reference() const noexcept;
    std::vector<std::string_view> Keys() const;
    Result<ValueView, Diagnostic> At(std::size_t index) const;
    Result<std::pair<std::string_view, ValueView>, Diagnostic> EntryAt(std::size_t index) const;
    std::optional<ValueView> Find(std::string_view key) const;
    SourceSpan Span() const noexcept;

private:
    ValueView(
        std::shared_ptr<const detail::Storage> storage, std::size_t id,
        std::optional<std::size_t> constantIndex = std::nullopt, bool extra = false
    );
    std::shared_ptr<const detail::Storage> m_storage;
    std::size_t m_id = 0;
    std::optional<std::size_t> m_constantIndex;
    bool m_extra = false;
    friend class Document;
    friend class ValueFactory;
    friend class SchemaView;
    friend class detail::NativeDocumentFactory;
};

} // namespace tlps

namespace tlps
{

Result<Number, Diagnostic> as_number(const ValueView& value);

}

inline tlps::Result<tlps::Number, tlps::Diagnostic> tlps::as_number(const tlps::ValueView& value)
{
    return value.AsNumber();
}

#endif
