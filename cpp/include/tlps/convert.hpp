#ifndef TLPS_CONVERT_HPP
#define TLPS_CONVERT_HPP

#include "tlps/document.hpp"
#include "tlps/detail/budget.hpp"
#include "tlps/detail/native_builder.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <cmath>
#include <optional>
#include <new>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace tlps
{

struct ConversionOptions
{
    Limits limits;
};

template <typename T> struct FieldTraits;

template <typename T> struct TupleTraits;

template <typename T> struct UnionTraits;

template <typename T> struct EnumTraits;

template <typename T> struct AliasTraits;

template <typename T> struct FieldOptions
{
    bool required = true;
    std::optional<T> defaultValue;
};

template <typename... Values> struct TupleTraits<std::tuple<Values...>>
{
    using TupleType = std::tuple<Values...>;
    static TupleType ToTuple(const TupleType& value)
    {
        return value;
    }
    static TupleType FromTuple(TupleType value)
    {
        return value;
    }
};

template <typename First, typename Second> struct TupleTraits<std::pair<First, Second>>
{
    using TupleType = std::tuple<First, Second>;
    static TupleType ToTuple(const std::pair<First, Second>& value)
    {
        return {value.first, value.second};
    }
    static std::pair<First, Second> FromTuple(TupleType value)
    {
        return {std::move(std::get<0>(value)), std::move(std::get<1>(value))};
    }
};

namespace detail
{

template <typename Owner, typename Member> struct FieldDescriptor
{
    std::string_view name;
    Member Owner::* member;
    bool required = true;
    std::optional<Member> defaultValue;
};

template <typename T> inline constexpr bool IsOptional = false;

template <typename T> inline constexpr bool IsOptional<std::optional<T>> = true;

template <typename T> struct OptionalValue;

template <typename T> struct OptionalValue<std::optional<T>>
{
    using Type = T;
};

template <typename T> inline constexpr bool IsVector = false;

template <typename T, typename Allocator> inline constexpr bool IsVector<std::vector<T, Allocator>> = true;

template <typename T> struct VectorValue;

template <typename T, typename Allocator> struct VectorValue<std::vector<T, Allocator>>
{
    using Type = T;
};

template <typename T> inline constexpr bool IsArray = false;

template <typename T, std::size_t Size> inline constexpr bool IsArray<std::array<T, Size>> = true;

template <typename T> struct ArrayValue;

template <typename T, std::size_t Size> struct ArrayValue<std::array<T, Size>>
{
    using Type = T;
    static constexpr std::size_t size = Size;
};

template <typename T> struct SequenceValue : ArrayValue<T>
{
};

template <typename T, typename Allocator> struct SequenceValue<std::vector<T, Allocator>>
{
    using Type = T;
};

template <typename T> inline constexpr bool IsMap = false;

template <typename Value, typename Compare, typename Allocator>
inline constexpr bool IsMap<std::map<std::string, Value, Compare, Allocator>> = true;

template <typename Value, typename Hash, typename Equal, typename Allocator>
inline constexpr bool IsMap<std::unordered_map<std::string, Value, Hash, Equal, Allocator>> = true;

template <typename T> struct MapValue;

template <typename Value, typename Compare, typename Allocator>
struct MapValue<std::map<std::string, Value, Compare, Allocator>>
{
    using Type = Value;
};

template <typename Value, typename Hash, typename Equal, typename Allocator>
struct MapValue<std::unordered_map<std::string, Value, Hash, Equal, Allocator>>
{
    using Type = Value;
};

template <typename T> inline constexpr bool IsVariant = false;

template <typename... Values> inline constexpr bool IsVariant<std::variant<Values...>> = true;

template <typename T>
inline constexpr bool EnumTraitsNumericOnly = []
{
    if constexpr (requires { EnumTraits<T>::NumericOnly; })
        return static_cast<bool>(EnumTraits<T>::NumericOnly);
    else
        return false;
}();

template <typename T>
inline constexpr bool HasEnumTraits
    = requires { EnumTraits<T>::Members(); } && (requires { EnumTraits<T>::Name(); } || EnumTraitsNumericOnly<T>);

template <typename T> inline constexpr bool HasNamedEnumTraits = HasEnumTraits<T> && !EnumTraitsNumericOnly<T>;

template <typename T>
inline constexpr bool HasAliasTraits = requires(const T& value) {
    typename AliasTraits<T>::Type;
    AliasTraits<T>::Name();
    AliasTraits<T>::ToUnderlying(value);
    AliasTraits<T>::FromUnderlying(std::declval<typename AliasTraits<T>::Type>());
};

template <typename T>
inline constexpr bool HasFieldTraits = requires { FieldTraits<T>::Fields(); } || requires { FieldTraits<T>::fields; };

template <typename T> decltype(auto) Fields()
{
    if constexpr (requires { FieldTraits<T>::Fields(); })
        return FieldTraits<T>::Fields();
    else
        return FieldTraits<T>::fields;
}

template <typename T> inline constexpr bool IsTupleLike = requires { typename std::tuple_size<T>::type; };

template <typename T>
inline constexpr bool HasTupleTraits = requires(const T& value) {
    typename TupleTraits<T>::TupleType;
    TupleTraits<T>::ToTuple(value);
};

template <typename T, bool = std::is_enum_v<T>> struct UnderlyingOrSelf
{
    using Type = T;
};

template <typename T> struct UnderlyingOrSelf<T, true>
{
    using Type = std::underlying_type_t<T>;
};

using ConversionBudget = CheckedBudget;

inline Diagnostic ConversionError(ErrorCode code, std::string message, SourceSpan span = {}, std::string path = {})
{
    Diagnostic error;
    error.code = code;
    error.message = std::move(message);
    error.span = span;
    error.path = std::move(path);
    return error;
}

inline bool IsContinuationByte(unsigned char value)
{
    return value >= 0x80U && value <= 0xbfU;
}

inline bool IsValidUtf8(std::string_view text)
{
    std::size_t index = 0;
    while (index < text.size())
    {
        const unsigned char first = static_cast<unsigned char>(text[index]);
        if (first <= 0x7fU)
        {
            ++index;
            continue;
        }
        if (first >= 0xc2U && first <= 0xdfU)
        {
            if (text.size() - index < 2 || !IsContinuationByte(static_cast<unsigned char>(text[index + 1])))
                return false;
            index += 2;
            continue;
        }
        if (first >= 0xe0U && first <= 0xefU)
        {
            if (text.size() - index < 3)
                return false;
            const unsigned char second = static_cast<unsigned char>(text[index + 1]);
            const unsigned char third = static_cast<unsigned char>(text[index + 2]);
            const bool validSecond = first == 0xe0U   ? second >= 0xa0U && second <= 0xbfU
                                     : first == 0xedU ? second >= 0x80U && second <= 0x9fU
                                                      : IsContinuationByte(second);
            if (!validSecond || !IsContinuationByte(third))
                return false;
            index += 3;
            continue;
        }
        if (first >= 0xf0U && first <= 0xf4U)
        {
            if (text.size() - index < 4)
                return false;
            const unsigned char second = static_cast<unsigned char>(text[index + 1]);
            const bool validSecond = first == 0xf0U   ? second >= 0x90U && second <= 0xbfU
                                     : first == 0xf4U ? second >= 0x80U && second <= 0x8fU
                                                      : IsContinuationByte(second);
            if (!validSecond || !IsContinuationByte(static_cast<unsigned char>(text[index + 2]))
                || !IsContinuationByte(static_cast<unsigned char>(text[index + 3])))
                return false;
            index += 4;
            continue;
        }
        return false;
    }
    return true;
}

inline std::optional<Diagnostic>
CheckNumberLimits(const Number& number, const ConversionBudget& budget, SourceSpan span)
{
    std::size_t digits = 0;
    const std::string_view lexeme = number.String();
    for (const char character : lexeme)
        if (character >= '0' && character <= '9')
            ++digits;
    if (const auto failure
        = budget.Check(BudgetResource::NumberDigits, digits, "maximum numeric digit count exceeded", span))
        return failure;
    const std::size_t exponentPosition = lexeme.find_first_of("eE");
    if (exponentPosition == std::string_view::npos)
        return std::nullopt;
    std::size_t exponent = 0;
    std::size_t index = exponentPosition + 1;
    if (index < lexeme.size() && (lexeme[index] == '+' || lexeme[index] == '-'))
        ++index;
    for (; index < lexeme.size(); ++index)
    {
        const char character = lexeme[index];
        if (character == '_')
            continue;
        if (character < '0' || character > '9')
            continue;
        const std::size_t digit = static_cast<std::size_t>(character - '0');
        if (exponent > std::numeric_limits<std::size_t>::max() / 10
            || (exponent == std::numeric_limits<std::size_t>::max() / 10
                && digit > std::numeric_limits<std::size_t>::max() % 10))
        {
            exponent = std::numeric_limits<std::size_t>::max();
            break;
        }
        exponent = exponent * 10 + digit;
    }
    return budget.Check(BudgetResource::NumberExponent, exponent, "maximum numeric exponent exceeded", span);
}

inline bool IsIdentifier(std::string_view name)
{
    if (name.empty())
        return false;
    const auto start
        = [](char value) { return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || value == '_'; };
    if (!start(name.front()))
        return false;
    for (const char value : name)
    {
        if (!start(value) && !(value >= '0' && value <= '9'))
            return false;
    }
    constexpr std::array<std::string_view, 23> unavailable
        = {"const", "struct", "type",   "enum",   "default", "true",    "false", "null",
           "any",   "bool",   "string", "number", "int8",    "int16",   "int32", "int64",
           "uint8", "uint16", "uint32", "uint64", "float32", "float64", "array"};
    if (std::find(unavailable.begin(), unavailable.end(), name) != unavailable.end())
        return false;
    return name != "map" && name != "tuple" && name != "optional";
}

inline bool Charge(ConversionBudget& budget, SourceSpan span)
{
    return !budget.Charge(BudgetResource::ValueNodes, 1, "maximum semantic value node count exceeded", span)
           && !budget.Charge(BudgetResource::ConversionNodes, 1, "maximum conversion node count exceeded", span);
}

inline bool ChargeArrayEntries(ConversionBudget& budget, std::size_t count)
{
    return !budget.Check(BudgetResource::ArrayEntries, count, "array conversion limit exceeded")
           && !budget.Charge(BudgetResource::TotalArrayEntries, count, "array conversion limit exceeded");
}

inline bool ChargeMapEntries(ConversionBudget& budget, std::size_t count, std::size_t keyBytes)
{
    return !budget.Check(BudgetResource::MapEntries, count, "map conversion limit exceeded")
           && !budget.Check(BudgetResource::KeyBytes, keyBytes, "object key conversion limit exceeded")
           && !budget.Charge(BudgetResource::TotalMapEntries, count, "map conversion limit exceeded");
}

struct NativeTypeContext
{
    std::vector<NativeSchema> schemas;
    std::vector<std::size_t> declarationOrder;
    std::unordered_map<std::type_index, std::size_t> schemaByType;
    std::unordered_set<std::size_t> completedSchemas;
    std::unordered_set<std::string> schemaNames;
    std::string reservedName;
    std::size_t generatedName = 0;
    bool fieldsAsMap = false;
    std::optional<Diagnostic> error;
};

template <typename T>
constexpr bool IsObjectAlternative = IsMap<std::remove_cvref_t<T>> || HasFieldTraits<std::remove_cvref_t<T>>;

template <typename Variant, std::size_t... Index>
constexpr std::size_t ObjectAlternativeCount(std::index_sequence<Index...>)
{
    return (std::size_t{0} + ... + (IsObjectAlternative<std::variant_alternative_t<Index, Variant>> ? 1U : 0U));
}

inline detail::NativeValue NativeScalar(ValueKind kind, std::string text = {}, bool boolean = false)
{
    detail::NativeValue value;
    value.kind = kind;
    value.text = std::move(text);
    value.boolean = boolean;
    return value;
}

inline detail::NativeType NativeTypeName(std::string name)
{
    return detail::NativeType{std::move(name), {}};
}

template <typename T> detail::NativeValue NativeNumber(T value)
{
    std::array<char, 128> buffer{};
    const auto encoded = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (encoded.ec != std::errc{})
        return NativeScalar(ValueKind::Number, "0");
    return NativeScalar(ValueKind::Number, std::string(buffer.data(), encoded.ptr));
}

template <typename T>
Result<detail::NativeValue, Diagnostic>
EncodeNative(const T& value, ConversionBudget& budget, NativeTypeContext& types);

template <typename T>
detail::NativeType BuildNativeType(ConversionBudget& budget, NativeTypeContext& context, std::size_t depth = 0);

inline std::string GeneratedSchemaName(NativeTypeContext& context, std::string_view prefix)
{
    std::string name;
    do
    {
        name = std::string(prefix) + std::to_string(context.generatedName++);
    } while (name == context.reservedName || context.schemaNames.contains(name));
    return name;
}

inline std::optional<std::size_t>
BeginSchema(NativeTypeContext& context, std::string name, detail::NativeSchemaKind kind)
{
    if (!IsIdentifier(name) || name == context.reservedName || !context.schemaNames.insert(name).second)
    {
        context.error = ConversionError(
            ErrorCode::InvalidDiscriminator, "native schema names must be unique non-reserved TLPS identifiers"
        );
        return std::nullopt;
    }
    const std::size_t index = context.schemas.size();
    detail::NativeSchema schema;
    schema.name = std::move(name);
    schema.kind = kind;
    context.schemas.push_back(std::move(schema));
    return index;
}

inline void CompleteSchema(NativeTypeContext& context, std::size_t index)
{
    if (context.completedSchemas.insert(index).second)
        context.declarationOrder.push_back(index);
}

template <typename Tuple, std::size_t... Index>
detail::NativeType
BuildTupleType(ConversionBudget& budget, NativeTypeContext& context, std::size_t depth, std::index_sequence<Index...>)
{
    detail::NativeType result = NativeTypeName("tuple");
    (result.arguments.push_back(BuildNativeType<std::tuple_element_t<Index, Tuple>>(budget, context, depth + 1)), ...);
    return result;
}

template <typename T>
detail::NativeType BuildNativeType(ConversionBudget& budget, NativeTypeContext& context, std::size_t depth)
{
    using U = std::remove_cvref_t<T>;
    if (context.error)
        return NativeTypeName("any");
    if (const auto failure = budget.Check(BudgetResource::TypeDepth, depth, "maximum conversion type depth exceeded"))
    {
        context.error = *failure;
        return NativeTypeName("any");
    }
    if (const auto failure = budget.Charge(BudgetResource::TypeNodes, 1, "maximum conversion type count exceeded"))
    {
        context.error = *failure;
        return NativeTypeName("any");
    }

    if constexpr (std::is_same_v<U, bool>)
        return NativeTypeName("bool");
    else if constexpr (std::is_same_v<U, std::string> || std::is_same_v<U, std::string_view>
                       || std::is_same_v<U, const char*> || std::is_same_v<U, char*>
                       || (std::is_array_v<U> && std::is_same_v<std::remove_cv_t<std::remove_extent_t<U>>, char>))
        return NativeTypeName("string");
    else if constexpr (std::is_integral_v<U> && std::is_signed_v<U>)
    {
        constexpr int bits = std::numeric_limits<U>::digits + 1;
        if constexpr (bits <= 8)
            return NativeTypeName("int8");
        else if constexpr (bits <= 16)
            return NativeTypeName("int16");
        else if constexpr (bits <= 32)
            return NativeTypeName("int32");
        else if constexpr (bits <= 64)
            return NativeTypeName("int64");
        else
            return NativeTypeName("number");
    }
    else if constexpr (std::is_integral_v<U> && std::is_unsigned_v<U>)
    {
        constexpr int bits = std::numeric_limits<U>::digits;
        if constexpr (bits <= 8)
            return NativeTypeName("uint8");
        else if constexpr (bits <= 16)
            return NativeTypeName("uint16");
        else if constexpr (bits <= 32)
            return NativeTypeName("uint32");
        else if constexpr (bits <= 64)
            return NativeTypeName("uint64");
        else
            return NativeTypeName("number");
    }
    else if constexpr (std::is_floating_point_v<U>)
    {
        if constexpr (sizeof(U) <= sizeof(float))
            return NativeTypeName("float32");
        else
            return NativeTypeName("float64");
    }
    else if constexpr (std::is_same_v<U, Number>)
        return NativeTypeName("number");
    else if constexpr (std::is_enum_v<U> && HasEnumTraits<U> && EnumTraitsNumericOnly<U>)
        return BuildNativeType<std::underlying_type_t<U>>(budget, context, depth + 1);
    else if constexpr (std::is_enum_v<U> && HasEnumTraits<U>)
    {
        const std::type_index typeIndex(typeid(U));
        const auto existing = context.schemaByType.find(typeIndex);
        if (existing != context.schemaByType.end())
            return NativeTypeName(context.schemas[existing->second].name);
        using Underlying = std::underlying_type_t<U>;
        const auto underlying = BuildNativeType<Underlying>(budget, context, depth + 1);
        if (context.error)
            return NativeTypeName("any");
        const std::string name(EnumTraits<U>::Name());
        const auto schemaIndex = BeginSchema(context, name, detail::NativeSchemaKind::Enum);
        if (!schemaIndex)
            return NativeTypeName("any");
        context.schemaByType.emplace(typeIndex, *schemaIndex);
        context.schemas[*schemaIndex].enumUnderlying = underlying.name;
        const auto members = EnumTraits<U>::Members();
        std::apply(
            [&](const auto&... member)
            {
                ((
                     [&]
                     {
                         const std::string memberName(member.first);
                         if (!IsIdentifier(memberName)
                             || std::any_of(
                                 context.schemas[*schemaIndex].enumMembers.begin(),
                                 context.schemas[*schemaIndex].enumMembers.end(),
                                 [&](const auto& current) { return current.name == memberName; }
                             ))
                         {
                             context.error = ConversionError(
                                 ErrorCode::InvalidDiscriminator,
                                 "enum member names must be unique non-reserved TLPS identifiers"
                             );
                             return;
                         }
                         context.schemas[*schemaIndex].enumMembers.push_back(
                             detail::NativeEnumMember{memberName, NativeNumber(static_cast<Underlying>(member.second))}
                         );
                     }()
                 ),
                 ...);
            },
            members
        );
        CompleteSchema(context, *schemaIndex);
        return NativeTypeName(name);
    }
    else if constexpr (std::is_enum_v<U>)
        return BuildNativeType<std::underlying_type_t<U>>(budget, context, depth + 1);
    else if constexpr (HasAliasTraits<U>)
    {
        const std::type_index typeIndex(typeid(U));
        const auto existing = context.schemaByType.find(typeIndex);
        if (existing != context.schemaByType.end())
            return NativeTypeName(context.schemas[existing->second].name);
        const auto schemaIndex
            = BeginSchema(context, std::string(AliasTraits<U>::Name()), detail::NativeSchemaKind::Alias);
        if (!schemaIndex)
            return NativeTypeName("any");
        context.schemaByType.emplace(typeIndex, *schemaIndex);
        context.schemas[*schemaIndex].type = BuildNativeType<typename AliasTraits<U>::Type>(budget, context, depth + 1);
        CompleteSchema(context, *schemaIndex);
        return NativeTypeName(context.schemas[*schemaIndex].name);
    }
    else if constexpr (HasFieldTraits<U>)
    {
        const std::type_index typeIndex(typeid(U));
        const auto existing = context.schemaByType.find(typeIndex);
        if (existing != context.schemaByType.end())
            return NativeTypeName(context.schemas[existing->second].name);
        const std::string name = []
        {
            if constexpr (requires { FieldTraits<U>::Name(); })
                return std::string(FieldTraits<U>::Name());
            else
                return std::string{};
        }();
        const auto schemaIndex = BeginSchema(
            context, name.empty() ? GeneratedSchemaName(context, "__tlps_generated_struct_") : name,
            detail::NativeSchemaKind::Struct
        );
        if (!schemaIndex)
            return NativeTypeName("any");
        context.schemaByType.emplace(typeIndex, *schemaIndex);
        const auto fields = Fields<U>();
        std::apply(
            [&](const auto&... field)
            {
                ((
                     [&]
                     {
                         using Member = std::remove_cvref_t<decltype(std::declval<U>().*(field.member))>;
                         detail::NativeType fieldType;
                         if constexpr (IsOptional<Member>)
                         {
                             using Element = typename OptionalValue<Member>::Type;
                             if (!field.required && !field.defaultValue)
                             {
                                 fieldType = NativeTypeName("optional");
                                 fieldType.arguments.push_back(BuildNativeType<Element>(budget, context, depth + 1));
                             }
                             else
                             {
                                 fieldType = NativeTypeName("union");
                                 fieldType.arguments.push_back(BuildNativeType<Element>(budget, context, depth + 1));
                                 fieldType.arguments.push_back(NativeTypeName("null"));
                             }
                         }
                         else
                         {
                             fieldType = BuildNativeType<Member>(budget, context, depth + 1);
                             if (!field.required && !field.defaultValue)
                             {
                                 fieldType = detail::NativeType{"optional", {std::move(fieldType)}};
                             }
                         }
                         detail::NativeField nativeField;
                         nativeField.name = std::string(field.name);
                         nativeField.type = std::move(fieldType);
                         if (field.defaultValue)
                         {
                             PathScope path(budget, field.name);
                             auto encoded = EncodeNative(*field.defaultValue, budget, context);
                             if (!encoded)
                                 context.error = encoded.Error();
                             else
                                 nativeField.defaultValue = std::move(encoded.Value());
                         }
                         context.schemas[*schemaIndex].fields.push_back(std::move(nativeField));
                     }()
                 ),
                 ...);
            },
            fields
        );
        CompleteSchema(context, *schemaIndex);
        return NativeTypeName(context.schemas[*schemaIndex].name);
    }
    else if constexpr (IsOptional<U>)
    {
        return detail::NativeType{
            "union",
            {BuildNativeType<typename OptionalValue<U>::Type>(budget, context, depth + 1), NativeTypeName("null")}
        };
    }
    else if constexpr (IsVector<U>)
        return detail::NativeType{
            "array", {BuildNativeType<typename VectorValue<U>::Type>(budget, context, depth + 1)}
        };
    else if constexpr (IsArray<U>)
        return detail::NativeType{"array", {BuildNativeType<typename ArrayValue<U>::Type>(budget, context, depth + 1)}};
    else if constexpr (IsMap<U>)
        return detail::NativeType{"map", {BuildNativeType<typename MapValue<U>::Type>(budget, context, depth + 1)}};
    else if constexpr (IsVariant<U>)
    {
        const std::type_index typeIndex(typeid(U));
        const auto existing = context.schemaByType.find(typeIndex);
        if (existing != context.schemaByType.end())
            return NativeTypeName(context.schemas[existing->second].name);
        const std::string unionName = GeneratedSchemaName(context, "__tlps_generated_union_");
        const auto schemaIndex = BeginSchema(context, unionName, detail::NativeSchemaKind::Alias);
        if (!schemaIndex)
            return NativeTypeName("any");
        context.schemaByType.emplace(typeIndex, *schemaIndex);
        constexpr std::size_t count = std::variant_size_v<U>;
        detail::NativeType unionType = NativeTypeName("union");
        std::vector<std::string> branchNames;
        branchNames.reserve(count);
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::string branchName = UnionTraits<U>::BranchName(index);
            if (!IsIdentifier(branchName) || branchName == context.reservedName
                || context.schemaNames.contains(branchName))
            {
                context.error = ConversionError(
                    ErrorCode::InvalidDiscriminator, "union branch labels must be unique non-reserved TLPS identifiers"
                );
                break;
            }
            detail::NativeType branchType;
            [&]<std::size_t... Index>(std::index_sequence<Index...>)
            {
                ((index == Index
                      ? (
                            [&]
                            {
                                using Alternative = std::variant_alternative_t<Index, U>;
                                if constexpr (HasFieldTraits<Alternative>)
                                {
                                    constexpr std::size_t fields
                                        = std::tuple_size_v<std::remove_cvref_t<decltype(Fields<Alternative>())>>;
                                    branchType
                                        = detail::NativeType{"map", {NativeTypeName(fields == 0 ? "null" : "any")}};
                                }
                                else
                                    branchType = BuildNativeType<Alternative>(budget, context, depth + 1);
                            }(),
                            void()
                        )
                      : void()),
                 ...);
            }(std::make_index_sequence<count>{});
            if (context.error)
                break;
            const auto branchIndex = BeginSchema(context, branchName, detail::NativeSchemaKind::Alias);
            if (!branchIndex)
                break;
            context.schemas[*branchIndex].type = std::move(branchType);
            CompleteSchema(context, *branchIndex);
            unionType.arguments.push_back(NativeTypeName(branchName));
            branchNames.push_back(branchName);
        }
        if constexpr (count == 1)
            if (!branchNames.empty())
                unionType = NativeTypeName(branchNames.front());
        context.schemas[*schemaIndex].type = std::move(unionType);
        CompleteSchema(context, *schemaIndex);
        return NativeTypeName(unionName);
    }
    else if constexpr (HasTupleTraits<U>)
    {
        using Tuple = typename TupleTraits<U>::TupleType;
        return BuildTupleType<Tuple>(budget, context, depth + 1, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
    }
    else if constexpr (IsTupleLike<U>)
        return BuildTupleType<U>(budget, context, depth + 1, std::make_index_sequence<std::tuple_size_v<U>>{});
    else
        return NativeTypeName("any");
}

template <typename Tuple, std::size_t... Index>
Result<detail::NativeValue, Diagnostic>
EncodeTuple(const Tuple& value, ConversionBudget& budget, NativeTypeContext& types, std::index_sequence<Index...>)
{
    if (!ChargeArrayEntries(budget, sizeof...(Index)))
        return Result<detail::NativeValue, Diagnostic>::Failure(
            ConversionError(ErrorCode::InputLimit, "array conversion limit exceeded", {}, budget.path)
        );
    detail::NativeValue result = NativeScalar(ValueKind::Array);
    result.children.reserve(sizeof...(Index));
    Diagnostic error;
    bool failed = false;
    ((
         [&]
         {
             if (failed)
                 return;
             const PathScope path(budget, std::to_string(Index));
             auto encoded = EncodeNative(std::get<Index>(value), budget, types);
             if (!encoded)
             {
                 error = encoded.Error();
                 failed = true;
                 return;
             }
             result.children.push_back(std::move(encoded.Value()));
         }()
     ),
     ...);
    if (failed)
        return Result<detail::NativeValue, Diagnostic>::Failure(std::move(error));
    return Result<detail::NativeValue, Diagnostic>::Success(std::move(result));
}

template <typename T>
Result<detail::NativeValue, Diagnostic> EncodeFields(const T& value, ConversionBudget& budget, NativeTypeContext& types)
{
    const auto fields = Fields<T>();
    constexpr std::size_t fieldCount = std::tuple_size_v<std::remove_cvref_t<decltype(fields)>>;
    std::size_t keyBytes = 0;
    bool keyBytesExceeded = false;
    std::apply(
        [&](const auto&... field)
        {
            ((
                 [&]
                 {
                     if (budget.Check(
                             BudgetResource::StringBytes, field.name.size(), "struct field conversion limit exceeded"
                         )
                         || budget.CheckCombined(
                             BudgetResource::KeyBytes, keyBytes, field.name.size(),
                             "object key conversion limit exceeded"
                         ))
                         keyBytesExceeded = true;
                     else
                         keyBytes += field.name.size();
                 }()
             ),
             ...);
        },
        fields
    );
    if (budget.Check(BudgetResource::StructFields, fieldCount, "struct field conversion limit exceeded")
        || keyBytesExceeded || !ChargeMapEntries(budget, fieldCount, keyBytes))
        return Result<detail::NativeValue, Diagnostic>::Failure(
            ConversionError(ErrorCode::InputLimit, "struct field conversion limit exceeded", {}, budget.path)
        );

    detail::NativeValue result = NativeScalar(ValueKind::Object);
    if (!types.fieldsAsMap)
    {
        const auto type = types.schemaByType.find(std::type_index(typeid(std::remove_cvref_t<T>)));
        if (type == types.schemaByType.end())
            return Result<detail::NativeValue, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "native struct schema was not registered", {}, budget.path)
            );
        result.structName = types.schemas[type->second].name;
    }
    Diagnostic error;
    bool failed = false;
    std::apply(
        [&](const auto&... field)
        {
            ((
                 [&]
                 {
                     if (failed)
                         return;
                     using Member = std::remove_cvref_t<decltype(value.*(field.member))>;
                     const PathScope path(budget, field.name);
                     if constexpr (requires { (value.*(field.member)) == *field.defaultValue; })
                     {
                         if (field.defaultValue && (value.*(field.member)) == *field.defaultValue)
                             return;
                     }
                     if constexpr (std::is_default_constructible_v<Member>
                                   && requires { (value.*(field.member)) == Member{}; })
                     {
                         if (!field.required && !field.defaultValue && (value.*(field.member)) == Member{})
                             return;
                     }
                     if constexpr (IsOptional<Member>)
                     {
                         if (!field.required && !field.defaultValue && !(value.*(field.member)))
                             return;
                         if (value.*(field.member))
                         {
                             auto encoded = EncodeNative(*(value.*(field.member)), budget, types);
                             if (!encoded)
                             {
                                 error = encoded.Error();
                                 failed = true;
                                 return;
                             }
                             result.entries.emplace_back(std::string(field.name), std::move(encoded.Value()));
                             return;
                         }
                         auto encoded = EncodeNative(value.*(field.member), budget, types);
                         if (!encoded)
                         {
                             error = encoded.Error();
                             failed = true;
                             return;
                         }
                         result.entries.emplace_back(std::string(field.name), std::move(encoded.Value()));
                     }
                     else
                     {
                         auto encoded = EncodeNative(value.*(field.member), budget, types);
                         if (!encoded)
                         {
                             error = encoded.Error();
                             failed = true;
                             return;
                         }
                         result.entries.emplace_back(std::string(field.name), std::move(encoded.Value()));
                     }
                 }()
             ),
             ...);
        },
        fields
    );
    if (failed)
        return Result<detail::NativeValue, Diagnostic>::Failure(std::move(error));
    return Result<detail::NativeValue, Diagnostic>::Success(std::move(result));
}

