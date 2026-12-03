#include <tlps/document.hpp>
#include <tlps/encode.hpp>

#include <cassert>
#include <istream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <streambuf>

namespace
{

class FailingBuffer final : public std::streambuf
{
protected:
    std::streamsize xsputn(const char*, std::streamsize) override
    {
        return 0;
    }
    int_type overflow(int_type) override
    {
        return traits_type::eof();
    }
};

class ThrowingInputBuffer final : public std::streambuf
{
protected:
    std::streamsize xsgetn(char*, std::streamsize) override
    {
        throw std::runtime_error("input stream failed");
    }
};

} // namespace

int main()
{
    auto result = tlps::Parse("const config = {enabled: true, values: [1, 2,], label: \"ok\"};");
    assert(result);
    auto document = std::move(result.Value());
    auto object = document.FindValue("config");
    assert(object && object->Kind() == tlps::ValueKind::Object);
    assert(object->Size() == 3);
    auto first = object->EntryAt(0);
    assert(first && first.Value().first == "enabled");
    assert(first.Value().second.AsBool().Value());
    auto arrayEntry = object->EntryAt(1);
    assert(arrayEntry);
    assert(arrayEntry.Value().second.At(1).Value().AsNumber().Value().Int64().Value() == 2);
    assert(document.Canonical().Value() == "const config = {enabled: true, values: [1, 2], label: \"ok\"};\n");
    std::ostringstream canonicalStream;
    assert(tlps::WriteCanonical(document, canonicalStream));
    assert(canonicalStream.str() == document.Canonical().Value());
    const auto reparsed = tlps::Parse(document.Canonical().Value());
    assert(reparsed && reparsed.Value().Canonical().Value() == document.Canonical().Value());

    const auto escapedStrings = tlps::Parse(
        R"(const text = "\u0000\b\f\n\r\t\"\\/\u001f café";
const object = {"default": "reserved", "control\u0001": "line\n", plain: 2,};)"
    );
    assert(escapedStrings);
    const std::string escapedCanonical
        = "const text = \"\\u0000\\b\\f\\n\\r\\t\\\"\\\\/\\u001F café\";\n"
          "const object = {\"default\": \"reserved\", \"control\\x01\": \"line\\n\", plain: 2};\n";
    assert(escapedStrings.Value().Canonical().Value() == escapedCanonical);
    const auto escapedReparsed = tlps::Parse(escapedCanonical);
    assert(escapedReparsed && escapedReparsed.Value().Canonical().Value() == escapedCanonical);

    std::istringstream inputStream("const streamed = 9;\n");
    const auto streamDocument = tlps::Parse(inputStream);
    assert(streamDocument && streamDocument.Value().FindValue("streamed")->AsNumber().Value().Int64().Value() == 9);
    tlps::ParseOptions streamLimitOptions;
    streamLimitOptions.limits.maxInputBytes = 5;
    std::istringstream oversizedInput("123456");
    const auto inputLimit = tlps::Parse(oversizedInput, streamLimitOptions);
    assert(!inputLimit && inputLimit.Error().front().code == tlps::ErrorCode::InputLimit);
    ThrowingInputBuffer throwingInputBuffer;
    std::istream failedInput(&throwingInputBuffer);
    failedInput.exceptions(std::ios::badbit);
    const auto inputFailure = tlps::Parse(failedInput);
    assert(!inputFailure && inputFailure.Error().front().code == tlps::ErrorCode::StreamError);

    FailingBuffer failingBuffer;
    std::ostream failedStream(&failingBuffer);
    failedStream.exceptions(std::ios::badbit | std::ios::failbit);
    const auto streamFailure = tlps::WriteCanonical(document, failedStream);
    assert(!streamFailure && streamFailure.Error().code == tlps::ErrorCode::StreamError);

    const auto retained = object->EntryAt(2).Value().second;
    document = tlps::Document{};
    assert(retained.AsString().Value() == "ok");

    const auto limited = tlps::Parse("const item = 1;", tlps::ParseOptions{tlps::Limits{4, 100, 8}});
    assert(!limited);
    assert(limited.Error().front().code == tlps::ErrorCode::InputLimit);

    const auto schemas = tlps::Parse("struct Point { x: int32; y: int32 = 0; }\n"
                                     "type Choice = int32 | string;\n"
                                     "enum Mode: string { Read = \"read\"; Write = \"write\"; }\n"
                                     "const point: Point = Point{x = 7}\n"
                                     "const selected: Choice = \"text\"\n"
                                     "const mode: Mode = \"read\";");
    assert(schemas);
    const auto pointSchema = schemas.Value().FindSchema("Point");
    assert(pointSchema && pointSchema->Kind() == tlps::TypeKind::Struct);
    assert(pointSchema->FieldCount() == 2);
    assert(pointSchema->FieldName(0) == "x");
    assert(pointSchema->FieldType(0) == "int32");
    assert(pointSchema->FieldRequired(0));
    assert(pointSchema->FieldHasDefault(1));
    assert(pointSchema->FieldDefault(1)->AsNumber().Value().Int64().Value() == 0);
    assert(pointSchema->Span().length > 0);
    assert(pointSchema->FieldSpan(0).length > 0);
    assert(schemas.Value().FindValue("point")->Find("y")->AsNumber().Value().Int64().Value() == 0);
    assert(schemas.Value().FindValue("point")->StructName() == "Point");
    const auto modeSchema = schemas.Value().FindSchema("Mode");
    assert(modeSchema && modeSchema->UnderlyingType() == "string");
    assert(modeSchema->EnumMemberName(0) == "Read");
    assert(modeSchema->EnumMemberSpan(0).length > 0);
    assert(schemas.Value().FindValue("mode")->EnumName() == "Mode");
    assert(schemas.Value().FindValue("mode")->EnumMember() == "Read");
    assert(
        schemas.Value().Canonical().Value()
        == "struct Point {\n    x: int32;\n    y: int32 = 0;\n};\n"
           "type Choice = int32 | string;\n"
           "enum Mode: string {\n    Read = \"read\";\n    Write = \"write\";\n};\n"
           "const point: Point = Point{y = 0, x = 7};\n"
           "const selected: Choice = \"text\";\n"
           "const mode: Mode = \"read\";\n"
    );

    assert(!tlps::Parse("const bad: int8 = 128;"));
    assert(!tlps::Parse("struct Node { next: Node; }"));
    assert(!tlps::Parse("const empty = [];"));
    const std::string invalidUtf8("const value = \"\xff\";", 18);
    assert(!tlps::Parse(invalidUtf8));
    assert(!tlps::Parse("const value = \"\\q\";"));
    const auto unicode = tlps::Parse("const value = \"\\u263a\\U0001f642\";");
    assert(unicode);
    assert(unicode.Value().FindValue("value")->AsString().Value() == "☺🙂");

    const auto recursive = tlps::Parse("struct Node { value: string; next: optional<Node>; }\n"
                                       "const first = Node{value = \"root\"};");
    assert(recursive);
    const auto nodeSchema = recursive.Value().FindSchema("Node");
    assert(nodeSchema && nodeSchema->FieldType(1) == "optional<Node>");
    assert(nodeSchema->FieldOptional(1));
    assert(!nodeSchema->FieldRequired(1));
    assert(!recursive.Value().FindValue("first")->Find("next"));
    assert(recursive.Value().FindValue("first")->IsFieldAbsent("next"));
    assert(recursive.Value().FindValue("first")->AbsentFields().front() == "next");

    const auto badField = tlps::Parse("struct Point { x: int8; } const point = Point{x = 128};");
    assert(!badField);
    const auto strictExtra = tlps::Parse("struct Item { name: string; } const item = Item{name = \"x\", extra = 1};");
    assert(!strictExtra);
    const auto missingRequired = tlps::Parse("struct Item { name: string; } const item = Item{};");
    assert(!missingRequired);
    const auto forcedExtra = tlps::Parse("struct Item { name: string; } const item = Item!{name = \"x\", extra = 1};");
    assert(forcedExtra);
    assert(forcedExtra.Value().FindValue("item")->IsForcedInstantiation());
    assert(forcedExtra.Value().FindValue("item")->Find("extra")->AsNumber().Value().Int64().Value() == 1);
    assert(forcedExtra.Value().FindValue("item")->Find("extra")->IsExtra());
    const auto badEscape = tlps::Parse("const value = \"\\uD800\";");
    assert(!badEscape);
    const auto invalidControl = tlps::Parse("const value = \"line\nfeed\";");
    assert(!invalidControl);

    const auto discriminator
        = tlps::Parse("type Strings = map<string>;\n"
                      "type Numbers = map<number>;\n"
                      "type Value = Strings | Numbers;\n"
                      "type WrappedValue = Value;\n"
                      "const selected: WrappedValue = {\"$type\": \"Strings\", name: \"edge\"};\n");
    assert(discriminator);
    const auto unionSchema = discriminator.Value().FindSchema("Value");
    assert(unionSchema && unionSchema->Kind() == tlps::TypeKind::Union);
    assert(unionSchema->UnionRequiresDiscriminator());
    assert(unionSchema->DiscriminatorKey() == "$type");
    assert(unionSchema->UnionBranchCount() == 2);
    assert(unionSchema->UnionBranchName(0) == "Strings");
    assert(unionSchema->UnionBranchName(1) == "Numbers");
    assert(unionSchema->UnionBranchType(0) == "Strings");
    assert(unionSchema->UnionBranchSpan(0).length > 0);
    const auto stringsPath = unionSchema->UnionBranchPath(0);
    assert(stringsPath.size() == 1 && stringsPath.front() == "Strings");
    const auto wrappedSchema = discriminator.Value().FindSchema("WrappedValue");
    assert(wrappedSchema && wrappedSchema->UnionRequiresDiscriminator());
    assert(wrappedSchema->UnionBranchName(0) == "Strings");
    const auto selected = discriminator.Value().FindValue("selected");
    assert(selected && selected->Size() == 1);
    assert(!selected->Find("$type"));
    assert(selected->Keys().front() == "name");
    assert(selected->DeclaredType() == "WrappedValue");
    assert(selected->UnionDiscriminator() == "Strings");
    assert(selected->UnionBranch() == "alias:Strings");
    assert(selected->UnionPath().front() == "Strings");
    assert(selected->UnionDiscriminatorSpan().offset == discriminator.Value().Source().find("\"$type\""));
    assert(discriminator.Value().Canonical().Value().find("\"$type\": \"Strings\"") != std::string::npos);
    assert(
        discriminator.Value().Canonical().Value()
        == "type Strings = map<string>;\n"
           "type Numbers = map<number>;\n"
           "type Value = Strings | Numbers;\n"
           "type WrappedValue = Value;\n"
           "const selected: WrappedValue = {\"$type\": \"Strings\", name: \"edge\"};\n"
    );

    const auto floatZeros = tlps::Parse("const value: float64 = -0;\n"
                                        "const other: float32 = -0.0;\n"
                                        "const underflow32: float32 = 1e-400;\n"
                                        "const underflow64: float64 = -1e-400;\n");
    assert(floatZeros);
    assert(floatZeros.Value().FindValue("value")->AsNumber().Value().String() == "-0");
    assert(floatZeros.Value().FindValue("other")->AsNumber().Value().String() == "-0.0");
    assert(floatZeros.Value().FindValue("underflow32")->AsNumber().Value().String() == "1e-400");
    assert(floatZeros.Value().FindValue("underflow64")->AsNumber().Value().String() == "-1e-400");
    assert(
        floatZeros.Value().Canonical().Value()
        == "const value: float64 = 0;\n"
           "const other: float32 = 0;\n"
           "const underflow32: float32 = 0;\n"
           "const underflow64: float64 = 0;\n"
    );

    const auto exactNumberDocument = tlps::Parse("const exact = 1.250e2;");
    assert(exactNumberDocument);
    const auto exactNumberValue = exactNumberDocument.Value().FindValue("exact");
    assert(exactNumberValue);
    const auto exactNumber = exactNumberValue->AsNumber();
    assert(exactNumber && exactNumber.Value().String() == "1.250e2");
    assert(exactNumber.Value().Canonical() == "125");
    assert(exactNumberDocument.Value().Canonical().Value() == "const exact = 1.250e2;\n");

    const auto missingDiscriminator
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; "
                      "const selected: Value = {name: \"edge\"};");
    assert(!missingDiscriminator);
    assert(missingDiscriminator.Error().front().code == tlps::ErrorCode::InvalidDiscriminator);
    const auto misplacedDiscriminator
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; "
                      "const selected: Value = {name: \"edge\", \"$type\": \"Strings\"};");
    assert(!misplacedDiscriminator);
    assert(misplacedDiscriminator.Error().front().code == tlps::ErrorCode::InvalidDiscriminator);
    const auto unknownDiscriminator
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; "
                      "const selected: Value = {\"$type\": \"Unknown\", name: \"edge\"};");
    assert(!unknownDiscriminator);
    assert(unknownDiscriminator.Error().front().code == tlps::ErrorCode::UnknownDiscriminator);
    const auto nonStringDiscriminator
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; "
                      "const selected: Value = {\"$type\": 7, name: \"edge\"};");
    assert(!nonStringDiscriminator);
    assert(nonStringDiscriminator.Error().front().code == tlps::ErrorCode::InvalidDiscriminator);
    const auto referencedDiscriminator
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; "
                      "const label = \"Strings\"; const selected: Value = {\"$type\": label, name: \"edge\"};");
    assert(!referencedDiscriminator);
    assert(referencedDiscriminator.Error().front().code == tlps::ErrorCode::InvalidDiscriminator);
    const auto mismatchedDiscriminator
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Value = Strings | Numbers; "
                      "const selected: Value = {\"$type\": \"Strings\", count: 7};");
    assert(!mismatchedDiscriminator);
    assert(mismatchedDiscriminator.Error().front().code == tlps::ErrorCode::DiscriminatorMismatch);
    const auto unlabelledOverlap = tlps::Parse("type Bad = map<string> | map<number>;");
    assert(!unlabelledOverlap);
    assert(unlabelledOverlap.Error().front().code == tlps::ErrorCode::InvalidDiscriminator);
    const auto forcedStructDiscriminator = tlps::Parse(
        "struct Extra {name: string;} type Strings = map<string>; type Numbers = map<number>; "
        "type Value = Strings | Numbers; const selected: Value = Extra!{\"$type\" = \"Strings\", name = \"edge\"};"
    );
    assert(!forcedStructDiscriminator);
    assert(forcedStructDiscriminator.Error().front().code == tlps::ErrorCode::InvalidDiscriminator);
    const auto ordinaryUnion
        = tlps::Parse("type TextOrFlag = map<string> | bool; const value: TextOrFlag = {name: \"edge\"};");
    assert(ordinaryUnion);
    assert(ordinaryUnion.Value().FindValue("value")->UnionDiscriminator().empty());
    const auto ambiguousUnion = tlps::Parse("type Choice = int32 | number; const value: Choice = 1;");
    assert(!ambiguousUnion);
    assert(ambiguousUnion.Error().front().code == tlps::ErrorCode::AmbiguousType);
    const auto nestedUnion
        = tlps::Parse("type Strings = map<string>; type Numbers = map<number>; type Inner = Strings | Numbers; "
                      "type Outer = Inner | bool; const value: Outer = {\"$type\": \"Numbers\", count: 7};");
    assert(nestedUnion);
    const auto nestedPath = nestedUnion.Value().FindValue("value")->UnionPath();
    assert(nestedPath.size() == 2);
    assert(nestedPath[0] == "Inner" && nestedPath[1] == "Numbers");
    const auto outerSchema = nestedUnion.Value().FindSchema("Outer");
    assert(outerSchema && outerSchema->UnionBranchName(1) == "Numbers");
    const auto numbersPath = outerSchema->UnionBranchPath(1);
    assert(numbersPath.size() == 2 && numbersPath[0] == "Inner" && numbersPath[1] == "Numbers");

    const auto declarations = schemas.Value().Declarations();
    assert(declarations.size() == 6);
    assert(declarations.front().kind == tlps::DeclarationKind::Struct);
    assert(declarations.front().span.length > 0);

    tlps::ParseOptions tokenLimitedOptions;
    tokenLimitedOptions.limits.maxTokens = 2;
    const auto tokenLimited = tlps::Parse("const value = 1;", tokenLimitedOptions);
    assert(!tokenLimited && tokenLimited.Error().front().code == tlps::ErrorCode::TokenLimit);
    tlps::ParseOptions valueNodeLimitedOptions;
    valueNodeLimitedOptions.limits.maxValueNodes = 1;
    const auto valueNodeLimited = tlps::Parse("const value = [1];", valueNodeLimitedOptions);
    assert(!valueNodeLimited && valueNodeLimited.Error().front().code == tlps::ErrorCode::ValueLimit);
    tlps::ParseOptions numberLimitedOptions;
    numberLimitedOptions.limits.maxNumberDigits = 2;
    const auto numberLimited = tlps::Parse("const value = 123;", numberLimitedOptions);
    assert(!numberLimited && numberLimited.Error().front().code == tlps::ErrorCode::InputLimit);
    tlps::ParseOptions typeNodeLimitedOptions;
    typeNodeLimitedOptions.limits.maxTypeNodes = 0;
    const auto typeNodeLimited = tlps::Parse("const value: int32 = 1;", typeNodeLimitedOptions);
    assert(!typeNodeLimited && typeNodeLimited.Error().front().code == tlps::ErrorCode::TypeLimit);
    tlps::ParseOptions typeDepthLimitedOptions;
    typeDepthLimitedOptions.limits.maxTypeDepth = 0;
    const auto typeDepthLimited = tlps::Parse("const value: array<int32> = [];", typeDepthLimitedOptions);
    assert(!typeDepthLimited && typeDepthLimited.Error().front().code == tlps::ErrorCode::TypeLimit);
    tlps::ParseOptions keyBytesLimitedOptions;
    keyBytesLimitedOptions.limits.maxKeyBytes = 2;
    const auto keyBytesLimited = tlps::Parse("const value = {name: 1};", keyBytesLimitedOptions);
    assert(!keyBytesLimited && keyBytesLimited.Error().front().code == tlps::ErrorCode::InputLimit);
    tlps::ParseOptions arrayTotalLimitedOptions;
    arrayTotalLimitedOptions.limits.maxTotalArrayEntries = 0;
    const auto arrayTotalLimited = tlps::Parse("const value = [1];", arrayTotalLimitedOptions);
    assert(!arrayTotalLimited && arrayTotalLimited.Error().front().code == tlps::ErrorCode::InputLimit);
    tlps::ParseOptions declarationLimitedOptions;
    declarationLimitedOptions.limits.maxDeclarations = 0;
    const auto declarationLimited = tlps::Parse("const value = 1;", declarationLimitedOptions);
    assert(!declarationLimited && declarationLimited.Error().front().code == tlps::ErrorCode::InputLimit);

    tlps::ParseOptions identifierLimitedOptions;
    identifierLimitedOptions.limits.maxIdentifierBytes = 5;
    const auto identifierLimited = tlps::Parse("const x = {longer: 1};", identifierLimitedOptions);
    assert(!identifierLimited && identifierLimited.Error().front().code == tlps::ErrorCode::InputLimit);
    const auto identifierAtLimit = tlps::Parse("const x = {value: 1};", identifierLimitedOptions);
    assert(identifierAtLimit);

    const auto reference = tlps::Parse("const first = \"ok\"; const second = first;");
    assert(reference);
    assert(reference.Value().FindValue("second")->Origin() == "const reference");
    assert(reference.Value().FindValue("second")->Reference() == "first");
    return 0;
}
