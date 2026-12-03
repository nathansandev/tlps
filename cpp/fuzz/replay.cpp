#include "replay.hpp"

#include "internal/syntax.hpp"
#include "lexer/lexer.hpp"
#include "lexer/source.hpp"
#include "parser/cst.hpp"
#include "tlps/tlps.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace tlps::fuzz
{
namespace
{

namespace fs = std::filesystem;

constexpr std::size_t k_maxInputBytes = 256U * 1024U;
constexpr std::size_t k_maxOutputBytes = 256U * 1024U;
constexpr std::size_t k_maxReplayResultBytes = 512U * 1024U;

tlps::Limits ReplayLimits()
{
    tlps::Limits limits;
    limits.maxInputBytes = k_maxInputBytes;
    limits.maxOutputBytes = k_maxOutputBytes;
    limits.maxDepth = 64;
    limits.maxDeclarations = 2048;
    limits.maxArrayEntries = 8192;
    limits.maxMapEntries = 8192;
    limits.maxStringBytes = 64U * 1024U;
    limits.maxStructFields = 1024;
    limits.maxTokens = 16384;
    limits.maxTypeDepth = 32;
    limits.maxTypeNodes = 16384;
    limits.maxIdentifierBytes = 8192;
    limits.maxKeyBytes = 64U * 1024U;
    limits.maxValueNodes = 65536;
    limits.maxEnumMembers = 2048;
    limits.maxUnionBranches = 256;
    limits.maxTotalStructFields = 16384;
    limits.maxTotalEnumMembers = 8192;
    limits.maxTotalUnionBranches = 8192;
    limits.maxTotalArrayEntries = 65536;
    limits.maxTotalMapEntries = 65536;
    limits.maxConstReferenceWork = 16384;
    limits.maxReferenceWork = 16384;
    limits.maxValidationWork = 65536;
    limits.maxUnionWork = 65536;
    limits.maxDiagnostics = 64;
    limits.maxDiagnosticRecords = 64;
    limits.maxRelatedSpans = 128;
    limits.maxConversionNodes = 65536;
    limits.maxNumberDigits = 4096;
    limits.maxNumberExponent = 10000;
    return limits;
}

[[noreturn]] void SeedFailure(const Seed& seed, std::string_view message)
{
    throw std::runtime_error(seed.relativePath + " [" + seed.name + "]: " + std::string(message));
}

std::string ReadSeed(const Seed& seed)
{
    std::ifstream input(seed.path, std::ios::binary);
    if (!input)
        SeedFailure(seed, "cannot open corpus input");
    std::ostringstream bytes;
    bytes << input.rdbuf();
    if (input.bad())
        SeedFailure(seed, "failed while reading corpus input");
    std::string result = bytes.str();
    if (result.size() > k_maxInputBytes)
        SeedFailure(seed, "input exceeds deterministic replay byte budget");
    return result;
}

std::string DiagnosticSummary(const std::vector<tlps::Diagnostic>& diagnostics)
{
    std::string result;
    for (const auto& diagnostic : diagnostics)
    {
        result += std::string(tlps::ErrorCodeName(diagnostic.code)) + "@" + std::to_string(diagnostic.span.offset) + ":"
                  + std::to_string(diagnostic.span.length) + ":" + std::to_string(diagnostic.span.line) + ":"
                  + std::to_string(diagnostic.span.column) + ":" + diagnostic.path + ";";
    }
    return result;
}

void CollectCstTokens(const tlps::detail::CstNode& node, std::vector<std::size_t>& indices)
{
    if (node.kind == tlps::detail::CstKind::Token)
    {
        indices.push_back(node.tokenIndex);
        return;
    }
    if (node.kind == tlps::detail::CstKind::Missing && node.span.length != 0)
        throw std::runtime_error("CST missing token is not zero-width");
    for (const auto& child : node.children)
        CollectCstTokens(child, indices);
}

void CheckSyntaxPipeline(const Seed& seed, const tlps::detail::SyntaxPipeline& syntax, std::string_view source)
{
    if (syntax.error)
    {
        if (syntax.error->code == tlps::ErrorCode::TokenLimit && syntax.tokens.size() > ReplayLimits().maxTokens)
            SeedFailure(seed, "lexer exceeded the configured token budget");
        return;
    }
    if (!syntax.source)
        SeedFailure(seed, "syntax pipeline omitted its source storage");
    std::vector<std::size_t> tokenIndices;
    CollectCstTokens(syntax.cst, tokenIndices);
    if (tokenIndices.size() != syntax.tokens.size())
        SeedFailure(seed, "CST did not retain every lexer token");
    std::size_t byteOffset = 0;
    std::string reconstructed;
    reconstructed.reserve(source.size());
    for (std::size_t index = 0; index < syntax.tokens.size(); ++index)
    {
        if (tokenIndices[index] != index)
            SeedFailure(seed, "CST token order is not deterministic");
        const auto& token = syntax.tokens[index];
        if (token.span.offset != byteOffset || token.span.offset > source.size()
            || token.span.length > source.size() - token.span.offset)
            SeedFailure(seed, "lexer token spans do not partition the input bytes");
        reconstructed.append(syntax.source->Slice(token.span));
        byteOffset += token.span.length;
    }
    if (byteOffset != source.size() || reconstructed != source)
        SeedFailure(seed, "raw token and trivia spans do not reconstruct source bytes");
    if (syntax.recovery.synchronizedWithoutConsumption != 0)
        SeedFailure(seed, "parser recovery synchronized without consuming input");
    if (syntax.recovery.calls > syntax.tokens.size() + 1
        || syntax.recovery.tokensConsumed > syntax.recovery.calls * std::max<std::size_t>(1, syntax.tokens.size()))
        SeedFailure(seed, "parser recovery progress counters exceed the bounded token stream");
    if (syntax.recovery.calls != 0 && syntax.recovery.tokensConsumed == 0
        && syntax.recovery.endOfInputTerminations == 0)
        SeedFailure(seed, "parser recovery made no progress and did not terminate at end of input");
}

std::string ReplayLexer(const Seed& seed, std::string_view source)
{
    tlps::detail::CheckedBudget budget(ReplayLimits());
    const auto syntax = tlps::detail::BuildSyntaxPipeline(source, budget);
    CheckSyntaxPipeline(seed, syntax, source);
    std::string classification = "lexer:";
    if (syntax.error)
        classification += "budget=" + std::string(tlps::ErrorCodeName(syntax.error->code));
    else if (!syntax.diagnostics.empty())
        classification += "diagnostics=" + DiagnosticSummary(syntax.diagnostics);
    else
        classification += "ok";
    classification += ":tokens=" + std::to_string(syntax.tokens.size());
    classification += ":recovery=" + std::to_string(syntax.recovery.calls) + ","
                      + std::to_string(syntax.recovery.tokensConsumed) + ","
                      + std::to_string(syntax.recovery.synchronizedWithoutConsumption) + ","
                      + std::to_string(syntax.recovery.endOfInputTerminations);
    return classification;
}

void CheckSuccessfulDocument(
    const Seed& seed, const tlps::Document& document, const tlps::ParseOptions& options, std::string& classification
)
{
    const auto names = document.Names();
    for (const auto name : names)
        if (!document.FindValue(name))
            SeedFailure(seed, "successful parse published a constant without a value view");
    if (document.DefaultName() && !document.DefaultValue())
        SeedFailure(seed, "successful parse published a default selector without a value");
    const auto canonical = document.Canonical();
    if (!canonical)
        SeedFailure(seed, "successful document failed canonical encoding");
    if (canonical.Value().size() > options.limits.maxOutputBytes)
        SeedFailure(seed, "canonical output exceeded configured byte budget");
    const auto reparsed = tlps::Parse(canonical.Value(), options);
    if (!reparsed)
        SeedFailure(seed, "canonical output did not parse under the same budgets");
    const auto repeated = reparsed.Value().Canonical();
    if (!repeated || repeated.Value() != canonical.Value())
        SeedFailure(seed, "canonical encoding is not idempotent after reparsing");
    classification += ":consts=" + std::to_string(names.size());
    classification += ":schemas=" + std::to_string(document.Schemas().size());
    classification += ":canonical=" + canonical.Value();
}

std::string ReplayParser(const Seed& seed, std::string_view source)
{
    tlps::ParseOptions options;
    options.limits = ReplayLimits();
    const auto parsed = tlps::Parse(source, options);
    std::string classification = "parser:";
    if (!parsed)
    {
        classification += "expected-error=" + DiagnosticSummary(parsed.Error());
        return classification;
    }
    classification += "ok";
    CheckSuccessfulDocument(seed, parsed.Value(), options, classification);
    return classification;
}

std::string TrimNumberLineEnding(std::string bytes)
{
    if (!bytes.empty() && bytes.back() == '\n')
    {
        bytes.pop_back();
        if (!bytes.empty() && bytes.back() == '\r')
            bytes.pop_back();
    }
    else if (!bytes.empty() && bytes.back() == '\r')
        bytes.pop_back();
    if (bytes.find_first_of("\r\n") != std::string::npos)
        throw std::runtime_error("number seed contains more than one line");
    return bytes;
}

std::string FloatSummary(const tlps::Result<double, tlps::Diagnostic>& value)
{
    if (!value)
        return "error:" + std::string(tlps::ErrorCodeName(value.Error().code));
    std::array<char, 64> buffer{};
    const auto encoded
        = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value.Value(), std::chars_format::general);
    if (encoded.ec != std::errc{})
        return "format-error";
    return std::string(buffer.data(), encoded.ptr);
}

std::string ReplayMarshal(const Seed& seed, std::string_view input)
{
    std::string lexeme;
    try
    {
        lexeme = TrimNumberLineEnding(std::string(input));
    }
    catch (const std::exception& error)
    {
        SeedFailure(seed, error.what());
    }
    const auto number = tlps::Number::Parse(lexeme);
    if (!number)
        return "marshal:expected-error=" + std::string(tlps::ErrorCodeName(number.Error().code));
    std::size_t digits = 0;
    for (const char character : lexeme)
        if (character >= '0' && character <= '9')
            ++digits;
    if (digits > ReplayLimits().maxNumberDigits)
        return "marshal:budget=number-digits";
    const auto exponentPosition = lexeme.find_first_of("eE");
    if (exponentPosition != std::string::npos)
    {
        std::string_view exponent(lexeme.data() + exponentPosition + 1, lexeme.size() - exponentPosition - 1);
        if (exponent.starts_with('+') || exponent.starts_with('-'))
            exponent.remove_prefix(1);
        std::size_t value = 0;
        for (const char character : exponent)
        {
            if (character == '_')
                continue;
            const std::size_t digit = static_cast<std::size_t>(character - '0');
            if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10)
            {
                value = std::numeric_limits<std::size_t>::max();
                break;
            }
            value = value * 10 + digit;
        }
        if (value > ReplayLimits().maxNumberExponent)
            return "marshal:budget=number-exponent";
    }

    std::string classification = "marshal:ok:number=" + number.Value().Canonical();
    const auto signedValue = number.Value().Int64();
    classification += ":i64="
                      + (signedValue ? std::to_string(signedValue.Value())
                                     : "error:" + std::string(tlps::ErrorCodeName(signedValue.Error().code)));
    const auto unsignedValue = number.Value().Uint64();
    classification += ":u64="
                      + (unsignedValue ? std::to_string(unsignedValue.Value())
                                       : "error:" + std::string(tlps::ErrorCodeName(unsignedValue.Error().code)));
    classification += ":f64=" + FloatSummary(number.Value().Float64());

    tlps::ParseOptions options;
    options.limits = ReplayLimits();
    const std::string source = "const value = " + lexeme + ";\n";
    const auto parsed = tlps::Parse(source, options);
    if (!parsed)
    {
        classification += ":document-error=" + DiagnosticSummary(parsed.Error());
        return classification;
    }
    std::ostringstream output;
    const auto written = tlps::WriteCanonical(parsed.Value(), output);
    if (!written)
        SeedFailure(seed, "canonical writer lost a parsed number document");
    if (!output)
        SeedFailure(seed, "canonical number writer left the output stream failed");
    if (output.str().size() > options.limits.maxOutputBytes)
        SeedFailure(seed, "marshal output exceeded configured byte budget");
    const std::string canonical = output.str();
    const auto reparsed = tlps::Parse(canonical, options);
    if (!reparsed)
        SeedFailure(seed, "canonical number document did not reparse");
    const auto repeated = reparsed.Value().Canonical();
    if (!repeated || repeated.Value() != canonical)
        SeedFailure(seed, "number document canonical encoding is not idempotent");
    classification += ":document=" + canonical;
    return classification;
}