template <typename T>
Result<detail::NativeValue, Diagnostic> EncodeNative(const T& value, ConversionBudget& budget, NativeTypeContext& types)
{
    DepthScope depth(budget, {}, "maximum value depth exceeded");
    if (!depth.Entered())
        return Result<detail::NativeValue, Diagnostic>::Failure(depth.Error());
    try
    {
        using U = std::remove_cvref_t<T>;
        if (!Charge(budget, {}))
            return Result<detail::NativeValue, Diagnostic>::Failure(
                ConversionError(ErrorCode::ValueLimit, "maximum conversion node count exceeded", {}, budget.path)
            );
        if constexpr (std::is_same_v<U, bool>)
            return Result<detail::NativeValue, Diagnostic>::Success(NativeScalar(ValueKind::Boolean, {}, value));
        else if constexpr (std::is_same_v<U, std::string> || std::is_same_v<U, std::string_view>)
        {
            if (!IsValidUtf8(value))
                return Result<detail::NativeValue, Diagnostic>::Failure(
                    ConversionError(ErrorCode::InvalidUtf8, "native string is not valid UTF-8", {}, budget.path)
                );
            if (const auto failure
                = budget.Check(BudgetResource::StringBytes, value.size(), "string conversion limit exceeded"))
                return Result<detail::NativeValue, Diagnostic>::Failure(*failure);
            return Result<detail::NativeValue, Diagnostic>::Success(NativeScalar(ValueKind::String, std::string(value))
            );
        }
        else if constexpr (std::is_same_v<U, const char*> || std::is_same_v<U, char*>)
        {
            const std::string_view text = value == nullptr ? std::string_view{} : std::string_view(value);
            if (!IsValidUtf8(text))
                return Result<detail::NativeValue, Diagnostic>::Failure(
                    ConversionError(ErrorCode::InvalidUtf8, "native string is not valid UTF-8", {}, budget.path)
                );
            if (const auto failure
                = budget.Check(BudgetResource::StringBytes, text.size(), "string conversion limit exceeded"))
                return Result<detail::NativeValue, Diagnostic>::Failure(*failure);
            return Result<detail::NativeValue, Diagnostic>::Success(NativeScalar(ValueKind::String, std::string(text)));
        }
        else if constexpr (std::is_array_v<U> && std::is_same_v<std::remove_cv_t<std::remove_extent_t<U>>, char>)
        {
            const std::string_view text(value);
            if (!IsValidUtf8(text))
                return Result<detail::NativeValue, Diagnostic>::Failure(
                    ConversionError(ErrorCode::InvalidUtf8, "native string is not valid UTF-8", {}, budget.path)
                );
            if (const auto failure
                = budget.Check(BudgetResource::StringBytes, text.size(), "string conversion limit exceeded"))
                return Result<detail::NativeValue, Diagnostic>::Failure(*failure);
            return Result<detail::NativeValue, Diagnostic>::Success(NativeScalar(ValueKind::String, std::string(text)));
        }
        else if constexpr (std::is_integral_v<U> || std::is_enum_v<U>)
        {
            if constexpr (std::is_enum_v<U> && HasEnumTraits<U>)
            {
                bool found = false;
                std::apply(
                    [&](const auto&... member) { ((found = found || static_cast<U>(member.second) == value), ...); },
                    EnumTraits<U>::Members()
                );
                if (!found)
                    return Result<detail::NativeValue, Diagnostic>::Failure(
                        ConversionError(ErrorCode::TypeMismatch, "value is not a declared enum member", {}, budget.path)
                    );
            }
            using N = typename UnderlyingOrSelf<U>::Type;
            return Result<detail::NativeValue, Diagnostic>::Success(NativeNumber(static_cast<N>(value)));
        }
        else if constexpr (std::is_same_v<U, Number>)
        {
            const auto parsed = Number::Parse(value.Canonical());
            if (!parsed)
                return Result<detail::NativeValue, Diagnostic>::Failure(parsed.Error());
            if (const auto failure = CheckNumberLimits(parsed.Value(), budget, {}))
                return Result<detail::NativeValue, Diagnostic>::Failure(*failure);
            return Result<detail::NativeValue, Diagnostic>::Success(NativeScalar(ValueKind::Number, value.Canonical()));
        }
        else if constexpr (std::is_floating_point_v<U>)
        {
            if (!std::isfinite(value))
                return Result<detail::NativeValue, Diagnostic>::Failure(ConversionError(
                    ErrorCode::NumericRange, "non-finite floating-point value is not representable", {}, budget.path
                ));
            std::array<char, 128> buffer{};
            const auto encoded
                = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::general);
            if (encoded.ec != std::errc{})
                return Result<detail::NativeValue, Diagnostic>::Failure(ConversionError(
                    ErrorCode::NumericRange, "floating-point value cannot be formatted", {}, budget.path
                ));
            return Result<detail::NativeValue, Diagnostic>::Success(
                NativeScalar(ValueKind::Number, std::string(buffer.data(), encoded.ptr))
            );
        }
        else if constexpr (IsOptional<U>)
        {
            if (!value)
                return Result<detail::NativeValue, Diagnostic>::Success(NativeScalar(ValueKind::Null));
            return EncodeNative(*value, budget, types);
        }
        else if constexpr (HasAliasTraits<U>)
            return EncodeNative(AliasTraits<U>::ToUnderlying(value), budget, types);
        else if constexpr (IsVector<U> || IsArray<U>)
        {
            if (!ChargeArrayEntries(budget, value.size()))
                return Result<detail::NativeValue, Diagnostic>::Failure(
                    ConversionError(ErrorCode::InputLimit, "array conversion limit exceeded", {}, budget.path)
                );
            detail::NativeValue result = NativeScalar(ValueKind::Array);
            result.children.reserve(value.size());
            std::size_t index = 0;
            for (const auto& item : value)
            {
                const PathScope path(budget, std::to_string(index++));
                using Element = typename SequenceValue<U>::Type;
                Result<detail::NativeValue, Diagnostic> encoded = [&]
                {
                    if constexpr (std::is_same_v<Element, bool>)
                    {
                        const bool nativeItem = static_cast<bool>(item);
                        return EncodeNative(nativeItem, budget, types);
                    }
                    else
                        return EncodeNative(item, budget, types);
                }();
                if (!encoded)
                    return encoded;
                result.children.push_back(std::move(encoded.Value()));
            }
            return Result<detail::NativeValue, Diagnostic>::Success(std::move(result));
        }
        else if constexpr (IsMap<U>)
        {
            std::size_t keyBytes = 0;
            for (const auto& entry : value)
            {
                const PathScope path(budget, entry.first);
                if (!IsValidUtf8(entry.first))
                    return Result<detail::NativeValue, Diagnostic>::Failure(
                        ConversionError(ErrorCode::InvalidUtf8, "native object key is not valid UTF-8", {}, budget.path)
                    );
                if (const auto failure = budget.Check(
                        BudgetResource::StringBytes, entry.first.size(), "object key conversion limit exceeded"
                    ))
                    return Result<detail::NativeValue, Diagnostic>::Failure(*failure);
                if (const auto failure = budget.CheckCombined(
                        BudgetResource::KeyBytes, keyBytes, entry.first.size(), "object key conversion limit exceeded"
                    ))
                    return Result<detail::NativeValue, Diagnostic>::Failure(*failure);
                keyBytes += entry.first.size();
            }
            if (!ChargeMapEntries(budget, value.size(), keyBytes))
                return Result<detail::NativeValue, Diagnostic>::Failure(
                    ConversionError(ErrorCode::InputLimit, "map conversion limit exceeded", {}, budget.path)
                );
            std::vector<const typename U::value_type*> entries;
            entries.reserve(value.size());
            for (const auto& entry : value)
                entries.push_back(&entry);
            std::sort(
                entries.begin(), entries.end(),
                [](const auto* left, const auto* right) { return left->first < right->first; }
            );
            detail::NativeValue result = NativeScalar(ValueKind::Object);
            result.entries.reserve(entries.size());
            for (const auto* entry : entries)
            {
                const PathScope path(budget, entry->first);
                auto encoded = EncodeNative(entry->second, budget, types);
                if (!encoded)
                    return encoded;
                result.entries.emplace_back(entry->first, std::move(encoded.Value()));
            }
            return Result<detail::NativeValue, Diagnostic>::Success(std::move(result));
        }
        else if constexpr (IsVariant<U>)
        {
            const std::size_t objectAlternatives
                = ObjectAlternativeCount<U>(std::make_index_sequence<std::variant_size_v<U>>{});
            const bool requiresDiscriminator = objectAlternatives > 1;
            Result<detail::NativeValue, Diagnostic> encoded = std::visit(
                [&](const auto& active)
                {
                    using Alternative = std::remove_cvref_t<decltype(active)>;
                    const bool previousFieldsAsMap = types.fieldsAsMap;
                    if constexpr (HasFieldTraits<Alternative>)
                        types.fieldsAsMap = true;
                    auto result = EncodeNative(active, budget, types);
                    types.fieldsAsMap = previousFieldsAsMap;
                    return result;
                },
                value
            );
            if (!encoded)
                return encoded;
            const std::size_t selected = value.index();
            bool selectedObject = false;
            [&]<std::size_t... Index>(std::index_sequence<Index...>)
            {
                ((selected == Index
                      ? (selectedObject = IsObjectAlternative<std::variant_alternative_t<Index, U>>, void())
                      : void()),
                 ...);
            }(std::make_index_sequence<std::variant_size_v<U>>{});
            if (requiresDiscriminator && selectedObject)
            {
                const auto branch = UnionTraits<U>::BranchName(selected);
                if (encoded.Value().kind != ValueKind::Object)
                    return Result<detail::NativeValue, Diagnostic>::Failure(ConversionError(
                        ErrorCode::TypeMismatch, "object union alternative did not encode as an object", {}, budget.path
                    ));
                encoded.Value().unionDiscriminator = branch;
            }
            return encoded;
        }
        else if constexpr (HasFieldTraits<U>)
            return EncodeFields(value, budget, types);
        else if constexpr (HasTupleTraits<U>)
        {
            const auto tuple = TupleTraits<U>::ToTuple(value);
            using Tuple = typename TupleTraits<U>::TupleType;
            return EncodeTuple(tuple, budget, types, std::make_index_sequence<std::tuple_size_v<Tuple>>{});
        }
        else if constexpr (IsTupleLike<U>)
            return EncodeTuple(value, budget, types, std::make_index_sequence<std::tuple_size_v<U>>{});
        else
            return Result<detail::NativeValue, Diagnostic>::Failure(ConversionError(
                ErrorCode::TypeMismatch, "no TLPS conversion is defined for this C++ type", {}, budget.path
            ));
    }
    catch (const std::bad_alloc&)
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        return Result<detail::NativeValue, Diagnostic>::Failure(ConversionError(
            ErrorCode::ConversionFailure, std::string("user conversion customization failed: ") + exception.what(), {},
            budget.path
        ));
    }
    catch (...)
    {
        return Result<detail::NativeValue, Diagnostic>::Failure(
            ConversionError(ErrorCode::ConversionFailure, "user conversion customization failed", {}, budget.path)
        );
    }
}

