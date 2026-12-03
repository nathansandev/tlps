#include <tlps/tlps.hpp>

#include <cassert>
#include <sstream>
#include <string>
#include <type_traits>

int main()
{
    static_assert(std::is_move_constructible_v<tlps::Document>);
    const auto parsed = tlps::Parse("const count = 42;\nconst active = true;\ndefault count;\n");
    assert(parsed);
    const tlps::Document& document = parsed.Value();
    assert(document.Names().size() == 2);
    assert(document.DefaultName() == "count");
    const auto value = document.FindValue("count");
    assert(value.has_value());
    assert(value->Kind() == tlps::ValueKind::Number);
    assert(value->AsNumber().Value().Int64().Value() == 42);
    assert(document.Canonical().Value() == "const count = 42;\nconst active = true;\ndefault count;\n");

    const auto invalid = tlps::Parse("const value = missing;");
    assert(!invalid);
    assert(invalid.Error().front().code == tlps::ErrorCode::UnknownReference);

    const auto lowerCaseApi = tlps::parse("struct Item { count: int32; }\nconst item = Item{count = 7};\n");
    assert(lowerCaseApi);
    const auto lowerCaseValue = tlps::find_value(lowerCaseApi.Value(), "item");
    const auto lowerCaseSchema = tlps::find_schema(lowerCaseApi.Value(), "Item");
    assert(lowerCaseValue && lowerCaseSchema);
    const auto lowerCaseCount = lowerCaseValue->Find("count");
    assert(lowerCaseCount);
    const auto lowerCaseNumber = tlps::as_number(*lowerCaseCount);
    assert(lowerCaseNumber && lowerCaseNumber.Value().Int64().Value() == 7);
    assert(
        tlps::canonical(lowerCaseApi.Value()).Value()
        == "struct Item {\n    count: int32;\n};\nconst item = Item{count = 7};\n"
    );
    std::istringstream stream("const streamed = 3;");
    const auto streamed = tlps::parse(stream);
    assert(streamed && tlps::find_value(streamed.Value(), "streamed"));
    return 0;
}
