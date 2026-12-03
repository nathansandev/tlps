#include "tlps/number.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace tlps
{
namespace
{
Diagnostic NumberError(ErrorCode code, std::string message)
{
    Diagnostic error;
    error.code = code;
    error.message = std::move(message);
    return error;
}

bool ValidDigits(std::string_view text)
{
    if (text.empty() || text.front() == '_' || text.back() == '_')
    {
        return false;
    }
    bool previousDigit = false;
    for (char character : text)
    {
        if (character >= '0' && character <= '9')
        {
            previousDigit = true;
        }
        else if (character == '_' && previousDigit)
        {
            previousDigit = false;
        }
        else
        {
            return false;
        }
    }
    return previousDigit;
}

bool ValidNumber(std::string_view text)
{
    std::size_t index = text.starts_with('-') ? 1 : 0;
    const std::size_t integerStart = index;
    while (index < text.size() && ((text[index] >= '0' && text[index] <= '9') || text[index] == '_'))
    {
        ++index;
    }
    if (!ValidDigits(text.substr(integerStart, index - integerStart)))
    {
        return false;
    }
    if (index < text.size() && text[index] == '.')
    {
        const std::size_t fractionStart = ++index;
        while (index < text.size() && ((text[index] >= '0' && text[index] <= '9') || text[index] == '_'))
        {
            ++index;
        }
        if (!ValidDigits(text.substr(fractionStart, index - fractionStart)))
        {
            return false;
        }
    }
    if (index < text.size() && (text[index] == 'e' || text[index] == 'E'))
    {
        ++index;
        if (index < text.size() && (text[index] == '+' || text[index] == '-'))
        {
            ++index;
        }
        const std::size_t exponentStart = index;
        while (index < text.size() && ((text[index] >= '0' && text[index] <= '9') || text[index] == '_'))
        {
            ++index;
        }
        if (!ValidDigits(text.substr(exponentStart, index - exponentStart)))
        {
            return false;
        }
    }
    return index == text.size();
}

std::string WithoutSeparators(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (char character : text)
    {
        if (character != '_')
        {
            result.push_back(character);
        }
    }
    return result;
}

struct SignedDecimal
{
    bool negative = false;
    std::string digits = "0";
};

SignedDecimal NormalizeSignedDecimal(bool negative, std::string digits)
{
    const std::size_t first = digits.find_first_not_of('0');
    if (first == std::string::npos)
        return {};
    digits.erase(0, first);
    return SignedDecimal{negative, std::move(digits)};
}

SignedDecimal ParseSignedDecimal(std::string_view text)
{
    bool negative = false;
    if (text.starts_with('-'))
    {
        negative = true;
        text.remove_prefix(1);
    }
    else if (text.starts_with('+'))
        text.remove_prefix(1);
    return NormalizeSignedDecimal(negative, std::string(text));
}

int CompareMagnitude(std::string_view left, std::string_view right)
{
    if (left.size() < right.size())
        return -1;
    if (left.size() > right.size())
        return 1;
    if (left < right)
        return -1;
    if (left > right)
        return 1;
    return 0;
}

std::string AddMagnitude(std::string_view left, std::string_view right)
{
    std::string result;
    result.reserve(std::max(left.size(), right.size()) + 1);
    std::size_t leftIndex = left.size();
    std::size_t rightIndex = right.size();
    unsigned carry = 0;
    while (leftIndex != 0 || rightIndex != 0 || carry != 0)
    {
        unsigned digit = carry;
        if (leftIndex != 0)
            digit += static_cast<unsigned>(left[--leftIndex] - '0');
        if (rightIndex != 0)
            digit += static_cast<unsigned>(right[--rightIndex] - '0');
        result.push_back(static_cast<char>('0' + digit % 10U));
        carry = digit / 10U;
    }
    std::reverse(result.begin(), result.end());
    return result;
}

std::string SubtractMagnitude(std::string_view larger, std::string_view smaller)
{
    std::string result;
    result.reserve(larger.size());
    std::size_t largerIndex = larger.size();
    std::size_t smallerIndex = smaller.size();
    int borrow = 0;
    while (largerIndex != 0)
    {
        int digit = larger[--largerIndex] - '0' - borrow;
        if (smallerIndex != 0)
            digit -= smaller[--smallerIndex] - '0';
        borrow = digit < 0 ? 1 : 0;
        if (borrow != 0)
            digit += 10;
        result.push_back(static_cast<char>('0' + digit));
    }
    while (result.size() > 1 && result.back() == '0')
        result.pop_back();
    std::reverse(result.begin(), result.end());
    return result;
}

SignedDecimal AddSignedDecimal(const SignedDecimal& left, const SignedDecimal& right)
{
    if (left.negative == right.negative)
        return NormalizeSignedDecimal(left.negative, AddMagnitude(left.digits, right.digits));
    const int comparison = CompareMagnitude(left.digits, right.digits);
    if (comparison == 0)
        return {};
    if (comparison > 0)
        return NormalizeSignedDecimal(left.negative, SubtractMagnitude(left.digits, right.digits));
    return NormalizeSignedDecimal(right.negative, SubtractMagnitude(right.digits, left.digits));
}

std::string SignedDecimalString(const SignedDecimal& value)
{
    return value.negative ? "-" + value.digits : value.digits;
}

std::optional<std::int64_t> DecimalPositionOffset(std::size_t integerDigits, std::size_t leadingZeroes)
{
    const auto maximum = static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max());
    if (integerDigits >= leadingZeroes)
    {
        const std::size_t difference = integerDigits - leadingZeroes;
        if (difference == 0)
            return std::int64_t{-1};
        if (difference - 1 > maximum)
            return std::nullopt;
        return static_cast<std::int64_t>(difference - 1);
    }
    const std::size_t difference = leadingZeroes - integerDigits;
    if (difference >= maximum)
        return std::nullopt;
    return -static_cast<std::int64_t>(difference + 1);
}

bool ParseInt64(std::string_view text, std::int64_t& value)
{
    if (text.empty())
    {
        value = 0;
        return true;
    }
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}

bool AddInt64(std::int64_t left, std::int64_t right, std::int64_t& result)
{
    if ((right > 0 && left > std::numeric_limits<std::int64_t>::max() - right)
        || (right < 0 && left < std::numeric_limits<std::int64_t>::min() - right))
        return false;
    result = left + right;
    return true;
}

std::string CanonicalNumber(std::string_view lexeme)
{
    std::string source = WithoutSeparators(lexeme);
    bool negative = false;
    if (source.starts_with('-'))
    {
        negative = true;
        source.erase(source.begin());
    }

    std::string exponentText = "0";
    const std::size_t exponentPosition = source.find_first_of("eE");
    if (exponentPosition != std::string::npos)
    {
        exponentText = source.substr(exponentPosition + 1);
        source.resize(exponentPosition);
    }
    const SignedDecimal exponent = ParseSignedDecimal(exponentText);

    const std::size_t decimalPoint = source.find('.');
    const std::size_t integerDigits = decimalPoint == std::string::npos ? source.size() : decimalPoint;
    std::string digits;
    digits.reserve(source.size());
    for (const char character : source)
        if (character != '.')
            digits.push_back(character);
    const std::size_t firstNonzero = digits.find_first_not_of('0');
    if (firstNonzero == std::string::npos)
        return "0";
    digits.erase(0, firstNonzero);
    while (digits.size() > 1 && digits.back() == '0')
        digits.pop_back();

    const auto offset = DecimalPositionOffset(integerDigits, firstNonzero);
    if (!offset)
        return WithoutSeparators(lexeme);
    std::int64_t exponentValue = 0;
    std::int64_t adjustedExponent = 0;
    const bool boundedExponent = ParseInt64(SignedDecimalString(exponent), exponentValue)
                                 && AddInt64(exponentValue, *offset, adjustedExponent);
    if (boundedExponent && adjustedExponent >= -6 && adjustedExponent <= 20)
    {
        const std::int64_t decimalPosition = adjustedExponent + 1;
        std::string result;
        if (decimalPosition <= 0)
        {
            result = "0.";
            result.append(static_cast<std::size_t>(-decimalPosition), '0');
            result += digits;
        }
        else if (decimalPosition >= static_cast<std::int64_t>(digits.size()))
        {
            result = digits;
            result.append(static_cast<std::size_t>(decimalPosition - static_cast<std::int64_t>(digits.size())), '0');
        }
        else
        {
            const auto split = static_cast<std::size_t>(decimalPosition);
            result = digits.substr(0, split) + "." + digits.substr(split);
        }
        if (negative)
            result.insert(result.begin(), '-');
        return result;
    }

    const SignedDecimal adjusted = boundedExponent
                                       ? ParseSignedDecimal(std::to_string(adjustedExponent))
                                       : AddSignedDecimal(exponent, ParseSignedDecimal(std::to_string(*offset)));
    std::string result(1, digits.front());
    if (digits.size() > 1)
        result += "." + digits.substr(1);
    result += "e" + SignedDecimalString(adjusted);
    if (negative)
        result.insert(result.begin(), '-');
    return result;
}

std::optional<std::string> ExactInteger(std::string_view source)
{
    std::string text = WithoutSeparators(source);
    bool negative = false;
    if (text.starts_with('-'))
    {
        negative = true;
        text.erase(text.begin());
    }
    const std::size_t exponentPosition = text.find_first_of("eE");
    const std::size_t coefficientEnd = exponentPosition == std::string::npos ? text.size() : exponentPosition;
    bool zeroCoefficient = true;
    for (std::size_t index = 0; index < coefficientEnd; ++index)
        if (text[index] != '0' && text[index] != '.')
            zeroCoefficient = false;
    if (zeroCoefficient)
        return "0";

    int exponent = 0;
    if (exponentPosition != std::string::npos)
    {
        std::string_view exponentText(text.data() + exponentPosition + 1, text.size() - exponentPosition - 1);
        if (exponentText.starts_with('+'))
            exponentText.remove_prefix(1);
        const auto parsed = std::from_chars(exponentText.data(), exponentText.data() + exponentText.size(), exponent);
        if (parsed.ec != std::errc{} || parsed.ptr != exponentText.data() + exponentText.size())
            return std::nullopt;
        text.resize(exponentPosition);
    }
    const std::size_t point = text.find('.');
    const std::size_t fractionalDigits = point == std::string::npos ? 0 : text.size() - point - 1;
    if (point != std::string::npos)
        text.erase(point, 1);
    const long long decimalShift = static_cast<long long>(exponent) - static_cast<long long>(fractionalDigits);
    while (text.size() > 1 && text.front() == '0')
        text.erase(text.begin());
    if (decimalShift < 0)
    {
        const auto remove = static_cast<std::size_t>(-decimalShift);
        if (remove > text.size())
            return std::nullopt;
        for (std::size_t index = text.size() - remove; index < text.size(); ++index)
        {
            if (text[index] != '0')
                return std::nullopt;
        }
        text.resize(text.size() - remove);
        if (text.empty())
            text = "0";
    }
    else if (decimalShift > 0)
    {
        if (decimalShift > 20 || text.size() + static_cast<std::size_t>(decimalShift) > 21)
            return std::nullopt;
        text.append(static_cast<std::size_t>(decimalShift), '0');
    }
    while (text.size() > 1 && text.front() == '0')
        text.erase(text.begin());
    if (negative && text != "0")
        text.insert(text.begin(), '-');
    return text;
}

bool IsMathematicalInteger(std::string_view source)
{
    std::string text = WithoutSeparators(source);
    if (text.starts_with('-'))
        text.erase(text.begin());
    const std::size_t exponentPosition = text.find_first_of("eE");
    const std::size_t coefficientEnd = exponentPosition == std::string::npos ? text.size() : exponentPosition;
    bool nonzero = false;
    for (std::size_t index = 0; index < coefficientEnd; ++index)
    {
        if (text[index] >= '1' && text[index] <= '9')
            nonzero = true;
    }
    if (!nonzero)
        return true;
    long long exponent = 0;
    if (exponentPosition != std::string::npos)
    {
        std::string_view exponentText(text.data() + exponentPosition + 1, text.size() - exponentPosition - 1);
        bool exponentNegative = false;
        if (exponentText.starts_with('+'))
            exponentText.remove_prefix(1);
        else if (exponentText.starts_with('-'))
        {
            exponentNegative = true;
            exponentText.remove_prefix(1);
        }
        unsigned long long magnitude = 0;
        const auto parsed = std::from_chars(exponentText.data(), exponentText.data() + exponentText.size(), magnitude);
        if (parsed.ec == std::errc::result_out_of_range)
        {
            if (!exponentNegative)
                return true;
            return false;
        }
        if (parsed.ec != std::errc{} || parsed.ptr != exponentText.data() + exponentText.size())
            return false;
        if (magnitude > static_cast<unsigned long long>(std::numeric_limits<long long>::max()))
            return !exponentNegative;
        exponent = exponentNegative ? -static_cast<long long>(magnitude) : static_cast<long long>(magnitude);
        text.resize(exponentPosition);
    }
    const std::size_t point = text.find('.');
    const std::size_t fractionDigits = point == std::string::npos ? 0 : text.size() - point - 1;
    std::size_t trailingZeroes = 0;
    for (std::size_t index = text.size(); index > 0 && text[index - 1] == '0'; --index)
        ++trailingZeroes;
    return exponent - static_cast<long long>(fractionDigits) + static_cast<long long>(trailingZeroes) >= 0;
}
} // namespace