template <typename T> Result<T, Diagnostic> DecodeNative(ValueView value, ConversionBudget& budget);

template <typename T> Result<T, Diagnostic> DecodeNativeImpl(ValueView value, ConversionBudget& budget);

template <typename T> Result<T, Diagnostic> DecodeNative(ValueView value, ConversionBudget& budget)
{
    DepthScope depth(budget, value.Span(), "maximum value depth exceeded");
    if (!depth.Entered())
        return Result<T, Diagnostic>::Failure(depth.Error());
    try
    {
        auto result = DecodeNativeImpl<T>(value, budget);
        if (!result && result.Error().path.empty())
            result.Error().path = budget.path;
        return result;
    }
    catch (const std::bad_alloc&)
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        return Result<T, Diagnostic>::Failure(ConversionError(
            ErrorCode::ConversionFailure, std::string("user conversion customization failed: ") + exception.what(),
            value.Span(), budget.path
        ));
    }
    catch (...)
    {
        return Result<T, Diagnostic>::Failure(ConversionError(
            ErrorCode::ConversionFailure, "user conversion customization failed", value.Span(), budget.path
        ));
    }
}

template <typename Variant, std::size_t Index = 0>
Result<Variant, Diagnostic> DecodeVariantIndex(std::size_t selected, ValueView value, ConversionBudget& budget)
{
    if constexpr (Index >= std::variant_size_v<Variant>)
    {
        return Result<Variant, Diagnostic>::Failure(
            ConversionError(ErrorCode::TypeMismatch, "union branch label is not declared", value.Span())
        );
    }
    else
    {
        if (Index == selected)
        {
            using Alternative = std::variant_alternative_t<Index, Variant>;
            const PathScope path(budget, std::to_string(Index));
            auto converted = DecodeNative<Alternative>(value, budget);
            if (!converted)
                return Result<Variant, Diagnostic>::Failure(converted.Error());
            return Result<Variant, Diagnostic>::Success(
                Variant(std::in_place_index<Index>, std::move(converted.Value()))
            );
        }
        return DecodeVariantIndex<Variant, Index + 1>(selected, value, budget);
    }
}

