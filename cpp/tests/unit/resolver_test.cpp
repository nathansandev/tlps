#include <tlps/document.hpp>

#include <cassert>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace
{

bool HasCode(const tlps::Result<tlps::Document, std::vector<tlps::Diagnostic>>& result, tlps::ErrorCode code)
{
    if (result)
        return false;
    for (const auto& diagnostic : result.Error())
        if (diagnostic.code == code)
            return true;
    return false;
}

void AssertLimitPosition(
    const tlps::Result<tlps::Document, std::vector<tlps::Diagnostic>>& result, tlps::ErrorCode code, std::size_t offset,
    std::size_t length
)
{
    assert(!result);
    assert(!result.Error().empty());
    assert(result.Error().front().code == code);
    assert(result.Error().front().span.offset == offset);
    assert(result.Error().front().span.length == length);
}

} // namespace

int main()
{
    const auto document = tlps::Parse(
        "type Small = uint8;\n"
        "enum Mode: string { Ready = \"ready\"; Disabled = \"disabled\"; }\n"
        "const seed: Small = 7;\n"
        "struct Item { id: Small; mode: Mode; note: optional<string>; retries: uint8 = 2; attempts = 3; }\n"
        "const item = Item{id = seed, mode = \"ready\"};\n"
        "const pair: tuple<Small, number> = [7, 1.5];\n"
        "default item;"
    );
    assert(document);
    assert(document.Value().Names().size() == 3);
    assert(document.Value().DefaultName() == "item");
    const auto item = document.Value().FindValue("item");
    assert(item && item->StructName() == "Item");
    assert(item->Find("id")->AsNumber().Value().Uint64().Value() == 7);
    assert(item->Find("mode")->EnumName() == "Mode");
    assert(item->Find("mode")->EnumMember() == "Ready");
    assert(item->Find("retries")->AsNumber().Value().Uint64().Value() == 2);
    assert(item->Find("attempts")->AsNumber().Value().Uint64().Value() == 3);
    assert(item->IsFieldAbsent("note"));
    assert(document.Value().FindSchema("Item")->FieldRequired(0));
    assert(document.Value().FindSchema("Item")->FieldOptional(2));
    assert(document.Value().FindSchema("Item")->FieldType(4) == "number");
    assert(
        document.Value().Canonical().Value().find(
            "const item = Item{retries = 2, attempts = 3, id = 7, mode = \"ready\"};"
        )
        != std::string::npos
    );

    const auto typedDefaults
        = tlps::Parse("type Port = uint16;\n"
                      "struct Defaults { host: string = \"localhost\"; port: Port = 8080; retries: uint8 = 3; }\n"
                      "const value = Defaults{};");
    assert(typedDefaults);
    const auto defaultValues = typedDefaults.Value().FindValue("value");
    assert(defaultValues);
    assert(defaultValues->Find("host")->DeclaredType().empty());
    assert(defaultValues->Find("port")->DeclaredType() == "Port");
    assert(defaultValues->Find("retries")->DeclaredType().empty());

    const auto unionDocument = tlps::Parse("type Strings = map<string>;\n"
                                           "type Numbers = map<number>;\n"
                                           "type Data = Strings | Numbers;\n"
                                           "const selected: Data = {\"$type\": \"Numbers\", count: 5};");
    assert(unionDocument);
    const auto selected = unionDocument.Value().FindValue("selected");
    assert(selected && selected->UnionDiscriminator() == "Numbers");
    assert(selected->UnionBranch() == "alias:Numbers");
    assert(selected->UnionDiscriminatorSpan().offset == unionDocument.Value().Source().find("\"$type\""));
    assert(selected->Keys().size() == 1 && selected->Keys().front() == "count");
    assert(unionDocument.Value().Canonical().Value().find("\"$type\": \"Numbers\"") != std::string::npos);
    const auto dataSchema = unionDocument.Value().FindSchema("Data");
    assert(dataSchema && dataSchema->UnionRequiresDiscriminator());
    assert(dataSchema->UnionBranchCount() == 2);
    assert(dataSchema->UnionBranchName(0) == "Strings");
    assert(dataSchema->UnionBranchName(1) == "Numbers");

    const auto unionNamedSchema = tlps::Parse("type union = string;\n"
                                              "const value: union = \"schema lookup\";");
    assert(unionNamedSchema);
    assert(unionNamedSchema.Value().FindSchema("union"));
    assert(unionNamedSchema.Value().FindValue("value")->AsString().Value() == "schema lookup");
    assert(
        unionNamedSchema.Value().Canonical().Value().find("const value: union = \"schema lookup\";")
        != std::string::npos
    );

    const auto guarded = tlps::Parse("struct Node { children: array<Node>; next: Node | null; }\n"
                                     "const root = Node{children = [], next = null};");
    assert(guarded);
    assert(guarded.Value().FindValue("root")->StructName() == "Node");

    assert(HasCode(tlps::Parse("const first = later; const later = 1;"), tlps::ErrorCode::UnknownReference));
    assert(HasCode(tlps::Parse("type First = Later; type Later = string;"), tlps::ErrorCode::UnknownType));
    const auto structConstConflict = tlps::Parse("struct Weapon { name = \"\" } const Weapon = 1;");
    assert(!structConstConflict);
    assert(structConstConflict.Error().front().code == tlps::ErrorCode::StructConstConflict);
    assert(structConstConflict.Error().front().span.offset == 34);
    assert(HasCode(tlps::Parse("const Weapon = 1; struct Weapon { name = \"\" }"), tlps::ErrorCode::StructConstConflict)
    );
    assert(HasCode(tlps::Parse("const value = 1; const value = 2;"), tlps::ErrorCode::DuplicateDeclaration));
    const auto unknownTypeConstructor = tlps::Parse("const x: Array<string> = [];");
    assert(!unknownTypeConstructor);
    assert(unknownTypeConstructor.Error().front().code == tlps::ErrorCode::UnknownType);
    assert(unknownTypeConstructor.Error().front().span.offset == 9);
    const auto malformedTypeConstructor = tlps::Parse("const x: Array<string = [];");
    assert(!malformedTypeConstructor);
    assert(malformedTypeConstructor.Error().front().code == tlps::ErrorCode::Syntax);
    const auto typeArity = tlps::Parse("type X = map<string, bool>;");
    assert(!typeArity);
    assert(typeArity.Error().front().code == tlps::ErrorCode::TypeMismatch);
    assert(typeArity.Error().front().span.offset == 25);
    assert(typeArity.Error().front().span.length == 1);
    assert(typeArity.Error().front().span.line == 1);
    assert(typeArity.Error().front().span.column == 26);
    const auto reservedConstant = tlps::Parse("const string = 1;");
    assert(!reservedConstant && reservedConstant.Error().front().code == tlps::ErrorCode::Syntax);
    assert(reservedConstant.Error().front().span.offset == 6);
    assert(reservedConstant.Error().front().span.length == 6);
    assert(reservedConstant.Error().front().span.line == 1);
    assert(reservedConstant.Error().front().span.column == 7);
    assert(HasCode(tlps::Parse("type Loop = array<Loop>;"), tlps::ErrorCode::UnknownType));
    assert(HasCode(tlps::Parse("struct Node { next: Node; }"), tlps::ErrorCode::UnguardedRecursion));
    assert(HasCode(
        tlps::Parse("struct Config { name: optional<string> = null; }"), tlps::ErrorCode::InvalidOptionalDefault
    ));
    assert(HasCode(tlps::Parse("struct Item { name: string; } const item = Item{};"), tlps::ErrorCode::MissingField));
    assert(HasCode(tlps::Parse("enum Mode: uint8 { First = 1; Second = 1.0; }"), tlps::ErrorCode::DuplicateEnumMember));
    assert(
        HasCode(tlps::Parse("type Choice = int32 | number; const value: Choice = 1;"), tlps::ErrorCode::AmbiguousType)
    );
    const auto duplicateBranch = tlps::Parse("type Choice = string | string;");
    assert(!duplicateBranch && duplicateBranch.Error().front().code == tlps::ErrorCode::DuplicateBranch);
    assert(duplicateBranch.Error().front().span.offset == 5);
    assert(duplicateBranch.Error().front().span.line == 1);
    assert(duplicateBranch.Error().front().span.column == 6);
    const auto nestedOptional = tlps::Parse("type X = optional<optional<string>>;");
    assert(!nestedOptional && nestedOptional.Error().front().code == tlps::ErrorCode::InvalidOptional);
    assert(nestedOptional.Error().front().span.offset == 33);
    assert(nestedOptional.Error().front().span.length == 1);
    assert(nestedOptional.Error().front().span.line == 1);
    assert(nestedOptional.Error().front().span.column == 34);
    const auto optionalNestedComposite = tlps::Parse("const x: array<optional<string>> = [];");
    assert(!optionalNestedComposite);
    assert(optionalNestedComposite.Error().front().code == tlps::ErrorCode::InvalidOptional);
    assert(optionalNestedComposite.Error().front().span.offset == 6);
    assert(optionalNestedComposite.Error().front().span.line == 1);
    assert(optionalNestedComposite.Error().front().span.column == 7);
    assert(HasCode(tlps::Parse("const empty = [];"), tlps::ErrorCode::EmptyInference));
    assert(HasCode(tlps::Parse("const empty: any = {};"), tlps::ErrorCode::EmptyInference));
    assert(HasCode(tlps::Parse("const value = {key: 1, key: 2};"), tlps::ErrorCode::DuplicateKey));

    const auto nonFinalDefault = tlps::Parse("const x = 1; default x; const y = 2;");
    assert(!nonFinalDefault);
    assert(nonFinalDefault.Error().front().code == tlps::ErrorCode::DefaultNotFinal);
    assert(tlps::ErrorCodeName(nonFinalDefault.Error().front().code) == "default-not-final");
    assert(nonFinalDefault.Error().front().span.offset == 24);

    const auto referenceMetadata = tlps::Parse("const base = { value: 1_000, label: \"base\" };\n"
                                               "const copy = base;\n"
                                               "const list = [base, copy,];\n"
                                               "default copy;");
    assert(referenceMetadata);
    const auto referenceDeclarations = referenceMetadata.Value().Declarations();
    assert((referenceDeclarations[1].directReferences == std::vector<std::string>{"base"}));
    assert((referenceDeclarations[2].directReferences == std::vector<std::string>{"base", "copy"}));
    const auto referenceList = referenceMetadata.Value().FindValue("list");
    assert(referenceList);
    const auto firstReference = referenceList->At(0).Value();
    const auto copiedReference = referenceList->At(1).Value();
    assert(firstReference.Reference() == "base");
    assert(copiedReference.Reference() == "base");

    tlps::ParseOptions enumLimitOptions;
    enumLimitOptions.limits.maxEnumMembers = 1;
    const auto enumLimit = tlps::Parse("enum Mode: string { a = \"a\"; b = \"b\"; }", enumLimitOptions);
    assert(!enumLimit && enumLimit.Error().front().code == tlps::ErrorCode::InputLimit);
    assert(enumLimit.Error().front().span.offset == 29);
    assert(enumLimit.Error().front().span.line == 1);
    assert(enumLimit.Error().front().span.column == 30);

    const auto optionalPresence
        = tlps::Parse("struct Config {\n"
                      "    required: string\n"
                      "    optional: optional<string>\n"
                      "    retries: uint8 = 3\n"
                      "}\n"
                      "const config = Config!{required = \"ok\", \"future-field\" = [1, 2,],};");
    assert(optionalPresence);
    const auto configValue = optionalPresence.Value().FindValue("config");
    assert(configValue);
    const auto configKeys = configValue->Keys();
    assert(configKeys.size() == 3);
    assert(configKeys[0] == "retries" && configKeys[1] == "required" && configKeys[2] == "future-field");
    assert(
        optionalPresence.Value().Canonical().Value()
        == "struct Config {\n"
           "    required: string;\n"
           "    optional: optional<string>;\n"
           "    retries: uint8 = 3;\n"
           "};\n"
           "const config = Config!{retries = 3, required = \"ok\", \"future-field\" = [1, 2]};\n"
    );

    const auto presence = tlps::Parse("struct Presence { required: string; defaulted: string = \"fallback\"; "
                                      "inferred = 4; maybe: optional<string>; nullable: string | null; }\n"
                                      "const value = Presence{required = \"present\", nullable = null};");
    assert(presence);
    const auto presenceSchema = presence.Value().FindSchema("Presence");
    assert(presenceSchema && presenceSchema->FieldRequired(0));
    assert(!presenceSchema->FieldRequired(1) && presenceSchema->FieldHasDefault(1));
    assert(!presenceSchema->FieldRequired(2) && presenceSchema->FieldHasDefault(2));
    assert(presenceSchema->FieldType(2) == "number");
    assert(presenceSchema->FieldOptional(3) && !presenceSchema->FieldRequired(3));
    assert(!presenceSchema->FieldOptional(4) && presenceSchema->FieldRequired(4));
    const auto presenceValue = presence.Value().FindValue("value");
    assert(presenceValue && presenceValue->Find("defaulted")->AsString().Value() == "fallback");
    assert(presenceValue->Find("inferred")->AsNumber().Value().Uint64().Value() == 4);
    assert(presenceValue->IsFieldAbsent("maybe"));
    assert(presenceValue->Find("nullable")->Kind() == tlps::ValueKind::Null);

    assert(
        HasCode(tlps::Parse("struct Presence { value: string; } const x = Presence{};"), tlps::ErrorCode::MissingField)
    );
    assert(HasCode(
        tlps::Parse("struct Presence { value: optional<string> = null; }"), tlps::ErrorCode::InvalidOptionalDefault
    ));
    assert(HasCode(tlps::Parse("type Forward = Later; type Later = string;"), tlps::ErrorCode::UnknownType));
    assert(HasCode(
        tlps::Parse("enum Mode: string { Ready = \"ready\"; } const value: Mode = \"other\";"),
        tlps::ErrorCode::TypeMismatch
    ));
    assert(HasCode(tlps::Parse("type Alias = int8; const value: Alias = 128;"), tlps::ErrorCode::NumericRange));
    assert(HasCode(tlps::Parse("const value: float32 = 1e39;"), tlps::ErrorCode::NumericRange));
    assert(HasCode(tlps::Parse("const value: float64 = 1e400;"), tlps::ErrorCode::NumericRange));
    assert(HasCode(tlps::Parse("struct Node { next: Node | string; }"), tlps::ErrorCode::UnguardedRecursion));
    assert(HasCode(
        tlps::Parse("struct First { second: array<Second>; } struct Second { first: First; }"),
        tlps::ErrorCode::UnknownType
    ));
    tlps::ParseOptions shallowValueOptions;
    shallowValueOptions.limits.maxDepth = 2;
    assert(HasCode(tlps::Parse("const value = [[[[0]]]];", shallowValueOptions), tlps::ErrorCode::ValueLimit));
    tlps::ParseOptions shallowTypeOptions;
    shallowTypeOptions.limits.maxTypeDepth = 2;
    assert(HasCode(
        tlps::Parse("const value: array<array<array<int32>>> = [];", shallowTypeOptions), tlps::ErrorCode::TypeLimit
    ));

    tlps::ParseOptions fixtureTypeDepthOptions;
    fixtureTypeDepthOptions.limits.maxTypeDepth = 3;
    const auto fixtureTypeDepth = tlps::Parse(
        "const value: array<array<array<array<array<array<array<array<string>>>>>>>> = [];", fixtureTypeDepthOptions
    );
    assert(!fixtureTypeDepth && fixtureTypeDepth.Error().front().code == tlps::ErrorCode::TypeLimit);
    assert(fixtureTypeDepth.Error().front().span.offset == 31);
    assert(fixtureTypeDepth.Error().front().span.line == 1);
    assert(fixtureTypeDepth.Error().front().span.column == 32);

    tlps::ParseOptions deepValueOptions;
    deepValueOptions.limits.maxDepth = 3;
    const auto deepValue = tlps::Parse("const value = [[[[[[[[1]]]]]]]];", deepValueOptions);
    assert(!deepValue && deepValue.Error().front().code == tlps::ErrorCode::ValueLimit);
    assert(deepValue.Error().front().span.offset == 17);
    assert(deepValue.Error().front().span.line == 1);
    assert(deepValue.Error().front().span.column == 18);

    const auto arrayIndexMismatch
        = tlps::Parse("const values: array<int32> = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, \"bad\"];");
    assert(!arrayIndexMismatch && arrayIndexMismatch.Error().front().code == tlps::ErrorCode::TypeMismatch);
    assert(arrayIndexMismatch.Error().front().span.offset == 61);
    assert(arrayIndexMismatch.Error().front().span.line == 1);
    assert(arrayIndexMismatch.Error().front().span.column == 62);
    assert(arrayIndexMismatch.Error().front().path == "/values/values/10");

    tlps::ParseOptions hostileDepthOptions;
    hostileDepthOptions.limits.maxDepth = std::numeric_limits<std::size_t>::max();
    hostileDepthOptions.limits.maxTypeDepth = std::numeric_limits<std::size_t>::max();
    std::string hostileType = "const value: ";
    for (std::size_t index = 0; index < 256; ++index)
        hostileType += "array<";
    hostileType += "int32";
    for (std::size_t index = 0; index < 256; ++index)
        hostileType += ">";
    hostileType += " = 1;";
    assert(HasCode(tlps::Parse(hostileType, hostileDepthOptions), tlps::ErrorCode::TypeLimit));

    std::string hostileValue = "const value = ";
    for (std::size_t index = 0; index < 256; ++index)
        hostileValue += "[";
    hostileValue += "0";
    for (std::size_t index = 0; index < 256; ++index)
        hostileValue += "]";
    hostileValue += ";";
    assert(HasCode(tlps::Parse(hostileValue, hostileDepthOptions), tlps::ErrorCode::ValueLimit));

    std::string hostileAliasGraph = "type Alias0 = map<string>;\n";
    for (std::size_t index = 1; index < 256; ++index)
        hostileAliasGraph += "type Alias" + std::to_string(index) + " = Alias" + std::to_string(index - 1) + ";\n";
    hostileAliasGraph += "type Choice = Alias255 | map<number>;";
    assert(HasCode(tlps::Parse(hostileAliasGraph, hostileDepthOptions), tlps::ErrorCode::TypeLimit));

    assert(HasCode(
        tlps::Parse(
            "type First = string; type Second = First; type Third = Second; type Loop = array<Loop>;",
            hostileDepthOptions
        ),
        tlps::ErrorCode::UnknownType
    ));

    tlps::ParseOptions shallowGraphOptions;
    shallowGraphOptions.limits.maxTypeDepth = 0;
    assert(HasCode(
        tlps::Parse("type NullValue = null; struct Node { next: Node | NullValue; }", shallowGraphOptions),
        tlps::ErrorCode::TypeLimit
    ));

    const auto mixed = tlps::Parse("const values = [1, \"text\"]; const narrowed: array<number> = values;");
    assert(HasCode(mixed, tlps::ErrorCode::TypeMismatch));

    tlps::ParseOptions validationLimit;
    validationLimit.limits.maxValidationWork = 0;
    assert(HasCode(tlps::Parse("const value: int32 = 1;", validationLimit), tlps::ErrorCode::ValidationLimit));

    tlps::ParseOptions unionLimit;
    unionLimit.limits.maxUnionWork = 0;
    assert(HasCode(
        tlps::Parse("type Choice = bool | string; const value: Choice = true;", unionLimit), tlps::ErrorCode::UnionLimit
    ));

    tlps::ParseOptions typeNodeLimit;
    typeNodeLimit.limits.maxTypeNodes = 1;
    assert(HasCode(tlps::Parse("const value: array<int32> = [];", typeNodeLimit), tlps::ErrorCode::TypeLimit));

    const std::string fieldLimitSource = "struct Item { first = 1; overflow = 2; }";
    tlps::ParseOptions fieldLimitOptions;
    fieldLimitOptions.limits.maxStructFields = 1;
    const auto fieldLimit = tlps::Parse(fieldLimitSource, fieldLimitOptions);
    AssertLimitPosition(fieldLimit, tlps::ErrorCode::InputLimit, fieldLimitSource.find("overflow"), 8);

    const std::string mapLimitSource = "const value = {\"$type\": \"Item\", first: 1, overflow: 2};";
    tlps::ParseOptions mapLimitOptions;
    mapLimitOptions.limits.maxMapEntries = 1;
    const auto mapLimit = tlps::Parse(mapLimitSource, mapLimitOptions);
    const std::size_t excessMapValue = mapLimitSource.find("overflow: ") + std::string_view("overflow: ").size();
    AssertLimitPosition(mapLimit, tlps::ErrorCode::InputLimit, excessMapValue, 1);

    const std::string unionLimitSource = "type Choice = number | string | bool;";
    tlps::ParseOptions unionBranchLimitOptions;
    unionBranchLimitOptions.limits.maxUnionBranches = 2;
    const auto unionBranchLimit = tlps::Parse(unionLimitSource, unionBranchLimitOptions);
    AssertLimitPosition(unionBranchLimit, tlps::ErrorCode::UnionLimit, unionLimitSource.find("bool"), 4);

    const std::string typeNodeLimitSource = "const value: tuple<int32, map<string>> = [1, {}];";
    tlps::ParseOptions nestedTypeNodeLimitOptions;
    nestedTypeNodeLimitOptions.limits.maxTypeNodes = 3;
    const auto nestedTypeNodeLimit = tlps::Parse(typeNodeLimitSource, nestedTypeNodeLimitOptions);
    AssertLimitPosition(
        nestedTypeNodeLimit, tlps::ErrorCode::TypeLimit, typeNodeLimitSource.find("map<string>"),
        std::string_view("map<string>").size()
    );

    const std::string valueNodeLimitSource = "const value = [0, 1, 2];";
    tlps::ParseOptions valueNodeLimitOptions;
    valueNodeLimitOptions.limits.maxValueNodes = 3;
    const auto valueNodeLimit = tlps::Parse(valueNodeLimitSource, valueNodeLimitOptions);
    AssertLimitPosition(valueNodeLimit, tlps::ErrorCode::ValueLimit, valueNodeLimitSource.find("2]"), 1);
    return 0;
}
