#include "lexer/lexer.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace tlps::detail::lexer
{
namespace
{

struct Scalar
{
    bool valid = false;
    std::size_t width = 1;
    std::uint32_t value = 0;
};

Scalar ReadScalar(std::string_view bytes, std::size_t offset)
{
    if (offset >= bytes.size())
        return {};
    const auto first = static_cast<unsigned char>(bytes[offset]);
    if (first <= 0x7fU)
        return Scalar{true, 1, first};

    std::size_t width = 0;
    std::uint32_t value = 0;
    if (first >= 0xc2U && first <= 0xdfU)
    {
        width = 2;
        value = first & 0x1fU;
    }
    else if (first >= 0xe0U && first <= 0xefU)
    {
        width = 3;
        value = first & 0x0fU;
    }
    else if (first >= 0xf0U && first <= 0xf4U)
    {
        width = 4;
        value = first & 0x07U;
    }
    else
        return {};

    if (bytes.size() - offset < width)
        return {};
    for (std::size_t index = 1; index < width; ++index)
    {
        const auto next = static_cast<unsigned char>(bytes[offset + index]);
        if ((next & 0xc0U) != 0x80U)
            return {};
        value = (value << 6U) | (next & 0x3fU);
    }
    if ((width == 3 && value < 0x800U) || (width == 4 && value < 0x10000U) || (value >= 0xd800U && value <= 0xdfffU)
        || value > 0x10ffffU)
    {
        return {};
    }
    return Scalar{true, width, value};
}

bool IsIdentifierStart(char value)
{
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || value == '_';
}

bool IsIdentifierContinue(char value)
{
    return IsIdentifierStart(value) || (value >= '0' && value <= '9');
}

bool IsWhitespace(char value)
{
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

bool IsPunctuation(char value)
{
    constexpr std::string_view k_punctuation = "=:!|<>,;{}[]";
    return k_punctuation.find(value) != std::string_view::npos;
}

bool IsHexDigit(char value)
{
    return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f') || (value >= 'A' && value <= 'F');
}

bool IsDigit(char value)
{
    return value >= '0' && value <= '9';
}

bool IsValidDigitSequence(std::string_view value, std::size_t& offset)
{
    const std::size_t start = offset;
    bool previousWasDigit = false;
    while (offset < value.size() && (IsDigit(value[offset]) || value[offset] == '_'))
    {
        if (value[offset] == '_')
        {
            if (!previousWasDigit || offset + 1 >= value.size() || !IsDigit(value[offset + 1]))
                return false;
            previousWasDigit = false;
        }
        else
            previousWasDigit = true;
        ++offset;
    }
    return offset > start && previousWasDigit;
}

bool IsValidNumber(std::string_view value)
{
    std::size_t offset = 0;
    if (offset < value.size() && value[offset] == '-')
        ++offset;
    if (!IsValidDigitSequence(value, offset))
        return false;
    if (offset < value.size() && value[offset] == '.')
    {
        ++offset;
        if (!IsValidDigitSequence(value, offset))
            return false;
    }
    if (offset < value.size() && (value[offset] == 'e' || value[offset] == 'E'))
    {
        ++offset;
        if (offset < value.size() && (value[offset] == '+' || value[offset] == '-'))
            ++offset;
        if (!IsValidDigitSequence(value, offset))
            return false;
    }
    return offset == value.size();
}

TokenKind KeywordKind(std::string_view value)
{
    if (value == "const")
        return TokenKind::ConstKeyword;
    if (value == "struct")
        return TokenKind::StructKeyword;
    if (value == "type")
        return TokenKind::TypeKeyword;
    if (value == "enum")
        return TokenKind::EnumKeyword;
    if (value == "default")
        return TokenKind::DefaultKeyword;
    if (value == "true")
        return TokenKind::TrueKeyword;
    if (value == "false")
        return TokenKind::FalseKeyword;
    if (value == "null")
        return TokenKind::NullKeyword;
    return TokenKind::Identifier;
}

Diagnostic MakeDiagnostic(ErrorCode code, std::string message, SourceSpan span)
{
    Diagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.message = std::move(message);
    diagnostic.span = span;
    return diagnostic;
}

class Scanner
{
public:
    Scanner(const Source& source, CheckedBudget& budget) : m_text(source.Text()), m_budget(budget)
    {
    }

    LexResult Run()
    {
        while (m_offset < m_text.size() && !m_result.limitError)
        {
            const std::size_t begin = m_offset;
            const std::size_t line = m_line;
            const std::size_t column = m_column;
            const char current = m_text[m_offset];
            TokenKind kind = TokenKind::Illegal;
            bool malformed = false;

            if (IsWhitespace(current))
            {
                kind = TokenKind::Whitespace;
                do
                {
                    AdvanceAscii();
                } while (m_offset < m_text.size() && IsWhitespace(m_text[m_offset]));
            }
            else if (StartsWith("//"))
            {
                kind = TokenKind::LineComment;
                AdvanceAscii();
                AdvanceAscii();
                while (m_offset < m_text.size() && m_text[m_offset] != '\n')
                {
                    malformed = !AdvanceSourceScalar() || malformed;
                }
            }
            else if (StartsWith("/*"))
            {
                kind = TokenKind::BlockComment;
                AdvanceAscii();
                AdvanceAscii();
                bool terminated = false;
                while (m_offset < m_text.size())
                {
                    if (StartsWith("*/"))
                    {
                        AdvanceAscii();
                        AdvanceAscii();
                        terminated = true;
                        break;
                    }
                    malformed = !AdvanceSourceScalar() || malformed;
                }
                if (!terminated)
                {
                    malformed = true;
                    AddDiagnostic(
                        ErrorCode::Syntax, "unterminated block comment", begin, line, column, m_offset - begin
                    );
                }
            }
            else if (current == '"')
            {
                kind = TokenKind::String;
                malformed = ScanString(begin, line, column);
            }
            else if (IsIdentifierStart(current))
            {
                AdvanceAscii();
                while (m_offset < m_text.size() && IsIdentifierContinue(m_text[m_offset]))
                    AdvanceAscii();
                const auto word = m_text.substr(begin, m_offset - begin);
                kind = KeywordKind(word);
            }
            else if (IsDigit(current)
                     || (current == '-' && m_offset + 1 < m_text.size() && IsDigit(m_text[m_offset + 1]))
                     || (current == '+' && m_offset + 1 < m_text.size() && IsDigit(m_text[m_offset + 1]))
                     || (current == '.' && m_offset + 1 < m_text.size() && IsDigit(m_text[m_offset + 1])))
            {
                kind = TokenKind::Number;
                malformed = ScanNumber(begin, line, column);
            }
            else if (IsPunctuation(current))
            {
                kind = TokenKind::Punctuation;
                AdvanceAscii();
            }
            else
            {
                const Scalar scalar = ReadScalar(m_text, m_offset);
                if (!scalar.valid)
                {
                    kind = TokenKind::InvalidUtf8;
                    malformed = true;
                    AddDiagnostic(ErrorCode::InvalidUtf8, "invalid UTF-8", begin, line, column, 1);
                    AdvanceAscii();
                }
                else if (scalar.value == 0)
                {
                    kind = TokenKind::Illegal;
                    malformed = true;
                    AddDiagnostic(
                        ErrorCode::InvalidUtf8, "NUL character is not allowed in source", begin, line, column,
                        scalar.width
                    );
                    AdvanceBytes(scalar.width);
                }
                else if (scalar.value == 0xfeffU && begin == 0)
                {
                    kind = TokenKind::Illegal;
                    malformed = true;
                    AddDiagnostic(
                        ErrorCode::InvalidUtf8, "UTF-8 byte order mark is not allowed", begin, line, column,
                        scalar.width
                    );
                    AdvanceBytes(scalar.width);
                }
                else if (scalar.value > 0x7fU)
                {
                    kind = TokenKind::Illegal;
                    malformed = true;
                    AddDiagnostic(
                        ErrorCode::Syntax, "non-ASCII identifier character", begin, line, column, scalar.width
                    );
                    AdvanceBytes(scalar.width);
                }
                else
                {
                    kind = TokenKind::Illegal;
                    malformed = true;
                    AddDiagnostic(ErrorCode::Syntax, "illegal character", begin, line, column, 1);
                    AdvanceAscii();
                }
            }

            Append(Token{kind, SourceSpan{begin, m_offset - begin, line, column}, malformed});
        }

        if (!m_result.limitError)
        {
            Append(Token{TokenKind::End, SourceSpan{m_offset, 0, m_line, m_column}, false});
        }
        return std::move(m_result);
    }

private:
    bool StartsWith(std::string_view value) const
    {
        return m_text.substr(m_offset).starts_with(value);
    }

    void AdvanceAscii()
    {
        if (m_offset >= m_text.size())
            return;
        const char value = m_text[m_offset++];
        if (value == '\r')
        {
            ++m_line;
            m_column = 1;
            m_previousWasCR = true;
        }
        else if (value == '\n')
        {
            if (!m_previousWasCR)
                ++m_line;
            m_column = 1;
            m_previousWasCR = false;
        }
        else
        {
            m_previousWasCR = false;
            ++m_column;
        }
    }

    void AdvanceBytes(std::size_t width)
    {
        if (width == 1)
        {
            AdvanceAscii();
            return;
        }
        m_offset += width;
        ++m_column;
        m_previousWasCR = false;
    }

    bool AdvanceSourceScalar()
    {
        if (m_offset >= m_text.size())
            return false;
        const std::size_t begin = m_offset;
        const std::size_t line = m_line;
        const std::size_t column = m_column;
        const Scalar scalar = ReadScalar(m_text, m_offset);
        bool valid = true;
        if (!scalar.valid)
        {
            AddDiagnostic(ErrorCode::InvalidUtf8, "invalid UTF-8", begin, line, column, 1);
            AdvanceAscii();
            return false;
        }
        if (scalar.value == 0)
        {
            AddDiagnostic(
                ErrorCode::InvalidUtf8, "NUL character is not allowed in source", begin, line, column, scalar.width
            );
            valid = false;
        }
        if (scalar.value == 0xfeffU && begin == 0)
        {
            AddDiagnostic(
                ErrorCode::InvalidUtf8, "UTF-8 byte order mark is not allowed", begin, line, column, scalar.width
            );
            valid = false;
        }
        AdvanceBytes(scalar.width);
        return valid;
    }

    bool ScanString(std::size_t begin, std::size_t line, std::size_t column)
    {
        bool malformed = false;
        bool closed = false;
        AdvanceAscii();
        while (m_offset < m_text.size())
        {
            if (m_text[m_offset] == '"')
            {
                AdvanceAscii();
                closed = true;
                break;
            }
            if (m_text[m_offset] == '\\')
            {
                const std::size_t escapeOffset = m_offset;
                const std::size_t escapeLine = m_line;
                const std::size_t escapeColumn = m_column;
                AdvanceAscii();
                if (m_offset >= m_text.size())
                {
                    AddDiagnostic(
                        ErrorCode::InvalidEscape, "truncated escape sequence", escapeOffset, escapeLine, escapeColumn, 1
                    );
                    malformed = true;
                    break;
                }
                const Scalar escapedScalar = ReadScalar(m_text, m_offset);
                if (!escapedScalar.valid)
                {
                    AddDiagnostic(
                        ErrorCode::InvalidUtf8, "invalid UTF-8 in string literal", m_offset, m_line, m_column, 1
                    );
                    malformed = true;
                    AdvanceAscii();
                    continue;
                }
                const char escaped = escapedScalar.value <= 0x7fU ? static_cast<char>(escapedScalar.value) : '\0';
                if (escapedScalar.value == 0)
                {
                    AddDiagnostic(
                        ErrorCode::InvalidUtf8, "NUL character is not allowed in source", m_offset, m_line, m_column,
                        escapedScalar.width
                    );
                    malformed = true;
                }
                AdvanceBytes(escapedScalar.width);
                if (escapedScalar.value == 0)
                    continue;
                if (escaped == '"' || escaped == '\\' || escaped == '/' || escaped == 'b' || escaped == 'f'
                    || escaped == 'n' || escaped == 'r' || escaped == 't')
                {
                    continue;
                }
                if (escaped == 'x' || escaped == 'u' || escaped == 'U')
                {
                    const std::size_t digitCount = escaped == 'x' ? 2 : (escaped == 'u' ? 4 : 8);
                    std::uint32_t scalar = 0;
                    std::size_t digitsRead = 0;
                    bool validDigits = true;
                    while (digitsRead < digitCount && m_offset < m_text.size() && m_text[m_offset] != '"')
                    {
                        const Scalar digitScalar = ReadScalar(m_text, m_offset);
                        if (!digitScalar.valid)
                        {
                            AddDiagnostic(
                                ErrorCode::InvalidUtf8, "invalid UTF-8 in string literal", m_offset, m_line, m_column, 1
                            );
                            malformed = true;
                            validDigits = false;
                            AdvanceAscii();
                            ++digitsRead;
                            break;
                        }
                        const char digit = digitScalar.value <= 0x7fU ? static_cast<char>(digitScalar.value) : '\0';
                        if (!IsHexDigit(digit))
                        {
                            validDigits = false;
                            if (digitScalar.value == 0)
                            {
                                AddDiagnostic(
                                    ErrorCode::InvalidUtf8, "NUL character is not allowed in source", m_offset, m_line,
                                    m_column, digitScalar.width
                                );
                                malformed = true;
                            }
                            AdvanceBytes(digitScalar.width);
                            ++digitsRead;
                            break;
                        }
                        scalar = (scalar << 4U)
                                 | static_cast<std::uint32_t>(digit <= '9' ? digit - '0' : ((digit | 0x20) - 'a' + 10));
                        AdvanceBytes(digitScalar.width);
                        ++digitsRead;
                    }
                    if (digitsRead < digitCount && validDigits)
                    {
                        AddDiagnostic(
                            ErrorCode::InvalidEscape, "truncated numeric escape", escapeOffset, escapeLine,
                            escapeColumn, m_offset - escapeOffset
                        );
                        malformed = true;
                    }
                    else if (!validDigits)
                    {
                        AddDiagnostic(ErrorCode::InvalidEscape, "invalid numeric escape", begin, line, column, 1);
                        malformed = true;
                    }
                    else if (scalar > 0x10ffffU || (scalar >= 0xd800U && scalar <= 0xdfffU))
                    {
                        AddDiagnostic(
                            ErrorCode::InvalidEscape, "numeric escape is not a Unicode scalar value", begin, line,
                            column, 1
                        );
                        malformed = true;
                    }
                    continue;
                }
                AddDiagnostic(ErrorCode::InvalidEscape, "unknown escape sequence", begin, line, column, 1);
                malformed = true;
                continue;
            }

            const std::size_t characterOffset = m_offset;
            const std::size_t characterLine = m_line;
            const std::size_t characterColumn = m_column;
            const Scalar scalar = ReadScalar(m_text, m_offset);
            if (!scalar.valid)
            {
                AddDiagnostic(
                    ErrorCode::InvalidUtf8, "invalid UTF-8 in string literal", characterOffset, characterLine,
                    characterColumn, 1
                );
                malformed = true;
                AdvanceAscii();
                continue;
            }
            if (scalar.value == 0)
            {
                AddDiagnostic(
                    ErrorCode::InvalidUtf8, "NUL character is not allowed in source", characterOffset, characterLine,
                    characterColumn, scalar.width
                );
                malformed = true;
            }
            if (scalar.value != 0 && scalar.value < 0x20U)
            {
                AddDiagnostic(
                    ErrorCode::InvalidEscape, "unescaped control character in string literal", begin, line, column, 1
                );
                malformed = true;
            }
            AdvanceBytes(scalar.width);
        }
        if (!closed)
        {
            AddDiagnostic(ErrorCode::Syntax, "unterminated string literal", begin, line, column, m_offset - begin);
            malformed = true;
        }
        return malformed;
    }

    bool ScanNumber(std::size_t begin, std::size_t line, std::size_t column)
    {
        if (m_text[m_offset] == '-' || m_text[m_offset] == '+')
            AdvanceAscii();
        while (m_offset < m_text.size() && (IsDigit(m_text[m_offset]) || m_text[m_offset] == '_'))
            AdvanceAscii();
        if (m_offset < m_text.size() && m_text[m_offset] == '.')
        {
            AdvanceAscii();
            while (m_offset < m_text.size() && (IsDigit(m_text[m_offset]) || m_text[m_offset] == '_'))
                AdvanceAscii();
        }
        if (m_offset < m_text.size() && (m_text[m_offset] == 'e' || m_text[m_offset] == 'E'))
        {
            AdvanceAscii();
            if (m_offset < m_text.size() && (m_text[m_offset] == '+' || m_text[m_offset] == '-'))
                AdvanceAscii();
            while (m_offset < m_text.size() && (IsDigit(m_text[m_offset]) || m_text[m_offset] == '_'))
                AdvanceAscii();
        }
        while (m_offset < m_text.size() && (IsIdentifierContinue(m_text[m_offset]) || m_text[m_offset] == '.'))
            AdvanceAscii();
        const auto raw = m_text.substr(begin, m_offset - begin);
        if (IsValidNumber(raw))
            return false;
        AddDiagnostic(
            ErrorCode::InvalidNumber, "invalid number literal \"" + std::string(raw) + "\"", begin, line, column,
            raw.size()
        );
        return true;
    }

    void AddDiagnostic(
        ErrorCode code, std::string message, std::size_t offset, std::size_t line, std::size_t column,
        std::size_t length
    )
    {
        m_budget.AddDiagnostic(
            m_result.diagnostics, MakeDiagnostic(code, std::move(message), SourceSpan{offset, length, line, column})
        );
    }

    void Append(Token token)
    {
        if (const auto failure = m_budget.Charge(BudgetResource::Tokens, 1, "maximum token count exceeded", token.span))
        {
            m_result.limitError = *failure;
            return;
        }
        m_result.tokens.push_back(token);
    }

    std::string_view m_text;
    CheckedBudget& m_budget;
    std::size_t m_offset = 0;
    std::size_t m_line = 1;
    std::size_t m_column = 1;
    bool m_previousWasCR = false;
    LexResult m_result;
};

} // namespace

LexResult Lexer::Scan(const Source& source, std::size_t maxTokens)
{
    Limits limits;
    limits.maxTokens = maxTokens;
    CheckedBudget budget(limits);
    return Scanner(source, budget).Run();
}

LexResult Lexer::Scan(const Source& source, CheckedBudget& budget)
{
    return Scanner(source, budget).Run();
}

} // namespace tlps::detail::lexer