template <typename Variant, std::size_t Index = 0> std::optional<std::size_t> VariantBranchIndex(std::string_view label)
{
    if constexpr (Index >= std::variant_size_v<Variant>)
        return std::nullopt;
    else
    {
        if (UnionTraits<Variant>::BranchName(Index) == label)
            return Index;
        return VariantBranchIndex<Variant, Index + 1>(label);
    }
}

template <typename T, std::size_t Index = 0>
bool DecodeFields(ValueView value, T& result, ConversionBudget& budget, Diagnostic& error)
{
    using FieldsType = std::remove_cvref_t<decltype(Fields<T>())>;
    constexpr std::size_t count = std::tuple_size_v<FieldsType>;
    if constexpr (Index == count)
        return true;
    else
    {
        const auto fields = Fields<T>();
        const auto& descriptor = std::get<Index>(fields);
        const PathScope path(budget, descriptor.name);
        auto child = value.Find(descriptor.name);
        if (!child)
        {
            if (descriptor.defaultValue)
            {
                result.*(descriptor.member) = *descriptor.defaultValue;
                return DecodeFields<T, Index + 1>(value, result, budget, error);
            }
            if (!descriptor.required)
                return DecodeFields<T, Index + 1>(value, result, budget, error);
            error = ConversionError(
                ErrorCode::MissingField, "missing required C++ field: " + std::string(descriptor.name), value.Span(),
                budget.path
            );
            return false;
        }
        using Member = std::remove_cvref_t<decltype(result.*(descriptor.member))>;
        auto converted = DecodeNative<Member>(*child, budget);
        if (!converted)
        {
            error = converted.Error();
            return false;
        }
        result.*(descriptor.member) = std::move(converted.Value());
        return DecodeFields<T, Index + 1>(value, result, budget, error);
    }
}