std::string GenericString(const fs::path& path)
{
    return path.generic_string();
}

std::string Relative(const fs::path& root, const fs::path& path)
{
    std::error_code error;
    const auto relative = fs::relative(path, root, error);
    return error ? path.generic_string() : relative.generic_string();
}

class TempDirectory
{
public:
    TempDirectory()
        : m_path(
              fs::temp_directory_path()
              / ("tlps_cpp_fuzz_selftest_"
                 + std::to_string(
                     static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count())
                 ))
          )
    {
        fs::create_directories(m_path);
    }
    ~TempDirectory()
    {
        std::error_code ignored;
        fs::remove_all(m_path, ignored);
    }
    const fs::path& Path() const
    {
        return m_path;
    }

private:
    fs::path m_path;
};

void WriteSeedFile(const fs::path& path, std::string_view bytes)
{
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!output)
        throw std::runtime_error("cannot create fuzz discovery self-test input");
}

} // namespace

std::vector<Seed> DiscoverSeeds(const fs::path& root)
{
    if (!fs::exists(root) || !fs::is_directory(root))
        throw std::runtime_error(root.generic_string() + " [fuzz]: shared corpus root is missing or not a directory");
    static const std::array<std::string_view, 3> groups = {"lexer", "parser", "marshal"};
    std::vector<Seed> seeds;
    std::set<std::string> identities;
    for (const auto group : groups)
    {
        const fs::path directory = root / group;
        if (!fs::exists(directory) || !fs::is_directory(directory))
            throw std::runtime_error(
                Relative(root, directory) + " [" + std::string(group) + "]: required corpus category is missing"
            );
        std::size_t count = 0;
        for (const auto& entry : fs::directory_iterator(directory))
        {
            const fs::path path = entry.path();
            const std::string name = path.filename().string();
            if (!entry.is_regular_file())
                throw std::runtime_error(
                    Relative(root, path) + " [" + name + "]: nested corpus entries are unsupported"
                );
            const std::string extension = group == "marshal" ? ".number" : ".tlps";
            if (!path.filename().string().ends_with(extension))
                throw std::runtime_error(Relative(root, path) + " [" + name + "]: unsupported fuzz input suffix");
            const std::string identity = std::string(group) + ":" + name;
            if (!identities.insert(identity).second)
                throw std::runtime_error(Relative(root, path) + " [" + name + "]: duplicate fuzz seed identity");
            seeds.push_back(Seed{
                std::string(group), path.filename().string().substr(0, name.size() - extension.size()),
                Relative(root, path), path
            });
            ++count;
        }
        if (count == 0)
            throw std::runtime_error(
                Relative(root, directory) + " [" + std::string(group) + "]: fuzz corpus category is empty"
            );
    }
    std::sort(
        seeds.begin(), seeds.end(),
        [](const Seed& left, const Seed& right)
        {
            if (left.category != right.category)
                return left.category < right.category;
            return left.name < right.name;
        }
    );
    if (seeds.empty())
        throw std::runtime_error(root.generic_string() + " [fuzz]: shared corpus is empty");
    return seeds;
}

