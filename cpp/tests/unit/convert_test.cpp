#include <tlps/tlps.hpp>

#include "internal/native_document_factory.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>

struct Settings
{
    std::string name;
    int retries = 0;
    std::optional<std::string> note;
};

struct CoordinatePair
{
    int x = 0;
    int y = 0;
};

using ObjectChoice = std::variant<std::map<std::string, std::string>, std::map<std::string, int>>;

enum class Severity : std::uint8_t
{
    Low = 1,
    High = 3
};

enum class NumericLevel : std::uint16_t
{
    Queued = 2,
    Active = 5
};

struct Port
{
    std::uint16_t value = 0;
};

struct ThrowingAlias
{
    int value = 0;
};

struct ThrowingBox
{
    ThrowingAlias item;
};

struct FieldMetadataConfig
{
    int required = 0;
    int optional = 0;
    int fallback = 0;
};

struct DuplicateFields
{
    int first = 0;
    int second = 0;
};

namespace tlps
{

template <> struct FieldTraits<Settings>
{
    static constexpr auto Fields()
    {
        return std::tuple{
            MakeField("name", &Settings::name), MakeField("retries", &Settings::retries, DefaultedField(3)),
            MakeField("note", &Settings::note)
        };
    }
};

template <> struct TupleTraits<CoordinatePair>
{
    using TupleType = std::tuple<int, int>;
    static TupleType ToTuple(const CoordinatePair& value)
    {
        return {value.x, value.y};
    }
    static CoordinatePair FromTuple(TupleType value)
    {
        return CoordinatePair{std::get<0>(value), std::get<1>(value)};
    }
};

template <> struct UnionTraits<ObjectChoice>
{
    static std::string BranchName(std::size_t index)
    {
        return index == 0 ? "TextValues" : "IntegerValues";
    }
};

template <> struct EnumTraits<Severity>
{
    static constexpr std::string_view Name()
    {
        return "Severity";
    }
    static constexpr auto Members()
    {
        return std::tuple{std::pair{"Low", Severity::Low}, std::pair{"High", Severity::High}};
    }
};

template <> struct EnumTraits<NumericLevel>
{
    static constexpr bool NumericOnly = true;
    static constexpr auto Members()
    {
        return std::tuple{std::pair{"Queued", NumericLevel::Queued}, std::pair{"Active", NumericLevel::Active}};
    }
};

template <> struct FieldTraits<FieldMetadataConfig>
{
    static constexpr std::string_view Name()
    {
        return "FieldMetadataConfig";
    }
    static constexpr auto Fields()
    {
        return std::tuple{
            MakeField("required", &FieldMetadataConfig::required, RequiredField<int>()),
            MakeField("optional", &FieldMetadataConfig::optional, OptionalField<int>()),
            MakeField("fallback", &FieldMetadataConfig::fallback, DefaultedField(7))
        };
    }
};

template <> struct FieldTraits<DuplicateFields>
{
    static constexpr std::string_view Name()
    {
        return "DuplicateFields";
    }
    static constexpr auto Fields()
    {
        return std::tuple{
            MakeField("duplicate", &DuplicateFields::first), MakeField("duplicate", &DuplicateFields::second)
        };
    }
};

template <> struct AliasTraits<Port>
{
    using Type = std::uint16_t;
    static constexpr std::string_view Name()
    {
        return "Port";
    }
    static Type ToUnderlying(const Port& value)
    {
        return value.value;
    }
    static Port FromUnderlying(Type value)
    {
        return Port{value};
    }
};

template <> struct AliasTraits<ThrowingAlias>
{
    using Type = int;
    static constexpr std::string_view Name()
    {
        return "ThrowingAlias";
    }
    static Type ToUnderlying(const ThrowingAlias&)
    {
        throw std::runtime_error("encode failure");
    }
    static ThrowingAlias FromUnderlying(Type)
    {
        throw std::runtime_error("decode failure");
    }
};

template <> struct FieldTraits<ThrowingBox>
{
    static constexpr auto Fields()
    {
        return std::tuple{MakeField("item", &ThrowingBox::item)};
    }
};

} // namespace tlps

