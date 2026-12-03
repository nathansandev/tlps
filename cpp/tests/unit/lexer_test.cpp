#include "lexer/lexer.hpp"

#include <cassert>
#include <string>
#include <string_view>

int main()
{
    const std::string text = "const item = \"caf\xc3\xa9\\u0041\";\r\n// retained\r\n/* block */";
    const tlps::detail::lexer::Source source(text);
    const auto result = tlps::detail::lexer::Lexer::Scan(source, 128);
    assert(!result.limitError);
    assert(result.diagnostics.empty());
    assert(result.tokens.size() > 1);

    std::size_t offset = 0;
    bool sawString = false;
    bool sawLineComment = false;
    bool sawBlockComment = false;
    bool sawCRLF = false;
    for (const auto& token : result.tokens)
    {
        assert(token.span.offset == offset);
        if (token.kind == tlps::detail::lexer::TokenKind::End)
        {
            assert(token.span.offset == text.size());
            continue;
        }
        const std::string_view raw = tlps::detail::lexer::RawText(token, source);
        offset += token.span.length;
        sawString
            = sawString || (token.kind == tlps::detail::lexer::TokenKind::String && raw == "\"caf\xc3\xa9\\u0041\"");
        sawLineComment
            = sawLineComment || (token.kind == tlps::detail::lexer::TokenKind::LineComment && raw == "// retained\r");
        sawBlockComment
            = sawBlockComment || (token.kind == tlps::detail::lexer::TokenKind::BlockComment && raw == "/* block */");
        sawCRLF = sawCRLF
                  || (token.kind == tlps::detail::lexer::TokenKind::Whitespace
                      && raw.find("\r\n") != std::string_view::npos);
    }
    assert(offset == text.size());
    assert(sawString && sawLineComment && sawBlockComment && sawCRLF);

    const tlps::detail::lexer::Source invalidSource(std::string("\xff", 1));
    const auto invalid = tlps::detail::lexer::Lexer::Scan(invalidSource, 8);
    assert(invalid.tokens.size() == 2);
    assert(invalid.tokens.front().kind == tlps::detail::lexer::TokenKind::InvalidUtf8);
    assert(invalid.tokens.front().span.offset == 0 && invalid.tokens.front().span.length == 1);
    assert(!invalid.diagnostics.empty());

    const tlps::detail::lexer::Source invalidNumber("1__2");
    const auto number = tlps::detail::lexer::Lexer::Scan(invalidNumber, 8);
    assert(number.tokens.front().kind == tlps::detail::lexer::TokenKind::Number);
    assert(number.tokens.front().malformed);
    assert(!number.diagnostics.empty());

    const tlps::detail::lexer::Source plusSignSource("+1");
    const auto plusSign = tlps::detail::lexer::Lexer::Scan(plusSignSource, 8);
    assert(plusSign.tokens.front().kind == tlps::detail::lexer::TokenKind::Number);
    assert(plusSign.tokens.front().malformed);
    assert(plusSign.diagnostics.size() == 1);
    assert(plusSign.diagnostics.front().code == tlps::ErrorCode::InvalidNumber);
    assert(plusSign.diagnostics.front().span.offset == 0);
    assert(plusSign.diagnostics.front().span.line == 1 && plusSign.diagnostics.front().span.column == 1);

    const std::string invalidNumericEscapeText = R"(const value = "\u12xz";)";
    const tlps::detail::lexer::Source invalidNumericEscapeSource(invalidNumericEscapeText);
    const auto invalidNumericEscape = tlps::detail::lexer::Lexer::Scan(invalidNumericEscapeSource, 32);
    assert(invalidNumericEscape.diagnostics.size() == 1);
    const auto& escapeDiagnostic = invalidNumericEscape.diagnostics.front();
    assert(escapeDiagnostic.code == tlps::ErrorCode::InvalidEscape);
    assert(escapeDiagnostic.span.offset == invalidNumericEscapeText.find('"'));
    assert(escapeDiagnostic.span.length == 1);
    assert(escapeDiagnostic.span.line == 1 && escapeDiagnostic.span.column == 15);

    const std::string unknownEscapeText = R"(const value = "\q";)";
    const tlps::detail::lexer::Source unknownEscapeSource(unknownEscapeText);
    const auto unknownEscape = tlps::detail::lexer::Lexer::Scan(unknownEscapeSource, 32);
    assert(unknownEscape.diagnostics.size() == 1);
    const auto& unknownEscapeDiagnostic = unknownEscape.diagnostics.front();
    assert(unknownEscapeDiagnostic.code == tlps::ErrorCode::InvalidEscape);
    assert(unknownEscapeDiagnostic.span.offset == 14);
    assert(unknownEscapeDiagnostic.span.length == 1);
    assert(unknownEscapeDiagnostic.span.line == 1 && unknownEscapeDiagnostic.span.column == 15);

    const std::string outOfRangeEscapeText = R"(const value = "\U00110000";)";
    const tlps::detail::lexer::Source outOfRangeEscapeSource(outOfRangeEscapeText);
    const auto outOfRangeEscape = tlps::detail::lexer::Lexer::Scan(outOfRangeEscapeSource, 32);
    assert(outOfRangeEscape.diagnostics.size() == 1);
    const auto& outOfRangeDiagnostic = outOfRangeEscape.diagnostics.front();
    assert(outOfRangeDiagnostic.code == tlps::ErrorCode::InvalidEscape);
    assert(outOfRangeDiagnostic.span.offset == 14);
    assert(outOfRangeDiagnostic.span.length == 1);
    assert(outOfRangeDiagnostic.span.line == 1 && outOfRangeDiagnostic.span.column == 15);

    const std::string unescapedControlText = "const value = \"line\nfeed\";";
    const tlps::detail::lexer::Source unescapedControlSource(unescapedControlText);
    const auto unescapedControl = tlps::detail::lexer::Lexer::Scan(unescapedControlSource, 32);
    assert(unescapedControl.diagnostics.size() == 1);
    const auto& controlDiagnostic = unescapedControl.diagnostics.front();
    assert(controlDiagnostic.code == tlps::ErrorCode::InvalidEscape);
    assert(controlDiagnostic.span.offset == 14);
    assert(controlDiagnostic.span.length == 1);
    assert(controlDiagnostic.span.line == 1 && controlDiagnostic.span.column == 15);

    const auto limited = tlps::detail::lexer::Lexer::Scan(source, 2);
    assert(limited.limitError && limited.limitError->code == tlps::ErrorCode::TokenLimit);
    return 0;
}
