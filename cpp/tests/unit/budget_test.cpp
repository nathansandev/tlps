#include "lexer/lexer.hpp"

#include <tlps/detail/budget.hpp>
#include <tlps/tlps.hpp>

#include <cassert>
#include <map>
#include <string>
#include <vector>

int main()
{
    const std::string input = "const value = 1;";
    tlps::ParseOptions options;
    options.limits.maxInputBytes = input.size();
    assert(tlps::Parse(input, options));
    --options.limits.maxInputBytes;
    const auto inputLimit = tlps::Parse(input, options);
    assert(!inputLimit && inputLimit.Error().front().code == tlps::ErrorCode::InputLimit);

    const tlps::detail::lexer::Source tokenSource(input);
    const auto unrestrictedTokens = tlps::detail::lexer::Lexer::Scan(tokenSource, 64);
    options = {};
    options.limits.maxTokens = unrestrictedTokens.tokens.size();
    assert(tlps::Parse(input, options));
    --options.limits.maxTokens;
    const auto tokenLimit = tlps::Parse(input, options);
    assert(!tokenLimit && tokenLimit.Error().front().code == tlps::ErrorCode::TokenLimit);

    const std::string declarations = "const a = 1; const b = 2;";
    options = {};
    options.limits.maxDeclarations = 2;
    assert(tlps::Parse(declarations, options));
    options.limits.maxDeclarations = 1;
    const auto declarationLimit = tlps::Parse(declarations, options);
    assert(!declarationLimit && declarationLimit.Error().front().code == tlps::ErrorCode::InputLimit);

    const std::string nested = "const values = [[1]];";
    options = {};
    options.limits.maxDepth = 3;
    assert(tlps::Parse(nested, options));
    options.limits.maxDepth = 2;
    const auto depthLimit = tlps::Parse(nested, options);
    assert(!depthLimit && depthLimit.Error().front().code == tlps::ErrorCode::ValueLimit);

    options = {};
    options.limits.maxValueNodes = 3;
    assert(tlps::Parse("const values = [1, 2];", options));
    options.limits.maxValueNodes = 2;
    const auto nodeLimit = tlps::Parse("const values = [1, 2];", options);
    assert(!nodeLimit && nodeLimit.Error().front().code == tlps::ErrorCode::ValueLimit);

    options = {};
    options.limits.maxTypeDepth = 2;
    options.limits.maxTypeNodes = 2;
    assert(tlps::Parse("const values: array<int32> = [1];", options));
    options.limits.maxTypeDepth = 1;
    const auto typeDepthLimit = tlps::Parse("const values: array<int32> = [1];", options);
    assert(!typeDepthLimit && typeDepthLimit.Error().front().code == tlps::ErrorCode::TypeLimit);
    options.limits.maxTypeDepth = 2;
    options.limits.maxTypeNodes = 1;
    const auto typeNodeLimit = tlps::Parse("const values: array<int32> = [1];", options);
    assert(!typeNodeLimit && typeNodeLimit.Error().front().code == tlps::ErrorCode::TypeLimit);

    options = {};
    options.limits.maxStringBytes = 3;
    assert(tlps::Parse("const value = \"abc\";", options));
    options.limits.maxStringBytes = 2;
    const auto stringLimit = tlps::Parse("const value = \"abc\";", options);
    assert(!stringLimit && stringLimit.Error().front().code == tlps::ErrorCode::InputLimit);

    options = {};
    options.limits.maxArrayEntries = 2;
    options.limits.maxTotalArrayEntries = 2;
    assert(tlps::Parse("const values = [1, 2];", options));
    options.limits.maxTotalArrayEntries = 1;
    const auto totalArrayLimit = tlps::Parse("const values = [1, 2];", options);
    assert(!totalArrayLimit && totalArrayLimit.Error().front().code == tlps::ErrorCode::InputLimit);
    options.limits.maxTotalArrayEntries = 2;
    options.limits.maxArrayEntries = 1;
    const auto arrayLimit = tlps::Parse("const values = [1, 2];", options);
    assert(!arrayLimit && arrayLimit.Error().front().code == tlps::ErrorCode::InputLimit);

    const std::string mapText = "const values = {a: 1, b: 2};";
    options = {};
    options.limits.maxMapEntries = 2;
    options.limits.maxTotalMapEntries = 2;
    options.limits.maxKeyBytes = 2;
    assert(tlps::Parse(mapText, options));
    options.limits.maxTotalMapEntries = 1;
    const auto totalMapLimit = tlps::Parse(mapText, options);
    assert(!totalMapLimit && totalMapLimit.Error().front().code == tlps::ErrorCode::InputLimit);
    options.limits.maxTotalMapEntries = 2;
    options.limits.maxMapEntries = 1;
    const auto mapLimit = tlps::Parse(mapText, options);
    assert(!mapLimit && mapLimit.Error().front().code == tlps::ErrorCode::InputLimit);
    options.limits.maxMapEntries = 2;
    options.limits.maxKeyBytes = 1;
    const auto keyLimit = tlps::Parse(mapText, options);
    assert(!keyLimit && keyLimit.Error().front().code == tlps::ErrorCode::InputLimit);

    const std::string objectKeyBytesSource = "const value = {a: 1, bcde: 2};";
    options = {};
    options.limits.maxKeyBytes = 4;
    const auto objectKeyBytesLimit = tlps::Parse(objectKeyBytesSource, options);
    assert(!objectKeyBytesLimit && objectKeyBytesLimit.Error().front().code == tlps::ErrorCode::InputLimit);
    assert(objectKeyBytesLimit.Error().front().path == "/values/value");
    assert(objectKeyBytesLimit.Error().front().span.offset == objectKeyBytesSource.find("bcde"));

    const std::string referenced = "const first = 1; const second = first;";
    options = {};
    options.limits.maxConstReferenceWork = 1;
    options.limits.maxReferenceWork = 1;
    options.limits.maxValueNodes = 2;
    assert(tlps::Parse(referenced, options));
    options.limits.maxConstReferenceWork = 0;
    const auto referenceLimit = tlps::Parse(referenced, options);
    assert(!referenceLimit && referenceLimit.Error().front().code == tlps::ErrorCode::ReferenceLimit);

    options = {};
    options.limits.maxDiagnostics = 1;
    options.limits.maxDiagnosticRecords = 1;
    const auto diagnosticLimit = tlps::Parse("?", options);
    assert(!diagnosticLimit);
    assert(diagnosticLimit.Error().size() == 2);
    assert(diagnosticLimit.Error().back().code == tlps::ErrorCode::DiagnosticLimit);
    assert(diagnosticLimit.Error().front().severity == tlps::DiagnosticSeverity::Error);

    const auto duplicate = tlps::Parse("struct Item { name: string; name: string; }");
    assert(!duplicate && duplicate.Error().front().related.size() == 1);
    assert(duplicate.Error().front().path == "/Item/name");
    assert(duplicate.Error().front().severity == tlps::DiagnosticSeverity::Error);
    options = {};
    options.limits.maxRelatedSpans = 0;
    const auto relatedLimit = tlps::Parse("struct Item { name: string; name: string; }", options);
    assert(!relatedLimit && relatedLimit.Error().front().related.empty());

    const auto arrays = tlps::Parse("const values = [1, 2];");
    assert(arrays);
    const auto values = arrays.Value().FindValue("values");
    tlps::ConversionOptions conversion;
    conversion.limits.maxConversionNodes = 3;
    conversion.limits.maxValueNodes = 3;
    conversion.limits.maxArrayEntries = 2;
    conversion.limits.maxTotalArrayEntries = 2;
    assert(tlps::FromValue<std::vector<int>>(*values, conversion));
    conversion.limits.maxConversionNodes = 2;
    const auto conversionNodeLimit = tlps::FromValue<std::vector<int>>(*values, conversion);
    assert(!conversionNodeLimit && conversionNodeLimit.Error().code == tlps::ErrorCode::ValueLimit);

    conversion = {};
    conversion.limits.maxDepth = 1;
    assert(tlps::FromValue<std::vector<int>>(*values, conversion));
    conversion.limits.maxDepth = 0;
    const auto conversionDepthLimit = tlps::FromValue<std::vector<int>>(*values, conversion);
    assert(!conversionDepthLimit && conversionDepthLimit.Error().code == tlps::ErrorCode::ValueLimit);

    const auto maps = tlps::Parse(mapText);
    assert(maps);
    conversion = {};
    conversion.limits.maxMapEntries = 2;
    conversion.limits.maxTotalMapEntries = 2;
    const auto mapConversion
        = tlps::FromValue<std::map<std::string, int>>(*maps.Value().FindValue("values"), conversion);
    assert(mapConversion);
    conversion.limits.maxMapEntries = 1;
    const auto conversionMapLimit
        = tlps::FromValue<std::map<std::string, int>>(*maps.Value().FindValue("values"), conversion);
    assert(!conversionMapLimit && conversionMapLimit.Error().code == tlps::ErrorCode::InputLimit);

    tlps::ConversionOptions stringConversion;
    stringConversion.limits.maxStringBytes = 3;
    assert(tlps::ToValue(std::string("abc"), "text", stringConversion));
    stringConversion.limits.maxStringBytes = 2;
    const auto conversionStringLimit = tlps::ToValue(std::string("abc"), "text", stringConversion);
    assert(!conversionStringLimit && conversionStringLimit.Error().code == tlps::ErrorCode::InputLimit);

    const std::string generated = "const value: int32 = 7;\n";
    tlps::ConversionOptions outputOptions;
    outputOptions.limits.maxOutputBytes = generated.size();
    assert(tlps::ToValue(7, "value", outputOptions));
    --outputOptions.limits.maxOutputBytes;
    const auto conversionOutputLimit = tlps::ToValue(7, "value", outputOptions);
    assert(!conversionOutputLimit && conversionOutputLimit.Error().code == tlps::ErrorCode::OutputLimit);

    const auto outputDocument = tlps::Parse("const   value=1");
    assert(outputDocument);
    const std::size_t canonicalSize = outputDocument.Value().Canonical().Value().size();
    options = {};
    options.limits.maxOutputBytes = canonicalSize;
    const auto outputAtLimit = tlps::Parse("const   value=1", options);
    assert(outputAtLimit && outputAtLimit.Value().Canonical());
    --options.limits.maxOutputBytes;
    const auto outputOverLimit = tlps::Parse("const   value=1", options);
    assert(outputOverLimit && !outputOverLimit.Value().Canonical());
    assert(outputOverLimit.Value().Canonical().Error().code == tlps::ErrorCode::OutputLimit);

    options = {};
    options.limits.maxOutputBytes = 0;
    const auto lazyOutputDocument = tlps::Parse("const text = \"\\u0001\\n\";", options);
    assert(lazyOutputDocument);
    const auto lazyOutputFailure = lazyOutputDocument.Value().Canonical();
    assert(!lazyOutputFailure && lazyOutputFailure.Error().code == tlps::ErrorCode::OutputLimit);

    const std::string escapedSource = "const text = \"\\u0001\\n\";";
    const auto escapedOutput = tlps::Parse(escapedSource);
    assert(escapedOutput);
    const std::size_t escapedCanonicalSize = escapedOutput.Value().Canonical().Value().size();
    options = {};
    options.limits.maxOutputBytes = escapedCanonicalSize;
    const auto escapedOutputAtLimit = tlps::Parse(escapedSource, options);
    assert(escapedOutputAtLimit && escapedOutputAtLimit.Value().Canonical());
    --options.limits.maxOutputBytes;
    const auto escapedOutputOverLimit = tlps::Parse(escapedSource, options);
    assert(escapedOutputOverLimit);
    const auto escapedOutputFailure = escapedOutputOverLimit.Value().Canonical();
    assert(!escapedOutputFailure && escapedOutputFailure.Error().code == tlps::ErrorCode::OutputLimit);
    return 0;
}