int main()
{
    const auto parsed = tlps::Parse("const settings = {name: \"worker\", retries: 3};");
    assert(parsed);
    const auto settings = tlps::FromValue<Settings>(*parsed.Value().FindValue("settings"));
    assert(settings);
    assert(settings.Value().name == "worker");
    assert(settings.Value().retries == 3);
    assert(!settings.Value().note);

    const auto settingsDefaults = tlps::Parse("const settings = {name: \"worker\"};");
    assert(settingsDefaults);
    const auto defaultedSettings = tlps::FromValue<Settings>(*settingsDefaults.Value().FindValue("settings"));
    assert(defaultedSettings && defaultedSettings.Value().retries == 3 && !defaultedSettings.Value().note);

    const Settings outgoing{"api", 5, std::string("primary")};
    const auto encodedSettings = tlps::to_value(outgoing, "settings");
    assert(encodedSettings);
    const auto decodedSettings = tlps::from_value<Settings>(encodedSettings.Value());
    assert(decodedSettings);
    assert(decodedSettings.Value().name == "api");
    assert(decodedSettings.Value().retries == 5);
    assert(decodedSettings.Value().note == "primary");

    const FieldMetadataConfig metadataValue{11, 0, 7};
    const auto encodedMetadata = tlps::to_value(metadataValue, "metadata");
    assert(encodedMetadata);
    assert(encodedMetadata.Value().StructName() == "FieldMetadataConfig");
    assert(!encodedMetadata.Value().Find("optional"));
    assert(encodedMetadata.Value().IsFieldAbsent("optional"));
    assert(encodedMetadata.Value().Find("fallback")->AsNumber().Value().Int64().Value() == 7);
    const auto encodedMetadataCanonical
        = tlps::detail::NativeDocumentFactory::CanonicalDocument(encodedMetadata.Value());
    assert(
        encodedMetadataCanonical
        && encodedMetadataCanonical.Value()
               == "struct FieldMetadataConfig {\n"
                  "    required: int32;\n"
                  "    optional: optional<int32>;\n"
                  "    fallback: int32 = 7;\n"
                  "};\n"
                  "const metadata: FieldMetadataConfig = FieldMetadataConfig{fallback = 7, required = 11};\n"
    );
    const auto decodedMetadata = tlps::from_value<FieldMetadataConfig>(encodedMetadata.Value());
    assert(decodedMetadata && decodedMetadata.Value().required == 11);
    assert(decodedMetadata.Value().optional == 0 && decodedMetadata.Value().fallback == 7);

    const std::string invalidUtf8{"\xc3(", 2};
    const auto invalidString = tlps::to_value(invalidUtf8);
    assert(!invalidString && invalidString.Error().code == tlps::ErrorCode::InvalidUtf8);
    assert(invalidString.Error().path == "$");
    const std::string_view invalidStringView(invalidUtf8);
    const auto invalidView = tlps::to_value(invalidStringView);
    assert(!invalidView && invalidView.Error().code == tlps::ErrorCode::InvalidUtf8);
    const auto invalidCString = tlps::to_value(invalidUtf8.c_str());
    assert(!invalidCString && invalidCString.Error().code == tlps::ErrorCode::InvalidUtf8);
    const char invalidUtf8Array[] = "\xc3(";
    const auto invalidCharArray = tlps::to_value(invalidUtf8Array);
    assert(!invalidCharArray && invalidCharArray.Error().code == tlps::ErrorCode::InvalidUtf8);
    const std::vector<std::string> invalidNestedStrings{"ok", invalidUtf8};
    const auto invalidNestedString = tlps::to_value(invalidNestedStrings);
    assert(!invalidNestedString && invalidNestedString.Error().code == tlps::ErrorCode::InvalidUtf8);
    assert(invalidNestedString.Error().path == "$/1");
    const std::map<std::string, int> invalidUtf8Key{{invalidUtf8, 1}};
    const auto invalidMapKey = tlps::to_value(invalidUtf8Key);
    assert(!invalidMapKey && invalidMapKey.Error().code == tlps::ErrorCode::InvalidUtf8);
    assert(invalidMapKey.Error().path == std::string("$/") + invalidUtf8);

    const auto duplicateTrait = tlps::to_value(DuplicateFields{1, 2}, "duplicates");
    assert(!duplicateTrait && duplicateTrait.Error().code == tlps::ErrorCode::DuplicateField);
    assert(duplicateTrait.Error().path == "/DuplicateFields/duplicate");

    const std::vector<int> values{2, 4, 6};
    const auto encodedValues = tlps::ToValue(values);
    assert(encodedValues && encodedValues.Value().Size() == 3);
    assert(encodedValues.Value().Span().length == 0);
    const auto encodedValuesCanonical = tlps::detail::NativeDocumentFactory::CanonicalDocument(encodedValues.Value());
    assert(encodedValuesCanonical && encodedValuesCanonical.Value() == "const value: array<int32> = [2, 4, 6];\n");
    const auto decodedValues = tlps::FromValue<std::vector<int>>(encodedValues.Value());
    assert(decodedValues && decodedValues.Value() == values);
    tlps::ConversionOptions conversionLimits;
    conversionLimits.limits.maxConversionNodes = 1;
    const auto conversionLimited = tlps::FromValue<std::vector<int>>(encodedValues.Value(), conversionLimits);
    assert(!conversionLimited && conversionLimited.Error().code == tlps::ErrorCode::ValueLimit);

    tlps::ConversionOptions arrayLimits;
    arrayLimits.limits.maxArrayEntries = 2;
    const auto arrayLimited = tlps::to_value(values, "values", arrayLimits);
    assert(!arrayLimited && arrayLimited.Error().code == tlps::ErrorCode::InputLimit);

    const std::array<int, 3> fixedValues{3, 5, 8};
    const auto encodedFixed = tlps::to_value(fixedValues);
    assert(encodedFixed);
    const auto decodedFixed = tlps::from_value<std::array<int, 3>>(encodedFixed.Value());
    assert(decodedFixed && decodedFixed.Value() == fixedValues);

    const std::vector<bool> booleanValues{true, false, true};
    const auto encodedBooleanValues = tlps::to_value(booleanValues);
    assert(encodedBooleanValues);
    const auto decodedBooleanValues = tlps::from_value<std::vector<bool>>(encodedBooleanValues.Value());
    assert(decodedBooleanValues && decodedBooleanValues.Value() == booleanValues);

    const std::tuple<int, std::string> tuple{7, "seven"};
    const auto encodedTuple = tlps::to_value(tuple);
    assert(encodedTuple);
    const auto decodedTuple = tlps::from_value<std::tuple<int, std::string>>(encodedTuple.Value());
    assert(decodedTuple && std::get<0>(decodedTuple.Value()) == 7 && std::get<1>(decodedTuple.Value()) == "seven");

    const std::pair<int, std::string> pair{13, "thirteen"};
    const auto encodedPair = tlps::to_value(pair);
    assert(encodedPair);
    const auto decodedPair = tlps::from_value<std::pair<int, std::string>>(encodedPair.Value());
    assert(decodedPair && decodedPair.Value() == pair);

    const std::map<std::string, std::string> emptyKey{{"", "value"}};
    const auto encodedEmptyKey = tlps::to_value(emptyKey);
    assert(encodedEmptyKey);
    const auto decodedEmptyKey = tlps::from_value<std::map<std::string, std::string>>(encodedEmptyKey.Value());
    assert(decodedEmptyKey && decodedEmptyKey.Value().at("") == "value");

    const std::unordered_map<std::string, int> unordered{{"z", 26}, {"a", 1}};
    const auto encodedUnordered = tlps::to_value(unordered);
    assert(encodedUnordered);
    const auto unorderedCanonical = tlps::detail::NativeDocumentFactory::CanonicalDocument(encodedUnordered.Value());
    assert(unorderedCanonical && unorderedCanonical.Value() == "const value: map<int32> = {a: 1, z: 26};\n");
    const auto decodedUnordered = tlps::from_value<std::unordered_map<std::string, int>>(encodedUnordered.Value());
    assert(decodedUnordered && decodedUnordered.Value() == unordered);

    const auto parsedNumber = tlps::Parse("const exact = 1.250e2;");
    assert(parsedNumber);
    const auto exactNumber = tlps::from_value<tlps::Number>(*parsedNumber.Value().FindValue("exact"));
    assert(exactNumber && exactNumber.Value().Canonical() == "125");
    const auto encodedNumber = tlps::to_value(exactNumber.Value());
    assert(encodedNumber && encodedNumber.Value().AsNumber().Value().Canonical() == "125");

    const auto numericCases = tlps::Parse("const signed_min: int8 = -128; const unsigned_max: uint8 = 255; "
                                          "const fraction = 1.5; const overflow = 1e100; const text = \"value\";");
    assert(numericCases);
    assert(
        tlps::from_value<std::int8_t>(*numericCases.Value().FindValue("signed_min")).Value()
        == std::numeric_limits<std::int8_t>::lowest()
    );
    assert(
        tlps::from_value<std::uint8_t>(*numericCases.Value().FindValue("unsigned_max")).Value()
        == std::numeric_limits<std::uint8_t>::max()
    );
    assert(!tlps::from_value<std::uint8_t>(*numericCases.Value().FindValue("fraction")));
    assert(!tlps::from_value<std::int8_t>(*numericCases.Value().FindValue("unsigned_max")));
    assert(!tlps::from_value<float>(*numericCases.Value().FindValue("overflow")));
    assert(tlps::from_value<std::string>(*numericCases.Value().FindValue("text")).Value() == "value");
    const auto integerWidths
        = tlps::Parse("const s16 = -32768; const u16 = 65535; const s32 = -2147483648; const u32 = 4294967295; "
                      "const s64 = -9223372036854775808; const u64 = 18446744073709551615; "
                      "const f32: float32 = 1.25; const f64: float64 = 1.25e100; const negative = -1;");
    assert(integerWidths);
    assert(
        tlps::from_value<std::int16_t>(*integerWidths.Value().FindValue("s16")).Value()
        == std::numeric_limits<std::int16_t>::lowest()
    );
    assert(
        tlps::from_value<std::uint16_t>(*integerWidths.Value().FindValue("u16")).Value()
        == std::numeric_limits<std::uint16_t>::max()
    );
    assert(
        tlps::from_value<std::int32_t>(*integerWidths.Value().FindValue("s32")).Value()
        == std::numeric_limits<std::int32_t>::lowest()
    );
    assert(
        tlps::from_value<std::uint32_t>(*integerWidths.Value().FindValue("u32")).Value()
        == std::numeric_limits<std::uint32_t>::max()
    );
    assert(
        tlps::from_value<std::int64_t>(*integerWidths.Value().FindValue("s64")).Value()
        == std::numeric_limits<std::int64_t>::lowest()
    );
    assert(
        tlps::from_value<std::uint64_t>(*integerWidths.Value().FindValue("u64")).Value()
        == std::numeric_limits<std::uint64_t>::max()
    );
    assert(tlps::from_value<float>(*integerWidths.Value().FindValue("f32")).Value() == 1.25F);
    assert(tlps::from_value<double>(*integerWidths.Value().FindValue("f64")).Value() > 1.0e99);
    const auto scalarPack = std::tuple<
        std::int8_t, std::int16_t, std::int32_t, std::int64_t, std::uint8_t, std::uint16_t, std::uint32_t,
        std::uint64_t, float, double>{-8, -16, -32, -64, 8, 16, 32, 64, 1.25F, 125.5};
    const auto encodedScalarPack = tlps::to_value(scalarPack);
    assert(encodedScalarPack);
    const auto decodedScalarPack = tlps::from_value<decltype(scalarPack)>(encodedScalarPack.Value());
    assert(decodedScalarPack && decodedScalarPack.Value() == scalarPack);
    const auto negativeUnsigned = tlps::from_value<std::uint8_t>(*integerWidths.Value().FindValue("negative"));
    assert(!negativeUnsigned && negativeUnsigned.Error().code == tlps::ErrorCode::NumericRange);
    assert(negativeUnsigned.Error().path == "$");

    const auto scalarMismatch = tlps::from_value<bool>(*numericCases.Value().FindValue("text"));
    assert(!scalarMismatch && scalarMismatch.Error().code == tlps::ErrorCode::TypeMismatch);
    assert(scalarMismatch.Error().path == "$");
    const auto arrayMismatchSource = tlps::Parse("const values = [1, \"bad\"];");
    assert(arrayMismatchSource);
    const auto arrayMismatch = tlps::from_value<std::vector<int>>(*arrayMismatchSource.Value().FindValue("values"));
    assert(!arrayMismatch && arrayMismatch.Error().code == tlps::ErrorCode::TypeMismatch);
    assert(arrayMismatch.Error().path == "$/1");
    const auto nestedMismatchSource = tlps::Parse("const values = {outer: [1, \"bad\"]};");
    assert(nestedMismatchSource);
    const auto nestedMismatch
        = tlps::from_value<std::map<std::string, std::vector<int>>>(*nestedMismatchSource.Value().FindValue("values"));
    assert(!nestedMismatch && nestedMismatch.Error().path == "$/outer/1");
    const auto escapedPathSource = tlps::Parse("const values = {\"a/b~c\": [1, \"bad\"]};");
    assert(escapedPathSource);
    const auto escapedPath
        = tlps::from_value<std::map<std::string, std::vector<int>>>(*escapedPathSource.Value().FindValue("values"));
    assert(!escapedPath && escapedPath.Error().path == "$/a~1b~0c/1");

    const CoordinatePair coordinate{8, 9};
    const auto encodedCoordinate = tlps::to_value(coordinate);
    assert(encodedCoordinate);
    const auto decodedCoordinate = tlps::from_value<CoordinatePair>(encodedCoordinate.Value());
    assert(decodedCoordinate && decodedCoordinate.Value().x == 8 && decodedCoordinate.Value().y == 9);

    const auto enumValue = tlps::to_value(Severity::High, "severity");
    assert(enumValue);
    assert(enumValue.Value().EnumName() == "Severity");
    assert(enumValue.Value().EnumMember() == "High");
    const auto decodedEnum = tlps::from_value<Severity>(enumValue.Value());
    assert(decodedEnum && decodedEnum.Value() == Severity::High);
    const auto invalidEnum = tlps::to_value(static_cast<Severity>(2));
    assert(!invalidEnum);
    const std::vector<Severity> invalidEnumValues{Severity::Low, static_cast<Severity>(2)};
    const auto invalidNestedEnum = tlps::to_value(invalidEnumValues);
    assert(!invalidNestedEnum && invalidNestedEnum.Error().code == tlps::ErrorCode::TypeMismatch);
    assert(invalidNestedEnum.Error().path == "$/1");
    const auto unknownEnum = tlps::Parse("enum Severity: uint8 { Low = 1; High = 3; }; const severity: Severity = 2;");
    assert(!unknownEnum);

    const auto numericEnum = tlps::to_value(NumericLevel::Active, "level");
    assert(numericEnum && numericEnum.Value().Kind() == tlps::ValueKind::Number);
    assert(numericEnum.Value().EnumName().empty());
    const auto numericEnumCanonical = tlps::detail::NativeDocumentFactory::CanonicalDocument(numericEnum.Value());
    assert(numericEnumCanonical && numericEnumCanonical.Value() == "const level: uint16 = 5;\n");
    const auto decodedNumericEnum = tlps::from_value<NumericLevel>(numericEnum.Value());
    assert(decodedNumericEnum && decodedNumericEnum.Value() == NumericLevel::Active);
    const auto invalidNumericEnum = tlps::to_value(static_cast<NumericLevel>(3));
    assert(!invalidNumericEnum && invalidNumericEnum.Error().code == tlps::ErrorCode::TypeMismatch);
    const auto numericEnumNumber = tlps::Parse("const level = 3;");
    assert(numericEnumNumber);
    const auto unknownNumericEnum = tlps::from_value<NumericLevel>(*numericEnumNumber.Value().FindValue("level"));
    assert(!unknownNumericEnum && unknownNumericEnum.Error().code == tlps::ErrorCode::TypeMismatch);

    const Port port{8443};
    const auto encodedPort = tlps::to_value(port, "port");
    assert(encodedPort);
    assert(encodedPort.Value().DeclaredType() == "Port");
    const auto decodedPort = tlps::from_value<Port>(encodedPort.Value());
    assert(decodedPort && decodedPort.Value().value == port.value);

    const auto extraField = tlps::Parse("const settings = {name: \"worker\", retries: 3, unexpected: true};");
    assert(extraField);
    const auto rejectedExtra = tlps::from_value<Settings>(*extraField.Value().FindValue("settings"));
    assert(!rejectedExtra && rejectedExtra.Error().code == tlps::ErrorCode::UnknownField);
    assert(rejectedExtra.Error().path == "$/unexpected");

    const auto throwingDecodeSource = tlps::Parse("const box = {item: 1};");
    assert(throwingDecodeSource);
    const auto throwingDecode = tlps::FromValue<ThrowingBox>(*throwingDecodeSource.Value().FindValue("box"));
    assert(!throwingDecode && throwingDecode.Error().code == tlps::ErrorCode::ConversionFailure);
    assert(throwingDecode.Error().path == "$/item");
    const auto throwingEncode = tlps::ToValue(ThrowingBox{ThrowingAlias{7}}, "box");
    assert(!throwingEncode && throwingEncode.Error().code == tlps::ErrorCode::ConversionFailure);
    assert(throwingEncode.Error().path == "$/item");

    ObjectChoice choice{std::in_place_index<1>, std::map<std::string, int>{{"count", 12}}};
    const auto encodedChoice = tlps::to_value(choice, "choice");
    assert(encodedChoice);
    assert(encodedChoice.Value().UnionDiscriminator() == "IntegerValues");
    assert(encodedChoice.Value().UnionBranch() == "alias:IntegerValues");
    assert(!encodedChoice.Value().Find("$type"));
    const auto encodedChoiceCanonical = tlps::detail::NativeDocumentFactory::CanonicalDocument(encodedChoice.Value());
    assert(
        encodedChoiceCanonical
        && encodedChoiceCanonical.Value().find("\"$type\": \"IntegerValues\"") != std::string::npos
    );
    const auto decodedChoice = tlps::from_value<ObjectChoice>(encodedChoice.Value());
    assert(decodedChoice && decodedChoice.Value().index() == 1);
    assert(std::get<1>(decodedChoice.Value()).at("count") == 12);

    const auto parsedChoice = tlps::Parse("type TextValues = map<string>;\n"
                                          "type IntegerValues = map<int32>;\n"
                                          "type Choice = TextValues | IntegerValues;\n"
                                          "const choice: Choice = {\"$type\": \"IntegerValues\", count: 12};\n");
    assert(parsedChoice);
    const auto parsedChoiceValue = parsedChoice.Value().FindValue("choice");
    assert(parsedChoiceValue && parsedChoiceValue->UnionBranch() == "alias:IntegerValues");
    assert(parsedChoiceValue->UnionDiscriminator() == "IntegerValues");
    const auto parsedChoiceDecoded = tlps::from_value<ObjectChoice>(*parsedChoiceValue);
    assert(parsedChoiceDecoded && parsedChoiceDecoded.Value().index() == 1);
    assert(std::get<1>(parsedChoiceDecoded.Value()).at("count") == 12);

    const auto optionalValue = tlps::to_value(std::optional<int>{});
    assert(optionalValue && optionalValue.Value().Kind() == tlps::ValueKind::Null);
    const auto optionalRoundTrip = tlps::from_value<std::optional<int>>(optionalValue.Value());
    assert(optionalRoundTrip && !optionalRoundTrip.Value());

    const auto missingRequiredSource = tlps::Parse("const metadata = {optional: 4};");
    assert(missingRequiredSource);
    const auto missingRequired
        = tlps::from_value<FieldMetadataConfig>(*missingRequiredSource.Value().FindValue("metadata"));
    assert(!missingRequired && missingRequired.Error().code == tlps::ErrorCode::MissingField);
    assert(missingRequired.Error().path == "$/required");

    const auto canonicalSource
        = tlps::Parse("type Port = uint16;\n"
                      "enum Severity: uint8 { Low = 1; High = 3; }\n"
                      "struct Settings { name: string; retries: int32 = 3; note: optional<string>; }\n"
                      "const port: Port = 8443;\n"
                      "const severity: Severity = 3;\n"
                      "const settings: Settings = Settings{name = \"api\", note = \"primary\"};\n"
                      "default settings;");
    assert(canonicalSource);
    const auto canonicalBytes = canonicalSource.Value().Canonical();
    assert(canonicalBytes);
    assert(
        canonicalBytes.Value()
        == "type Port = uint16;\n"
           "enum Severity: uint8 {\n    Low = 1;\n    High = 3;\n};\n"
           "struct Settings {\n    name: string;\n    retries: int32 = 3;\n    note: optional<string>;\n};\n"
           "const port: Port = 8443;\n"
           "const severity: Severity = 3;\n"
           "const settings: Settings = Settings{retries = 3, name = \"api\", note = \"primary\"};\n"
           "default settings;\n"
    );
    const auto canonicalAgain = tlps::Parse(canonicalBytes.Value());
    assert(canonicalAgain && canonicalAgain.Value().Canonical().Value() == canonicalBytes.Value());
    assert(canonicalAgain.Value().FindSchema("Settings")->FieldRequired(0));
    assert(canonicalAgain.Value().FindSchema("Settings")->FieldHasDefault(1));
    assert(canonicalAgain.Value().FindSchema("Settings")->FieldOptional(2));
    const auto roundTripSettings = canonicalAgain.Value().FindValue("settings");
    assert(roundTripSettings && roundTripSettings->StructName() == "Settings");
    assert(roundTripSettings->Find("retries")->AsNumber().Value().Int64().Value() == 3);
    assert(roundTripSettings->Find("note")->AsString().Value() == "primary");
    assert(canonicalAgain.Value().FindValue("port")->DeclaredType() == "Port");
    assert(canonicalAgain.Value().FindValue("severity")->EnumMember() == "High");
    return 0;
}