template <typename T, typename Tuple, std::size_t Index = 0>
bool DecodeTuple(ValueView value, Tuple& result, ConversionBudget& budget, Diagnostic& error)
{
    constexpr std::size_t count = std::tuple_size_v<Tuple>;
    if constexpr (Index == count)
        return true;
    else
    {
        const PathScope path(budget, std::to_string(Index));
        auto child = value.At(Index);
        if (!child)
        {
            error = ConversionError(
                ErrorCode::TypeMismatch, "tuple length does not match C++ type", value.Span(), budget.path
            );
            return false;
        }
        using Element = std::tuple_element_t<Index, Tuple>;
        auto converted = DecodeNative<Element>(child.Value(), budget);
        if (!converted)
        {
            error = converted.Error();
            return false;
        }
        std::get<Index>(result) = std::move(converted.Value());
        return DecodeTuple<T, Tuple, Index + 1>(value, result, budget, error);
    }
}

template <typename T, std::size_t Index = 0> bool HasFieldName(std::string_view name)
{
    using FieldsType = std::remove_cvref_t<decltype(Fields<T>())>;
    constexpr std::size_t count = std::tuple_size_v<FieldsType>;
    if constexpr (Index == count)
        return false;
    else
    {
        if (std::get<Index>(Fields<T>()).name == name)
            return true;
        return HasFieldName<T, Index + 1>(name);
    }
}