Number::Number(std::string lexeme) : m_lexeme(std::move(lexeme))
{
}

Result<Number, Diagnostic> Number::Parse(std::string_view lexeme)
{
    if (!ValidNumber(lexeme))
    {
        return Result<Number, Diagnostic>::Failure(NumberError(ErrorCode::InvalidNumber, "invalid number literal"));
    }
    return Result<Number, Diagnostic>::Success(Number(std::string(lexeme)));
}

const std::string& Number::String() const noexcept
{
    return m_lexeme;
}

std::string Number::Canonical() const
{
    return CanonicalNumber(m_lexeme);
}

bool Number::IsIntegral() const
{
    return IsMathematicalInteger(m_lexeme);
}

Result<std::int64_t, Diagnostic> Number::Int64() const
{
    const auto integer = ExactInteger(m_lexeme);
    if (!integer)
    {
        return Result<std::int64_t, Diagnostic>::Failure(
            NumberError(ErrorCode::NumericRange, "number is not an integer")
        );
    }
    std::int64_t value = 0;
    const auto converted = std::from_chars(integer->data(), integer->data() + integer->size(), value);
    if (converted.ec != std::errc{} || converted.ptr != integer->data() + integer->size())
        return Result<std::int64_t, Diagnostic>::Failure(
            NumberError(ErrorCode::NumericRange, "number is outside signed integer range")
        );
    return Result<std::int64_t, Diagnostic>::Success(value);
}

