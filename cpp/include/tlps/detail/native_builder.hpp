#ifndef TLPS_DETAIL_NATIVE_BUILDER_HPP
#define TLPS_DETAIL_NATIVE_BUILDER_HPP

#include "tlps/document.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tlps::detail
{

struct NativeType
{
    std::string name;
    std::vector<NativeType> arguments;
};

struct NativeValue
{
    ValueKind kind = ValueKind::Null;
    bool boolean = false;
    std::string text;
    std::vector<NativeValue> children;
    std::vector<std::pair<std::string, NativeValue>> entries;
    std::string structName;
    std::string unionDiscriminator;
};

struct NativeField
{
    std::string name;
    NativeType type;
    std::optional<NativeValue> defaultValue;
};

struct NativeEnumMember
{
    std::string name;
    NativeValue value;
};

enum class NativeSchemaKind
{
    Alias,
    Struct,
    Enum
};

struct NativeSchema
{
    NativeSchemaKind kind = NativeSchemaKind::Alias;
    std::string name;
    NativeType type;
    std::string enumUnderlying;
    std::vector<NativeField> fields;
    std::vector<NativeEnumMember> enumMembers;
};

struct NativeDocument
{
    std::string valueName;
    NativeType valueType;
    NativeValue value;
    std::vector<NativeSchema> schemas;
    Limits limits;
};

Result<ValueView, Diagnostic> BuildNativeValue(NativeDocument document);

} // namespace tlps::detail

#endif
