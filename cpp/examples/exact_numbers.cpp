#include <tlps/tlps.hpp>

#include <iostream>

int main()
{
    const auto parsed = tlps::Parse("const grouped = 1_024.00;\n"
                                    "const maximum = 18446744073709551615;\n"
                                    "const scaled = 1.20e1;\n");
    if (!parsed)
        return 1;

    const auto grouped = parsed.Value().FindValue("grouped");
    const auto maximum = parsed.Value().FindValue("maximum");
    const auto scaled = parsed.Value().FindValue("scaled");
    if (!grouped || !maximum || !scaled)
        return 1;

    const auto groupedNumber = grouped->AsNumber();
    const auto maximumNumber = maximum->AsNumber();
    const auto scaledNumber = scaled->AsNumber();
    if (!groupedNumber || !maximumNumber || !scaledNumber)
        return 1;
    const auto groupedInteger = groupedNumber.Value().Int64();
    const auto maximumInteger = maximumNumber.Value().Uint64();
    const auto scaledInteger = scaledNumber.Value().Int64();
    if (!groupedInteger || !maximumInteger || !scaledInteger)
        return 1;

    std::cout << "grouped.lexeme=" << groupedNumber.Value().String() << '\n';
    std::cout << "grouped.spelling=" << groupedNumber.Value().Canonical() << '\n';
    std::cout << "grouped.int64=" << groupedInteger.Value() << '\n';
    std::cout << "maximum.uint64=" << maximumInteger.Value() << '\n';
    std::cout << "scaled.spelling=" << scaledNumber.Value().Canonical() << '\n';
    std::cout << "scaled.int64=" << scaledInteger.Value() << '\n';
    return 0;
}