Result<std::uint64_t, Diagnostic> Number::Uint64() const
{
    const auto integer = ExactInteger(m_lexeme);
    if (!integer)
        return Result<std::uint64_t, Diagnostic>::Failure(
            NumberError(ErrorCode::NumericRange, "number is not an integer")
        );
    if (integer->starts_with('-'))
        return Result<std::uint64_t, Diagnostic>::Failure(NumberError(ErrorCode::NumericRange, "number is negative"));
    std::uint64_t value = 0;
    const auto converted = std::from_chars(integer->data(), integer->data() + integer->size(), value);
    if (converted.ec != std::errc{} || converted.ptr != integer->data() + integer->size())
        return Result<std::uint64_t, Diagnostic>::Failure(
            NumberError(ErrorCode::NumericRange, "number is outside unsigned integer range")
        );
    return Result<std::uint64_t, Diagnostic>::Success(value);
}

Result<double, Diagnostic> Number::Float64() const
{
    const std::string text = WithoutSeparators(m_lexeme);
    double value = 0.0;
    const auto converted = std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::general);
    if (converted.ec != std::errc{} || converted.ptr != text.data() + text.size() || !std::isfinite(value))
    {
        return Result<double, Diagnostic>::Failure(
            NumberError(ErrorCode::NumericRange, "number cannot be represented as a finite float64")
        );
    }
    return Result<double, Diagnostic>::Success(value);
}

} // namespace tlps
