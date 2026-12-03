#include "tlps/diagnostic.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace tlps
{
namespace
{

bool AppendBounded(std::string& output, std::string_view text, std::size_t maxBytes)
{
    if (output.size() >= maxBytes)
        return text.empty();
    const std::size_t available = maxBytes - output.size();
    const std::size_t count = std::min(available, text.size());
    output.append(text.substr(0, count));
    return count == text.size();
}

bool AppendNumber(std::string& output, std::size_t value, std::size_t maxBytes)
{
    std::array<char, 32> buffer{};
    const auto formatted = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (formatted.ec != std::errc{})
        return false;
    return AppendBounded(
        output, std::string_view(buffer.data(), static_cast<std::size_t>(formatted.ptr - buffer.data())), maxBytes
    );
}

} // namespace

std::string_view ErrorCodeName(ErrorCode code) noexcept
{
    switch (code)
    {
    case ErrorCode::Syntax:
        return "syntax";
    case ErrorCode::InvalidNumber:
        return "invalid-number";
    case ErrorCode::DuplicateDeclaration:
        return "duplicate-declaration";
    case ErrorCode::UnknownReference:
        return "unknown-reference";
    case ErrorCode::InputLimit:
        return "input-limit";
    case ErrorCode::OutputLimit:
        return "output-limit";
    case ErrorCode::TypeMismatch:
        return "type-mismatch";
    case ErrorCode::NumericRange:
        return "numeric-range";
    case ErrorCode::InvalidAccess:
        return "invalid-access";
    case ErrorCode::InvalidUtf8:
        return "invalid-utf8";
    case ErrorCode::InvalidEscape:
        return "invalid-escape";
    case ErrorCode::UnknownType:
        return "unknown-type";
    case ErrorCode::MissingField:
        return "missing-field";
    case ErrorCode::AmbiguousType:
        return "ambiguous-type";
    case ErrorCode::InvalidDiscriminator:
        return "invalid-discriminator";
    case ErrorCode::UnknownDiscriminator:
        return "unknown-discriminator";
    case ErrorCode::DiscriminatorMismatch:
        return "discriminator-mismatch";
    case ErrorCode::TokenLimit:
        return "token-limit";
    case ErrorCode::ValueLimit:
        return "value-limit";
    case ErrorCode::TypeLimit:
        return "type-limit";
    case ErrorCode::ValidationLimit:
        return "validation-limit";
    case ErrorCode::UnionLimit:
        return "union-limit";
    case ErrorCode::DiagnosticLimit:
        return "diagnostic-limit";
    case ErrorCode::DuplicateField:
        return "duplicate-field";
    case ErrorCode::UnknownField:
        return "unknown-field";
    case ErrorCode::UnknownStruct:
        return "unknown-struct";
    case ErrorCode::DuplicateKey:
        return "duplicate-key";
    case ErrorCode::DuplicateEnumMember:
        return "duplicate-enum-member";
    case ErrorCode::DuplicateBranch:
        return "duplicate-branch";
    case ErrorCode::EmptyInference:
        return "empty-inference";
    case ErrorCode::InvalidOptional:
        return "invalid-optional";
    case ErrorCode::InvalidOptionalDefault:
        return "invalid-optional-default";
    case ErrorCode::UnguardedRecursion:
        return "unguarded-recursion";
    case ErrorCode::ReferenceLimit:
        return "reference-limit";
    case ErrorCode::ConversionFailure:
        return "conversion-failure";
    case ErrorCode::StreamError:
        return "stream-error";
    case ErrorCode::DefaultNotFinal:
        return "default-not-final";
    case ErrorCode::StructConstConflict:
        return "struct-const-conflict";
    }
    return "unknown";
}

std::string_view DiagnosticSeverityName(DiagnosticSeverity severity) noexcept
{
    switch (severity)
    {
    case DiagnosticSeverity::Error:
        return "error";
    case DiagnosticSeverity::Warning:
        return "warning";
    case DiagnosticSeverity::Note:
        return "note";
    }
    return "unknown";
}

std::string RenderDiagnostic(const Diagnostic& diagnostic, std::string_view source, std::size_t maxBytes)
{
    std::string output;
    if (maxBytes == 0)
        return output;

    bool complete = AppendBounded(output, "tlps: ", maxBytes);
    complete = complete && AppendNumber(output, diagnostic.span.line, maxBytes);
    complete = complete && AppendBounded(output, ":", maxBytes);
    complete = complete && AppendNumber(output, diagnostic.span.column, maxBytes);
    complete = complete && AppendBounded(output, ": ", maxBytes);
    complete = complete && AppendBounded(output, diagnostic.message, maxBytes);
    complete = complete && AppendBounded(output, "\n  severity: ", maxBytes);
    complete = complete && AppendBounded(output, DiagnosticSeverityName(diagnostic.severity), maxBytes);
    complete = complete && AppendBounded(output, "\n  code: ", maxBytes);
    complete = complete && AppendBounded(output, ErrorCodeName(diagnostic.code), maxBytes);
    if (!diagnostic.path.empty())
    {
        complete = complete && AppendBounded(output, "\n  path: ", maxBytes);
        complete = complete && AppendBounded(output, diagnostic.path, maxBytes);
    }
    for (const SourceSpan related : diagnostic.related)
    {
        complete = complete && AppendBounded(output, "\n  related: ", maxBytes);
        complete = complete && AppendNumber(output, related.line, maxBytes);
        complete = complete && AppendBounded(output, ":", maxBytes);
        complete = complete && AppendNumber(output, related.column, maxBytes);
        if (!complete)
            break;
    }

    if (complete && !source.empty() && diagnostic.span.offset <= source.size())
    {
        const std::size_t previousLineBreak
            = diagnostic.span.offset == 0 ? std::string_view::npos : source.rfind('\n', diagnostic.span.offset - 1);
        const std::size_t lineBegin = previousLineBreak == std::string_view::npos ? 0 : previousLineBreak + 1;
        std::size_t lineEnd = source.find('\n', diagnostic.span.offset);
        if (lineEnd == std::string_view::npos)
            lineEnd = source.size();
        if (lineEnd > lineBegin && source[lineEnd - 1] == '\r')
            --lineEnd;
        complete = AppendBounded(output, "\n\n  ", maxBytes);
        complete = complete && AppendBounded(output, source.substr(lineBegin, lineEnd - lineBegin), maxBytes);
        complete = complete && AppendBounded(output, "\n  ", maxBytes);
        const std::size_t caretColumn = diagnostic.span.column > 0 ? diagnostic.span.column - 1 : 0;
        const std::size_t available = output.size() < maxBytes ? maxBytes - output.size() : 0;
        const std::size_t spaces = std::min(caretColumn, available);
        output.append(spaces, ' ');
        complete = spaces == caretColumn && complete;
        complete = complete && AppendBounded(output, "^", maxBytes);
    }

    static_cast<void>(complete);
    return output;
}

} // namespace tlps
