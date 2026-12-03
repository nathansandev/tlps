#ifndef TLPS_SCHEMA_HPP
#define TLPS_SCHEMA_HPP

#include "tlps/value.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace tlps
{

namespace detail
{
struct Storage;
}

enum class TypeKind
{
    Unknown,
    Boolean,
    String,
    Number,
    Array,
    Map,
    Tuple,
    Struct,
    Alias,
    Enum,
    Union
};

class SchemaView
{
public:
    SchemaView() = default;
    std::string_view Name() const noexcept;
    TypeKind Kind() const noexcept;
    std::size_t FieldCount() const noexcept;
    std::string_view FieldName(std::size_t index) const noexcept;
    std::string FieldType(std::size_t index) const;
    bool FieldRequired(std::size_t index) const noexcept;
    bool FieldOptional(std::size_t index) const noexcept;
    bool FieldHasDefault(std::size_t index) const noexcept;
    std::optional<ValueView> FieldDefault(std::size_t index) const;
    SourceSpan FieldSpan(std::size_t index) const noexcept;
    std::string UnderlyingType() const;
    bool UnionRequiresDiscriminator() const noexcept;
    std::string_view DiscriminatorKey() const noexcept;
    std::size_t UnionBranchCount() const noexcept;
    std::string_view UnionBranchName(std::size_t index) const noexcept;
    std::string UnionBranchType(std::size_t index) const;
    SourceSpan UnionBranchSpan(std::size_t index) const noexcept;
    std::vector<std::string_view> UnionBranchPath(std::size_t index) const;
    std::size_t EnumMemberCount() const noexcept;
    std::string_view EnumMemberName(std::size_t index) const noexcept;
    std::string EnumMemberValue(std::size_t index) const;
    SourceSpan EnumMemberSpan(std::size_t index) const noexcept;
    SourceSpan Span() const noexcept;

private:
    SchemaView(std::shared_ptr<const detail::Storage> storage, std::size_t index);
    std::shared_ptr<const detail::Storage> m_storage;
    std::size_t m_index = 0;
    friend class Document;
};

} // namespace tlps

#endif
