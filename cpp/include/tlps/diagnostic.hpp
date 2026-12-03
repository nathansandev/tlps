#ifndef TLPS_DIAGNOSTIC_HPP
#define TLPS_DIAGNOSTIC_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tlps
{

struct SourceSpan
{
    std::size_t offset = 0;
    std::size_t length = 0;
    std::size_t line = 1;
    std::size_t column = 1;
};

enum class ErrorCode : std::uint16_t
{
    Syntax = 1,
    InvalidNumber = 2,
    DuplicateDeclaration = 3,
    UnknownReference = 4,
    InputLimit = 5,
    OutputLimit = 6,
    TypeMismatch = 7,
    NumericRange = 8,
    InvalidAccess = 9,
    InvalidUtf8 = 10,
    InvalidEscape = 11,
    UnknownType = 12,
    MissingField = 13,
    AmbiguousType = 14,
    InvalidDiscriminator = 15,
    UnknownDiscriminator = 16,
    DiscriminatorMismatch = 17,
    TokenLimit = 18,
    ValueLimit = 19,
    TypeLimit = 20,
    ValidationLimit = 21,
    UnionLimit = 22,
    DiagnosticLimit = 23,
    DuplicateField = 24,
    UnknownField = 25,
    UnknownStruct = 26,
    DuplicateKey = 27,
    DuplicateEnumMember = 28,
    DuplicateBranch = 29,
    EmptyInference = 30,
    InvalidOptional = 31,
    InvalidOptionalDefault = 32,
    UnguardedRecursion = 33,
    ReferenceLimit = 34,
    ConversionFailure = 35,
    StreamError = 36,
    DefaultNotFinal = 37,
    StructConstConflict = 38
};

enum class DiagnosticSeverity : std::uint8_t
{
    Error = 1,
    Warning = 2,
    Note = 3
};

struct Diagnostic
{
    ErrorCode code = ErrorCode::Syntax;
    SourceSpan span;
    std::string message;
    std::vector<SourceSpan> related;
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    std::string path;
};

std::string_view ErrorCodeName(ErrorCode code) noexcept;
std::string_view DiagnosticSeverityName(DiagnosticSeverity severity) noexcept;
std::string RenderDiagnostic(const Diagnostic& diagnostic, std::string_view source = {}, std::size_t maxBytes = 65536);

} // namespace tlps

#endif