template <typename T> Result<T, Diagnostic> DecodeNativeImpl(ValueView value, ConversionBudget& budget)
{
    using U = std::remove_cvref_t<T>;
    if (!Charge(budget, value.Span()))
        return Result<T, Diagnostic>::Failure(
            ConversionError(ErrorCode::ValueLimit, "maximum conversion node count exceeded", value.Span())
        );
    if constexpr (std::is_same_v<U, bool>)
    {
        const auto converted = value.AsBool();
        if (!converted)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not boolean", value.Span())
            );
        return Result<T, Diagnostic>::Success(static_cast<T>(converted.Value()));
    }
    else if constexpr (std::is_same_v<U, std::string>)
    {
        const auto converted = value.AsString();
        if (!converted)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not a string", value.Span())
            );
        if (const auto failure = budget.Check(
                BudgetResource::StringBytes, converted.Value().size(), "string conversion limit exceeded", value.Span()
            ))
            return Result<T, Diagnostic>::Failure(*failure);
        return Result<T, Diagnostic>::Success(std::string(converted.Value()));
    }
    else if constexpr (std::is_same_v<U, Number>)
    {
        const auto number = value.AsNumber();
        if (!number)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not a number", value.Span())
            );
        if (const auto failure = CheckNumberLimits(number.Value(), budget, value.Span()))
            return Result<T, Diagnostic>::Failure(*failure);
        return Result<T, Diagnostic>::Success(number.Value());
    }
    else if constexpr (std::is_integral_v<U> && std::is_signed_v<U>)
    {
        const auto number = value.AsNumber();
        if (!number)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not a number", value.Span())
            );
        if (const auto failure = CheckNumberLimits(number.Value(), budget, value.Span()))
            return Result<T, Diagnostic>::Failure(*failure);
        const auto converted = number.Value().Int64();
        if (!converted || converted.Value() < static_cast<std::int64_t>(std::numeric_limits<U>::lowest())
            || converted.Value() > static_cast<std::int64_t>(std::numeric_limits<U>::max()))
            return Result<T, Diagnostic>::Failure(ConversionError(
                ErrorCode::NumericRange, "number is outside the requested signed integer range", value.Span()
            ));
        return Result<T, Diagnostic>::Success(static_cast<T>(converted.Value()));
    }
    else if constexpr (std::is_integral_v<U> && std::is_unsigned_v<U>)
    {
        const auto number = value.AsNumber();
        if (!number)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not a number", value.Span())
            );
        if (const auto failure = CheckNumberLimits(number.Value(), budget, value.Span()))
            return Result<T, Diagnostic>::Failure(*failure);
        const auto converted = number.Value().Uint64();
        if (!converted || converted.Value() > static_cast<std::uint64_t>(std::numeric_limits<U>::max()))
            return Result<T, Diagnostic>::Failure(ConversionError(
                ErrorCode::NumericRange, "number is outside the requested unsigned integer range", value.Span()
            ));
        return Result<T, Diagnostic>::Success(static_cast<T>(converted.Value()));
    }
    else if constexpr (std::is_enum_v<U>)
    {
        using Underlying = std::underlying_type_t<U>;
        auto converted = DecodeNative<Underlying>(value, budget);
        if (!converted)
            return Result<T, Diagnostic>::Failure(converted.Error());
        if constexpr (HasEnumTraits<U>)
        {
            bool found = false;
            std::apply(
                [&](const auto&... member)
                { ((found = found || static_cast<Underlying>(member.second) == converted.Value()), ...); },
                EnumTraits<U>::Members()
            );
            if (!found)
                return Result<T, Diagnostic>::Failure(
                    ConversionError(ErrorCode::TypeMismatch, "number is not a declared enum member", value.Span())
                );
        }
        return Result<T, Diagnostic>::Success(static_cast<U>(converted.Value()));
    }
    else if constexpr (std::is_floating_point_v<U>)
    {
        const auto number = value.AsNumber();
        if (!number)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not a number", value.Span())
            );
        if (const auto failure = CheckNumberLimits(number.Value(), budget, value.Span()))
            return Result<T, Diagnostic>::Failure(*failure);
        const auto converted = number.Value().Float64();
        if (!converted || converted.Value() > static_cast<double>(std::numeric_limits<U>::max())
            || converted.Value() < -static_cast<double>(std::numeric_limits<U>::max()))
            return Result<T, Diagnostic>::Failure(ConversionError(
                ErrorCode::NumericRange, "number is outside the requested floating-point range", value.Span()
            ));
        const T narrowed = static_cast<T>(converted.Value());
        if (!std::isfinite(narrowed))
            return Result<T, Diagnostic>::Failure(ConversionError(
                ErrorCode::NumericRange, "number is outside the requested floating-point range", value.Span()
            ));
        return Result<T, Diagnostic>::Success(narrowed);
    }
    else if constexpr (IsOptional<U>)
    {
        if (value.Kind() == ValueKind::Null)
            return Result<T, Diagnostic>::Success(std::nullopt);
        using Element = typename OptionalValue<U>::Type;
        auto converted = DecodeNative<Element>(value, budget);
        if (!converted)
            return Result<T, Diagnostic>::Failure(converted.Error());
        return Result<T, Diagnostic>::Success(T(std::move(converted.Value())));
    }
    else if constexpr (HasAliasTraits<U>)
    {
        using Underlying = typename AliasTraits<U>::Type;
        auto converted = DecodeNative<Underlying>(value, budget);
        if (!converted)
            return Result<T, Diagnostic>::Failure(converted.Error());
        return Result<T, Diagnostic>::Success(AliasTraits<U>::FromUnderlying(std::move(converted.Value())));
    }
    else if constexpr (IsVector<U>)
    {
        if (value.Kind() != ValueKind::Array)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not an array", value.Span())
            );
        if (!ChargeArrayEntries(budget, value.Size()))
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::InputLimit, "array conversion limit exceeded", value.Span())
            );
        using Element = typename VectorValue<U>::Type;
        T result;
        result.reserve(value.Size());
        for (std::size_t index = 0; index < value.Size(); ++index)
        {
            const PathScope path(budget, std::to_string(index));
            auto child = value.At(index);
            if (!child)
                return Result<T, Diagnostic>::Failure(child.Error());
            auto converted = DecodeNative<Element>(child.Value(), budget);
            if (!converted)
                return Result<T, Diagnostic>::Failure(converted.Error());
            result.push_back(std::move(converted.Value()));
        }
        return Result<T, Diagnostic>::Success(std::move(result));
    }
    else if constexpr (IsArray<U>)
    {
        constexpr std::size_t count = ArrayValue<U>::size;
        if (value.Kind() != ValueKind::Array || value.Size() != count)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "array length does not match C++ type", value.Span())
            );
        if (!ChargeArrayEntries(budget, count))
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::InputLimit, "array conversion limit exceeded", value.Span())
            );
        using Element = typename ArrayValue<U>::Type;
        T result{};
        for (std::size_t index = 0; index < count; ++index)
        {
            const PathScope path(budget, std::to_string(index));
            auto child = value.At(index);
            if (!child)
                return Result<T, Diagnostic>::Failure(child.Error());
            auto converted = DecodeNative<Element>(child.Value(), budget);
            if (!converted)
                return Result<T, Diagnostic>::Failure(converted.Error());
            result[index] = std::move(converted.Value());
        }
        return Result<T, Diagnostic>::Success(std::move(result));
    }
    else if constexpr (IsMap<U>)
    {
        if (value.Kind() != ValueKind::Object)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not an object", value.Span())
            );
        const auto keys = value.Keys();
        std::size_t keyBytes = 0;
        for (const auto key : keys)
        {
            const PathScope path(budget, key);
            if (const auto failure = budget.Check(
                    BudgetResource::StringBytes, key.size(), "object key conversion limit exceeded", value.Span()
                ))
                return Result<T, Diagnostic>::Failure(*failure);
            if (const auto failure = budget.CheckCombined(
                    BudgetResource::KeyBytes, keyBytes, key.size(), "object key conversion limit exceeded", value.Span()
                ))
                return Result<T, Diagnostic>::Failure(*failure);
            keyBytes += key.size();
        }
        if (!ChargeMapEntries(budget, value.Size(), keyBytes))
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::InputLimit, "map conversion limit exceeded", value.Span())
            );
        using Element = typename MapValue<U>::Type;
        T result;
        for (std::size_t index = 0; index < value.Size(); ++index)
        {
            auto entry = value.EntryAt(index);
            if (!entry)
                return Result<T, Diagnostic>::Failure(entry.Error());
            const PathScope path(budget, entry.Value().first);
            auto converted = DecodeNative<Element>(entry.Value().second, budget);
            if (!converted)
                return Result<T, Diagnostic>::Failure(converted.Error());
            result.emplace(std::string(entry.Value().first), std::move(converted.Value()));
        }
        return Result<T, Diagnostic>::Success(std::move(result));
    }
    else if constexpr (IsVariant<U>)
    {
        std::string_view branch = value.UnionDiscriminator();
        if (branch.empty())
            branch = value.UnionBranch();
        if (!branch.empty())
        {
            const auto selected = VariantBranchIndex<U>(branch);
            if (!selected)
                return Result<T, Diagnostic>::Failure(
                    ConversionError(ErrorCode::UnknownDiscriminator, "union branch label is not declared", value.Span())
                );
            return DecodeVariantIndex<U>(*selected, value, budget);
        }
        std::optional<U> match;
        std::size_t matches = 0;
        Diagnostic lastError
            = ConversionError(ErrorCode::TypeMismatch, "value does not match a union branch", value.Span());
        [&]<std::size_t... Index>(std::index_sequence<Index...>)
        {
            ((
                 [&]
                 {
                     using Alternative = std::variant_alternative_t<Index, U>;
                     auto converted = DecodeNative<Alternative>(value, budget);
                     if (converted)
                     {
                         ++matches;
                         match.emplace(std::in_place_index<Index>, std::move(converted.Value()));
                     }
                     else
                         lastError = converted.Error();
                 }()
             ),
             ...);
        }(std::make_index_sequence<std::variant_size_v<U>>{});
        if (matches > 1)
            return Result<T, Diagnostic>::Failure(ConversionError(
                ErrorCode::AmbiguousType, "value matches more than one C++ union alternative", value.Span()
            ));
        if (matches == 0)
            return Result<T, Diagnostic>::Failure(std::move(lastError));
        return Result<T, Diagnostic>::Success(std::move(*match));
    }
    else if constexpr (HasFieldTraits<U>)
    {
        if (value.Kind() != ValueKind::Object)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "value is not an object", value.Span())
            );
        const auto keys = value.Keys();
        std::size_t keyBytes = 0;
        for (const auto key : keys)
        {
            const PathScope path(budget, key);
            if (const auto failure = budget.Check(
                    BudgetResource::StringBytes, key.size(), "object key conversion limit exceeded", value.Span()
                ))
                return Result<T, Diagnostic>::Failure(*failure);
            if (const auto failure = budget.CheckCombined(
                    BudgetResource::KeyBytes, keyBytes, key.size(), "object key conversion limit exceeded", value.Span()
                ))
                return Result<T, Diagnostic>::Failure(*failure);
            keyBytes += key.size();
        }
        if (!ChargeMapEntries(budget, value.Size(), keyBytes))
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::InputLimit, "map conversion limit exceeded", value.Span())
            );
        for (const auto key : keys)
        {
            const PathScope path(budget, key);
            if (!HasFieldName<U>(key))
                return Result<T, Diagnostic>::Failure(ConversionError(
                    ErrorCode::UnknownField, "unknown C++ field: " + std::string(key), value.Span(), budget.path
                ));
        }
        T result{};
        Diagnostic error;
        if (!DecodeFields(value, result, budget, error))
            return Result<T, Diagnostic>::Failure(std::move(error));
        return Result<T, Diagnostic>::Success(std::move(result));
    }
    else if constexpr (HasTupleTraits<U>)
    {
        using Tuple = typename TupleTraits<U>::TupleType;
        constexpr std::size_t count = std::tuple_size_v<Tuple>;
        if (value.Kind() != ValueKind::Array || value.Size() != count)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "tuple length does not match C++ type", value.Span())
            );
        if (!ChargeArrayEntries(budget, count))
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::InputLimit, "tuple conversion limit exceeded", value.Span())
            );
        Tuple tuple{};
        Diagnostic error;
        if (!DecodeTuple<U, Tuple>(value, tuple, budget, error))
            return Result<T, Diagnostic>::Failure(std::move(error));
        return Result<T, Diagnostic>::Success(TupleTraits<U>::FromTuple(std::move(tuple)));
    }
    else if constexpr (IsTupleLike<U>)
    {
        constexpr std::size_t count = std::tuple_size_v<U>;
        if (value.Kind() != ValueKind::Array || value.Size() != count)
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::TypeMismatch, "tuple length does not match C++ type", value.Span())
            );
        if (!ChargeArrayEntries(budget, count))
            return Result<T, Diagnostic>::Failure(
                ConversionError(ErrorCode::InputLimit, "tuple conversion limit exceeded", value.Span())
            );
        T result{};
        Diagnostic error;
        if (!DecodeTuple<T, U>(value, result, budget, error))
            return Result<T, Diagnostic>::Failure(std::move(error));
        return Result<T, Diagnostic>::Success(std::move(result));
    }
    else
        return Result<T, Diagnostic>::Failure(
            ConversionError(ErrorCode::TypeMismatch, "no TLPS conversion is defined for this C++ type", value.Span())
        );
}

