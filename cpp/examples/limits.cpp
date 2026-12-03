#include <tlps/tlps.hpp>

#include <iostream>
#include <string>
#include <vector>

int main()
{
    tlps::ParseOptions parseOptions;
    parseOptions.limits.maxInputBytes = 8;
    const auto oversized = tlps::Parse("const value = 1;", parseOptions);
    if (oversized || oversized.Error().empty())
        return 1;

    const auto parsed = tlps::Parse("const values = [1, 2];");
    if (!parsed)
        return 1;
    const auto values = parsed.Value().FindValue("values");
    if (!values)
        return 1;

    tlps::ConversionOptions conversionOptions;
    conversionOptions.limits.maxConversionNodes = 1;
    const auto converted = tlps::FromValue<std::vector<int>>(*values, conversionOptions);
    if (converted)
        return 1;

    std::cout << "parse=" << tlps::ErrorCodeName(oversized.Error().front().code) << '\n';
    std::cout << "conversion=" << tlps::ErrorCodeName(converted.Error().code) << '\n';
    return 0;
}
