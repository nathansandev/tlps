#include <tlps/diagnostic.hpp>

#include <array>
#include <cassert>
#include <string>

int main()
{
    constexpr std::array codes
        = {tlps::ErrorCode::Syntax,
           tlps::ErrorCode::InvalidNumber,
           tlps::ErrorCode::DuplicateDeclaration,
           tlps::ErrorCode::UnknownReference,
           tlps::ErrorCode::InputLimit,
           tlps::ErrorCode::OutputLimit,
           tlps::ErrorCode::TypeMismatch,
           tlps::ErrorCode::NumericRange,
           tlps::ErrorCode::InvalidAccess,
           tlps::ErrorCode::InvalidUtf8,
           tlps::ErrorCode::InvalidEscape,
           tlps::ErrorCode::UnknownType,
           tlps::ErrorCode::MissingField,
           tlps::ErrorCode::AmbiguousType,
           tlps::ErrorCode::InvalidDiscriminator,
           tlps::ErrorCode::UnknownDiscriminator,
           tlps::ErrorCode::DiscriminatorMismatch,
           tlps::ErrorCode::TokenLimit,
           tlps::ErrorCode::ValueLimit,
           tlps::ErrorCode::TypeLimit,
           tlps::ErrorCode::ValidationLimit,
           tlps::ErrorCode::UnionLimit,
           tlps::ErrorCode::DiagnosticLimit,
           tlps::ErrorCode::DuplicateField,
           tlps::ErrorCode::UnknownField,
           tlps::ErrorCode::UnknownStruct,
           tlps::ErrorCode::DuplicateKey,
           tlps::ErrorCode::DuplicateEnumMember,
           tlps::ErrorCode::DuplicateBranch,
           tlps::ErrorCode::EmptyInference,
           tlps::ErrorCode::InvalidOptional,
           tlps::ErrorCode::InvalidOptionalDefault,
           tlps::ErrorCode::UnguardedRecursion,
           tlps::ErrorCode::ReferenceLimit,
           tlps::ErrorCode::ConversionFailure,
           tlps::ErrorCode::StreamError};
    for (const auto code : codes)
        assert(!tlps::ErrorCodeName(code).empty());
    assert(tlps::DiagnosticSeverityName(tlps::DiagnosticSeverity::Error) == "error");
    assert(tlps::DiagnosticSeverityName(tlps::DiagnosticSeverity::Warning) == "warning");
    assert(tlps::DiagnosticSeverityName(tlps::DiagnosticSeverity::Note) == "note");

    tlps::Diagnostic diagnostic;
    diagnostic.code = tlps::ErrorCode::DuplicateField;
    diagnostic.span = tlps::SourceSpan{17, 1, 2, 5};
    diagnostic.message = "duplicate field";
    diagnostic.related.push_back(tlps::SourceSpan{2, 1, 1, 3});
    diagnostic.path = "/config/name";
    const std::string rendered = tlps::RenderDiagnostic(diagnostic, "const a = 1;\nname = 2;");
    assert(rendered.find("tlps: 2:5: duplicate field") != std::string::npos);
    assert(rendered.find("severity: error") != std::string::npos);
    assert(rendered.find("code: duplicate-field") != std::string::npos);
    assert(rendered.find("path: /config/name") != std::string::npos);
    assert(rendered.find("related: 1:3") != std::string::npos);
    assert(rendered.find("name = 2;") != std::string::npos);
    assert(rendered.find('^') != std::string::npos);
    assert(tlps::RenderDiagnostic(diagnostic, {}, 9).size() <= 9);
    assert(tlps::RenderDiagnostic(diagnostic, {}, 0).empty());
    return 0;
}