template <typename T>
Result<ValueView, Diagnostic> ToValueImpl(const T& value, std::string_view name, ConversionOptions options)
{
    using U = std::remove_cvref_t<T>;
    const std::string valueName = name.empty() ? "value" : std::string(name);
    if (!IsIdentifier(valueName))
        return Result<ValueView, Diagnostic>::Failure(
            ConversionError(ErrorCode::Syntax, "conversion name must be a non-reserved TLPS identifier")
        );
    ConversionBudget budget(options.limits);
    NativeTypeContext types;
    types.reservedName = valueName;
    auto valueType = BuildNativeType<U>(budget, types);
    if (types.error)
        return Result<ValueView, Diagnostic>::Failure(std::move(*types.error));
    auto nativeValue = EncodeNative(value, budget, types);
    if (!nativeValue)
        return Result<ValueView, Diagnostic>::Failure(nativeValue.Error());
    if (types.error)
        return Result<ValueView, Diagnostic>::Failure(std::move(*types.error));

    detail::NativeDocument document;
    document.valueName = valueName;
    document.valueType = std::move(valueType);
    document.value = std::move(nativeValue.Value());
    document.limits = options.limits;
    document.schemas.reserve(types.declarationOrder.size());
    for (const std::size_t index : types.declarationOrder)
        document.schemas.push_back(std::move(types.schemas[index]));
    return detail::BuildNativeValue(std::move(document));
}

