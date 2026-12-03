#include <tlps/number.hpp>

#include <cassert>

int main()
{
    const auto parsed = tlps::Number::Parse("1_024.00");
    assert(parsed);
    assert(parsed.Value().String() == "1_024.00");
    assert(parsed.Value().Canonical() == "1024");
    assert(parsed.Value().IsIntegral());
    assert(parsed.Value().Int64().Value() == 1024);

    const auto fraction = tlps::Number::Parse("1.25");
    assert(fraction);
    assert(!fraction.Value().Int64());
    assert(!tlps::Number::Parse("1__2"));
    assert(!tlps::Number::Parse(".5"));
    const auto precise = tlps::Number::Parse("18446744073709551615");
    assert(precise && precise.Value().IsIntegral());
    assert(precise.Value().Uint64().Value() == 18446744073709551615ULL);
    assert(!precise.Value().Int64());
    const auto exponentIntegral = tlps::Number::Parse("1.20e1");
    assert(exponentIntegral && exponentIntegral.Value().IsIntegral());
    assert(exponentIntegral.Value().Canonical() == "12");
    const auto exponentInteger = tlps::Number::Parse("1e+2");
    assert(exponentInteger && exponentInteger.Value().Int64().Value() == 100);
    const auto exactExponent = tlps::Number::Parse("1.250e2");
    assert(exactExponent && exactExponent.Value().String() == "1.250e2");
    assert(exactExponent.Value().Canonical() == "125");
    const auto normalizedFraction = tlps::Number::Parse("1_000.50e-1");
    assert(normalizedFraction && normalizedFraction.Value().Canonical() == "100.05");
    const auto negativeZero = tlps::Number::Parse("-0.0");
    assert(negativeZero && negativeZero.Value().String() == "-0.0");
    assert(negativeZero.Value().Canonical() == "0");

    const char* zeroLexemes[]
        = {"0", "-0", "0.000", "-0.000", "0e20", "0e21", "-0.0e+21", "0e2147483648", "-0.00e-2147483649"};
    for (const char* lexeme : zeroLexemes)
    {
        const auto zero = tlps::Number::Parse(lexeme);
        assert(zero);
        assert(zero.Value().Int64().Value() == 0);
        assert(zero.Value().Uint64().Value() == 0ULL);
    }

    const auto largeInteger = tlps::Number::Parse("1e21");
    assert(largeInteger && largeInteger.Value().IsIntegral());
    assert(!largeInteger.Value().Int64());
    assert(!largeInteger.Value().Uint64());
    return 0;
}