std::string Replay(const Seed& seed)
{
    const std::string bytes = ReadSeed(seed);
    std::string result;
    if (seed.category == "lexer")
        result = ReplayLexer(seed, bytes);
    else if (seed.category == "parser")
        result = ReplayParser(seed, bytes);
    else if (seed.category == "marshal")
        result = ReplayMarshal(seed, bytes);
    else
        SeedFailure(seed, "unsupported fuzz harness category");
    if (result.size() > k_maxReplayResultBytes)
        SeedFailure(seed, "replay classification exceeded its fixed byte budget");
    return result;
}

void CheckFailingCanonicalWriter()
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
    } buffer;

    const auto parsed = tlps::Parse("const value = 1;\n");
    if (!parsed)
        throw std::runtime_error("marshal writer self-check could not parse its fixed document");
    std::ostream output(&buffer);
    const auto written = tlps::WriteCanonical(parsed.Value(), output);
    if (written || output)
        throw std::runtime_error("canonical writer did not report a failed output stream");
    if (written.Error().code != tlps::ErrorCode::StreamError)
        throw std::runtime_error("canonical writer returned the wrong failed-stream classification");
}

void CheckDiscoverySelfTests()
{
    TempDirectory temporary;
    const fs::path root = temporary.Path() / "corpus";
    for (const auto group : {"lexer", "parser", "marshal"})
        fs::create_directories(root / group);
    fs::create_directories(root / "validation");
    WriteSeedFile(root / "lexer" / "zeta.tlps", "const z = 1;\n");
    WriteSeedFile(root / "lexer" / "alpha.tlps", "const a = 1;\n");
    WriteSeedFile(root / "parser" / "parser.tlps", "const p = 1;\n");
    WriteSeedFile(root / "marshal" / "number.number", "1\n");
    const auto seeds = DiscoverSeeds(root);
    if (seeds.size() != 4 || seeds[0].name != "alpha" || seeds[1].name != "zeta")
        throw std::runtime_error("fuzz seed discovery order is not deterministic");

    TempDirectory unsupported;
    for (const auto group : {"lexer", "parser", "marshal"})
        fs::create_directories(unsupported.Path() / group);
    fs::create_directories(unsupported.Path() / "other");
    WriteSeedFile(unsupported.Path() / "lexer" / "unsupported.txt", "const value = 1;\n");
    bool unsupportedRejected = false;
    try
    {
        static_cast<void>(DiscoverSeeds(unsupported.Path()));
    }
    catch (const std::exception& error)
    {
        if (std::string_view(error.what()).find("unsupported fuzz input suffix") != std::string_view::npos)
            unsupportedRejected = true;
        else
            throw std::runtime_error(
                "unsupported fuzz input self-test failed unexpectedly: " + std::string(error.what())
            );
    }
    if (!unsupportedRejected)
        throw std::runtime_error("unsupported fuzz input discovery unexpectedly succeeded");

    TempDirectory empty;
    for (const auto group : {"lexer", "parser", "marshal"})
        fs::create_directories(empty.Path() / group);
    try
    {
        static_cast<void>(DiscoverSeeds(empty.Path()));
    }
    catch (const std::exception& error)
    {
        if (std::string_view(error.what()).find("fuzz corpus category is empty") != std::string_view::npos)
            return;
        throw std::runtime_error("empty fuzz corpus self-test failed unexpectedly: " + std::string(error.what()));
    }
    throw std::runtime_error("empty fuzz corpus discovery unexpectedly succeeded");
}

} // namespace tlps::fuzz