template <typename... Values> struct DefaultVariantTraits
{
    static std::string BranchName(std::size_t index)
    {
        return "__tlps_branch_" + std::to_string(index);
    }
};

} // namespace detail

template <typename T> constexpr FieldOptions<T> RequiredField()
{
    return FieldOptions<T>{true, std::nullopt};
}

template <typename T> constexpr FieldOptions<T> OptionalField()
{
    return FieldOptions<T>{false, std::nullopt};
}

template <typename T> constexpr auto DefaultedField(T&& value)
{
    using U = std::remove_cvref_t<T>;
    return FieldOptions<U>{false, std::forward<T>(value)};
}

template <typename Owner, typename Member> constexpr auto MakeField(std::string_view name, Member Owner::* member)
{
    using Value = std::remove_cvref_t<Member>;
    return detail::FieldDescriptor<Owner, Value>{name, member, !detail::IsOptional<Value>, std::nullopt};
}

template <typename Owner, typename Member>
constexpr auto
MakeField(std::string_view name, Member Owner::* member, FieldOptions<std::remove_cvref_t<Member>> options)
{
    using Value = std::remove_cvref_t<Member>;
    return detail::FieldDescriptor<Owner, Value>{name, member, options.required, std::move(options.defaultValue)};
}

template <typename... Values> struct UnionTraits<std::variant<Values...>> : detail::DefaultVariantTraits<Values...>
{
};

template <typename T> Result<T, Diagnostic> FromValue(ValueView value, ConversionOptions options = {})
{
    detail::ConversionBudget budget(options.limits);
    try
    {
        return detail::DecodeNative<T>(value, budget);
    }
    catch (const std::bad_alloc&)
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        return Result<T, Diagnostic>::Failure(detail::ConversionError(
            ErrorCode::ConversionFailure, std::string("user conversion customization failed: ") + exception.what(),
            value.Span(), budget.path
        ));
    }
    catch (...)
    {
        return Result<T, Diagnostic>::Failure(detail::ConversionError(
            ErrorCode::ConversionFailure, "user conversion customization failed", value.Span(), budget.path
        ));
    }
}

template <typename T>
Result<ValueView, Diagnostic> ToValue(const T& value, std::string_view name = "value", ConversionOptions options = {})
{
    try
    {
        return detail::ToValueImpl(value, name, options);
    }
    catch (const std::bad_alloc&)
    {
        throw;
    }
    catch (const std::exception& exception)
    {
        return Result<ValueView, Diagnostic>::Failure(detail::ConversionError(
            ErrorCode::ConversionFailure, std::string("user conversion customization failed: ") + exception.what(), {},
            "$"
        ));
    }
    catch (...)
    {
        return Result<ValueView, Diagnostic>::Failure(
            detail::ConversionError(ErrorCode::ConversionFailure, "user conversion customization failed", {}, "$")
        );
    }
}

template <typename T> Result<T, Diagnostic> from_value(ValueView value, ConversionOptions options = {})
{
    return FromValue<T>(std::move(value), options);
}

template <typename T>
Result<ValueView, Diagnostic> to_value(const T& value, std::string_view name = "value", ConversionOptions options = {})
{
    return ToValue(value, name, options);
}

} // namespace tlps

#endif
