#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "internal.h"
#include "number.h"

#include <errno.h>
#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct NumberLexemeInfo
{
    Tlps_Bool negative;
    Tlps_Bool exponent_present;
    Tlps_Bool exponent_negative;
    size_t coefficient_start;
    size_t coefficient_end;
    size_t coefficient_digits;
    size_t fraction_digits;
    size_t exponent_start;
    size_t exponent_end;
    size_t exponent_digits;
    size_t total_digits;
} NumberLexemeInfo;

typedef struct NumberBigSigned
{
    Tlps_Bool negative;
    char *digits;
    size_t length;
    size_t allocation_size;
} NumberBigSigned;

typedef struct NumberParts
{
    const Tlps_Allocator *allocator;
    Tlps_Bool negative;
    char *digits;
    size_t digits_allocation_size;
    size_t length;
    size_t fraction_digits;
    size_t trailing_zeroes;
    NumberBigSigned exponent;
} NumberParts;

static Tlps_Status parse_lexeme(Tlps_TextView lexeme,
                                NumberLexemeInfo *out_info);
static Tlps_Status validate_info(const NumberLexemeInfo *info,
                                Tlps_TextView lexeme,
                                const Tlps_Limits *limits,
                                Tlps_Bool check_exponent);
static void big_destroy(const Tlps_Allocator *allocator,
                        NumberBigSigned *value);
static Tlps_Status big_copy(const Tlps_Allocator *allocator,
                            const NumberBigSigned *source,
                            NumberBigSigned *out_value);
static Tlps_Status big_add_int64(const Tlps_Allocator *allocator,
                                 NumberBigSigned *value,
                                 int64_t amount);
static Tlps_Status big_from_exponent(const Tlps_Allocator *allocator,
                                     Tlps_TextView lexeme,
                                     const NumberLexemeInfo *info,
                                     NumberBigSigned *out_value);
static int big_compare(const NumberBigSigned *left,
                       const NumberBigSigned *right);
static int big_compare_int64(const NumberBigSigned *value, int64_t other);
static Tlps_Status big_to_uint64(const NumberBigSigned *value,
                                 uint64_t *out_value);
static Tlps_Status big_to_int64(const NumberBigSigned *value,
                                int64_t *out_value);

static Tlps_Bool is_digit(uint8_t value)
{
    return value >= UINT8_C('0') && value <= UINT8_C('9') ? TLPS_TRUE
                                                           : TLPS_FALSE;
}

static Tlps_Bool consume_digits(const char *text,
                                size_t length,
                                size_t *inout_index,
                                size_t *out_count)
{
    size_t index = *inout_index;
    size_t count = 0u;
    Tlps_Bool previous_digit = TLPS_FALSE;

    if (index >= length || is_digit((uint8_t)text[index]) == TLPS_FALSE)
    {
        return TLPS_FALSE;
    }
    while (index < length)
    {
        uint8_t value = (uint8_t)text[index];

        if (is_digit(value) == TLPS_TRUE)
        {
            ++index;
            ++count;
            previous_digit = TLPS_TRUE;
            continue;
        }
        if (value == UINT8_C('_'))
        {
            if (previous_digit == TLPS_FALSE || index + 1u >= length ||
                is_digit((uint8_t)text[index + 1u]) == TLPS_FALSE)
            {
                return TLPS_FALSE;
            }
            ++index;
            previous_digit = TLPS_FALSE;
            continue;
        }
        break;
    }
    if (previous_digit == TLPS_FALSE)
    {
        return TLPS_FALSE;
    }
    *inout_index = index;
    *out_count = count;
    return TLPS_TRUE;
}

static Tlps_Status parse_lexeme(Tlps_TextView lexeme,
                                NumberLexemeInfo *out_info)
{
    const char *text = lexeme.data;
    size_t index = 0u;
    size_t count;
    NumberLexemeInfo info;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(&info, 0, sizeof(info));
    if (lexeme.length == 0u || text == NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (text[index] == '-')
    {
        info.negative = TLPS_TRUE;
        ++index;
    }
    info.coefficient_start = index;
    if (consume_digits(text, lexeme.length, &index, &count) == TLPS_FALSE)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    info.coefficient_digits = count;
    info.fraction_digits = 0u;
    if (index < lexeme.length && text[index] == '.')
    {
        ++index;
        if (consume_digits(text, lexeme.length, &index, &count) == TLPS_FALSE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (SIZE_MAX - info.coefficient_digits < count)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        info.coefficient_digits += count;
        info.fraction_digits = count;
    }
    info.coefficient_end = index;
    info.exponent_start = index;
    info.exponent_end = index;
    if (index < lexeme.length && (text[index] == 'e' || text[index] == 'E'))
    {
        info.exponent_present = TLPS_TRUE;
        ++index;
        if (index < lexeme.length &&
            (text[index] == '+' || text[index] == '-'))
        {
            info.exponent_negative = text[index] == '-' ? TLPS_TRUE : TLPS_FALSE;
            ++index;
        }
        info.exponent_start = index;
        if (consume_digits(text, lexeme.length, &index, &count) == TLPS_FALSE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        info.exponent_digits = count;
        info.exponent_end = index;
    }
    if (index != lexeme.length)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (SIZE_MAX - info.coefficient_digits < info.exponent_digits)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    info.total_digits = info.coefficient_digits +
                        info.exponent_digits;
    *out_info = info;
    return TLPS_STATUS_OK;
}

static size_t uint64_text(uint64_t value, char *out_text)
{
    char reverse[32];
    size_t length = 0u;
    size_t index;

    do
    {
        reverse[length] = (char)('0' + (value % UINT64_C(10)));
        value /= UINT64_C(10);
        ++length;
    } while (value != 0u);
    for (index = 0u; index < length; ++index)
    {
        out_text[index] = reverse[length - index - 1u];
    }
    return length;
}

static Tlps_Bool exponent_within(Tlps_TextView lexeme,
                                 const NumberLexemeInfo *info,
                                 int64_t maximum)
{
    char maximum_text[32];
    size_t maximum_length;
    size_t first_nonzero = SIZE_MAX;
    size_t significant_length = 0u;
    size_t index;

    if (info->exponent_present == TLPS_FALSE)
    {
        return TLPS_TRUE;
    }
    maximum_length = uint64_text((uint64_t)maximum, maximum_text);
    for (index = info->exponent_start; index < info->exponent_end; ++index)
    {
        char value = lexeme.data[index];

        if (value == '_')
        {
            continue;
        }
        if (first_nonzero == SIZE_MAX && value != '0')
        {
            first_nonzero = index;
        }
        if (first_nonzero != SIZE_MAX)
        {
            ++significant_length;
        }
    }
    if (first_nonzero == SIZE_MAX)
    {
        return TLPS_TRUE;
    }
    if (significant_length != maximum_length)
    {
        return significant_length < maximum_length ? TLPS_TRUE : TLPS_FALSE;
    }
    significant_length = 0u;
    for (index = first_nonzero; index < info->exponent_end; ++index)
    {
        char value = lexeme.data[index];

        if (value == '_')
        {
            continue;
        }
        if (value != maximum_text[significant_length])
        {
            return value < maximum_text[significant_length] ? TLPS_TRUE
                                                              : TLPS_FALSE;
        }
        ++significant_length;
    }
    return TLPS_TRUE;
}

static Tlps_Status validate_info(const NumberLexemeInfo *info,
                                Tlps_TextView lexeme,
                                const Tlps_Limits *limits,
                                Tlps_Bool check_exponent)
{
    if ((uintmax_t)info->total_digits > (uintmax_t)limits->max_number_digits)
    {
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    if (check_exponent == TLPS_TRUE &&
        exponent_within(lexeme, info, limits->max_number_exponent) == TLPS_FALSE)
    {
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status normalized_limits(const Tlps_Limits *limits,
                                     Tlps_Limits *out_limits)
{
    return tlps_limits_normalize(limits, out_limits);
}

Tlps_Status Tlps_Number_ValidateLexeme(Tlps_TextView lexeme,
                                       const Tlps_Limits *limits,
                                       size_t *out_digit_count)
{
    Tlps_Limits normalized;
    NumberLexemeInfo info;
    Tlps_Status status;

    if (out_digit_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_digit_count = 0u;
    status = parse_lexeme(lexeme, &info);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = normalized_limits(limits, &normalized);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    *out_digit_count = info.total_digits;
    return validate_info(&info, lexeme, &normalized, TLPS_FALSE);
}

Tlps_Status Tlps_Number_Validate(Tlps_TextView lexeme,
                                 const Tlps_Limits *limits)
{
    Tlps_Limits normalized;
    NumberLexemeInfo info;
    Tlps_Status status;

    status = parse_lexeme(lexeme, &info);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = normalized_limits(limits, &normalized);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    return validate_info(&info, lexeme, &normalized, TLPS_TRUE);
}

static void big_zero(NumberBigSigned *value)
{
    value->negative = TLPS_FALSE;
    value->digits = NULL;
    value->length = 0u;
    value->allocation_size = 0u;
}

static void big_destroy(const Tlps_Allocator *allocator,
                        NumberBigSigned *value)
{
    if (value == NULL)
    {
        return;
    }
    if (value->digits != NULL)
    {
        tlps_dealloc_raw(allocator,
                         value->digits,
                         value->allocation_size == 0u ? value->length + 1u
                                                       : value->allocation_size,
                         tlps_default_alignment());
    }
    big_zero(value);
}

static Tlps_Status allocate_digits(const Tlps_Allocator *allocator,
                                   size_t length,
                                   char **out_digits)
{
    size_t allocation_size;

    if (out_digits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_digits = NULL;
    if (tlps_size_add(length, 1u, &allocation_size) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    *out_digits = (char *)tlps_alloc_raw(allocator,
                                         allocation_size,
                                         tlps_default_alignment());
    if (*out_digits == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    (*out_digits)[length] = '\0';
    return TLPS_STATUS_OK;
}

static Tlps_Status big_copy(const Tlps_Allocator *allocator,
                            const NumberBigSigned *source,
                            NumberBigSigned *out_value)
{
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    big_zero(out_value);
    if (source == NULL || source->length == 0u)
    {
        return TLPS_STATUS_OK;
    }
    status = allocate_digits(allocator, source->length, &out_value->digits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    memcpy(out_value->digits, source->digits, source->length);
    out_value->length = source->length;
    out_value->allocation_size = source->length + 1u;
    out_value->negative = source->negative;
    return TLPS_STATUS_OK;
}

static Tlps_Status big_from_exponent(const Tlps_Allocator *allocator,
                                     Tlps_TextView lexeme,
                                     const NumberLexemeInfo *info,
                                     NumberBigSigned *out_value)
{
    size_t first = SIZE_MAX;
    size_t length = 0u;
    size_t index;
    size_t write = 0u;
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    big_zero(out_value);
    if (info->exponent_present == TLPS_FALSE)
    {
        return TLPS_STATUS_OK;
    }
    for (index = info->exponent_start; index < info->exponent_end; ++index)
    {
        if (lexeme.data[index] != '_' &&
            (first != SIZE_MAX || lexeme.data[index] != '0'))
        {
            if (first == SIZE_MAX)
            {
                first = index;
            }
            ++length;
        }
    }
    if (first == SIZE_MAX)
    {
        return TLPS_STATUS_OK;
    }
    status = allocate_digits(allocator, length, &out_value->digits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    for (index = first; index < info->exponent_end; ++index)
    {
        if (lexeme.data[index] != '_')
        {
            out_value->digits[write] = lexeme.data[index];
            ++write;
        }
    }
    out_value->length = length;
    out_value->allocation_size = length + 1u;
    out_value->negative = info->exponent_negative;
    return TLPS_STATUS_OK;
}

static int compare_magnitude(const char *left,
                             size_t left_length,
                             const char *right,
                             size_t right_length)
{
    size_t index;

    if (left_length != right_length)
    {
        return left_length < right_length ? -1 : 1;
    }
    for (index = 0u; index < left_length; ++index)
    {
        if (left[index] != right[index])
        {
            return left[index] < right[index] ? -1 : 1;
        }
    }
    return 0;
}

static Tlps_Status add_magnitudes(const Tlps_Allocator *allocator,
                                  const char *left,
                                  size_t left_length,
                                  const char *right,
                                  size_t right_length,
                                  char **out_digits,
                                  size_t *out_length,
                                  size_t *out_allocation_size)
{
    size_t length = left_length > right_length ? left_length : right_length;
    size_t allocation_length;
    size_t left_index = left_length;
    size_t right_index = right_length;
    size_t result_index;
    unsigned carry = 0u;
    char *result;
    Tlps_Status status;

    if (out_digits == NULL || out_length == NULL || out_allocation_size == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_size_add(length, 1u, &allocation_length) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    status = allocate_digits(allocator, allocation_length, &result);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    result_index = allocation_length;
    while (left_index != 0u || right_index != 0u || carry != 0u)
    {
        unsigned digit = carry;

        if (left_index != 0u)
        {
            --left_index;
            digit += (unsigned)(left[left_index] - '0');
        }
        if (right_index != 0u)
        {
            --right_index;
            digit += (unsigned)(right[right_index] - '0');
        }
        --result_index;
        result[result_index] = (char)('0' + digit % 10u);
        carry = digit / 10u;
    }
    if (result_index != 0u)
    {
        memmove(result, result + result_index, allocation_length - result_index);
    }
    *out_length = allocation_length - result_index;
    result[*out_length] = '\0';
    *out_digits = result;
    *out_allocation_size = allocation_length + 1u;
    return TLPS_STATUS_OK;
}

static Tlps_Status subtract_magnitudes(const Tlps_Allocator *allocator,
                                       const char *left,
                                       size_t left_length,
                                       const char *right,
                                       size_t right_length,
                                       char **out_digits,
                                       size_t *out_length,
                                       size_t *out_allocation_size)
{
    size_t result_index = left_length;
    size_t left_index = left_length;
    size_t right_index = right_length;
    unsigned borrow = 0u;
    char *result;
    size_t first;
    Tlps_Status status;

    if (out_digits == NULL || out_length == NULL || out_allocation_size == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = allocate_digits(allocator, left_length, &result);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    while (left_index != 0u)
    {
        int digit;

        --left_index;
        digit = (int)(left[left_index] - '0') - (int)borrow;
        if (right_index != 0u)
        {
            --right_index;
            digit -= (int)(right[right_index] - '0');
        }
        if (digit < 0)
        {
            digit += 10;
            borrow = 1u;
        }
        else
        {
            borrow = 0u;
        }
        --result_index;
        result[result_index] = (char)('0' + digit);
    }
    first = result_index;
    while (first < left_length && result[first] == '0')
    {
        ++first;
    }
    if (first == left_length)
    {
        result[0] = '\0';
        *out_digits = result;
        *out_length = 0u;
        *out_allocation_size = left_length + 1u;
        return TLPS_STATUS_OK;
    }
    memmove(result, result + first, left_length - first);
    *out_length = left_length - first;
    result[*out_length] = '\0';
    *out_digits = result;
    *out_allocation_size = left_length + 1u;
    return TLPS_STATUS_OK;
}

static Tlps_Status big_add_int64(const Tlps_Allocator *allocator,
                                 NumberBigSigned *value,
                                 int64_t amount)
{
    char small[32];
    uint64_t magnitude;
    size_t small_length;
    char *replacement = NULL;
    size_t replacement_length = 0u;
    size_t replacement_allocation_size = 0u;
    int comparison;
    Tlps_Status status;

    if (value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (amount < 0)
    {
        magnitude = (uint64_t)(-(amount + 1)) + UINT64_C(1);
    }
    else
    {
        magnitude = (uint64_t)amount;
    }
    if (magnitude == 0u)
    {
        return TLPS_STATUS_OK;
    }
    small_length = uint64_text(magnitude, small);
    if (value->length == 0u)
    {
        status = allocate_digits(allocator, small_length, &replacement);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        memcpy(replacement, small, small_length);
        value->digits = replacement;
        value->length = small_length;
        value->allocation_size = small_length + 1u;
        value->negative = amount < 0 ? TLPS_TRUE : TLPS_FALSE;
        return TLPS_STATUS_OK;
    }
    if ((value->negative == TLPS_TRUE) == (amount < 0))
    {
        status = add_magnitudes(allocator,
                                value->digits,
                                value->length,
                                small,
                                small_length,
                                &replacement,
                                &replacement_length,
                                &replacement_allocation_size);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        big_destroy(allocator, value);
        value->digits = replacement;
        value->length = replacement_length;
        value->allocation_size = replacement_allocation_size;
        value->negative = amount < 0 ? TLPS_TRUE : TLPS_FALSE;
        return TLPS_STATUS_OK;
    }
    comparison = compare_magnitude(value->digits,
                                   value->length,
                                   small,
                                   small_length);
    if (comparison == 0)
    {
        big_destroy(allocator, value);
        return TLPS_STATUS_OK;
    }
    if (comparison > 0)
    {
        status = subtract_magnitudes(allocator,
                                     value->digits,
                                     value->length,
                                     small,
                                     small_length,
                                     &replacement,
                                     &replacement_length,
                                     &replacement_allocation_size);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        big_destroy(allocator, value);
        value->digits = replacement;
        value->length = replacement_length;
        value->allocation_size = replacement_allocation_size;
        return TLPS_STATUS_OK;
    }
    status = subtract_magnitudes(allocator,
                                 small,
                                 small_length,
                                 value->digits,
                                 value->length,
                                 &replacement,
                                 &replacement_length,
                                 &replacement_allocation_size);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    big_destroy(allocator, value);
    value->digits = replacement;
    value->length = replacement_length;
    value->allocation_size = replacement_allocation_size;
    value->negative = amount < 0 ? TLPS_TRUE : TLPS_FALSE;
    return TLPS_STATUS_OK;
}

static int big_compare(const NumberBigSigned *left,
                       const NumberBigSigned *right)
{
    int magnitude;

    if (left->length == 0u && right->length == 0u)
    {
        return 0;
    }
    if (left->negative != right->negative)
    {
        return left->negative == TLPS_TRUE ? -1 : 1;
    }
    magnitude = compare_magnitude(left->digits,
                                  left->length,
                                  right->digits,
                                  right->length);
    return left->negative == TLPS_TRUE ? -magnitude : magnitude;
}

static int big_compare_int64(const NumberBigSigned *value, int64_t other)
{
    char text[32];
    uint64_t magnitude;
    size_t length;
    Tlps_Bool negative;
    int comparison;

    if (other < 0)
    {
        magnitude = (uint64_t)(-(other + 1)) + UINT64_C(1);
        negative = TLPS_TRUE;
    }
    else
    {
        magnitude = (uint64_t)other;
        negative = TLPS_FALSE;
    }
    if (magnitude == 0u)
    {
        if (value->length == 0u)
        {
            return 0;
        }
        return value->negative == TLPS_TRUE ? -1 : 1;
    }
    if (value->length == 0u)
    {
        return negative == TLPS_TRUE ? 1 : -1;
    }
    if (value->negative != negative)
    {
        return value->negative == TLPS_TRUE ? -1 : 1;
    }
    length = uint64_text(magnitude, text);
    comparison = compare_magnitude(value->digits, value->length, text, length);
    return value->negative == TLPS_TRUE ? -comparison : comparison;
}

static Tlps_Status big_to_uint64(const NumberBigSigned *value,
                                 uint64_t *out_value)
{
    size_t index;
    uint64_t result = 0u;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = 0u;
    if (value == NULL || value->negative == TLPS_TRUE)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    for (index = 0u; index < value->length; ++index)
    {
        uint64_t digit = (uint64_t)(value->digits[index] - '0');

        if (result > (UINT64_MAX - digit) / UINT64_C(10))
        {
            return TLPS_STATUS_OVERFLOW;
        }
        result = result * UINT64_C(10) + digit;
    }
    *out_value = result;
    return TLPS_STATUS_OK;
}

static Tlps_Status big_to_int64(const NumberBigSigned *value,
                                int64_t *out_value)
{
    uint64_t magnitude;
    uint64_t negative_limit = UINT64_C(9223372036854775808);
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = 0;
    if (value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (value->negative == TLPS_TRUE)
    {
        NumberBigSigned positive = *value;

        positive.negative = TLPS_FALSE;
        status = big_to_uint64(&positive, &magnitude);
        if (status != TLPS_STATUS_OK || magnitude > negative_limit)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        if (magnitude == negative_limit)
        {
            *out_value = INT64_MIN;
        }
        else
        {
            *out_value = -(int64_t)magnitude;
        }
        return TLPS_STATUS_OK;
    }
    status = big_to_uint64(value, &magnitude);
    if (status != TLPS_STATUS_OK || magnitude > UINT64_C(9223372036854775807))
    {
        return TLPS_STATUS_OVERFLOW;
    }
    *out_value = (int64_t)magnitude;
    return TLPS_STATUS_OK;
}

static Tlps_Status parts_build(Tlps_TextView lexeme,
                               const Tlps_Limits *limits,
                               Tlps_Bool enforce_limits,
                               NumberParts *out_parts)
{
    NumberLexemeInfo info;
    Tlps_Limits normalized;
    const Tlps_Allocator *allocator = Tlps_Allocator_Default();
    size_t index;
    size_t write = 0u;
    size_t first = 0u;
    size_t last;
    Tlps_Status status;

    if (out_parts == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_parts, 0, sizeof(*out_parts));
    status = parse_lexeme(lexeme, &info);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (enforce_limits == TLPS_TRUE)
    {
        status = normalized_limits(limits, &normalized);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        status = validate_info(&info, lexeme, &normalized, TLPS_TRUE);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    out_parts->allocator = allocator;
    out_parts->digits_allocation_size = info.coefficient_digits + 1u;
    status = allocate_digits(allocator,
                             info.coefficient_digits,
                             &out_parts->digits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    for (index = info.coefficient_start; index < info.coefficient_end; ++index)
    {
        if (lexeme.data[index] != '_' && lexeme.data[index] != '.')
        {
            out_parts->digits[write] = lexeme.data[index];
            ++write;
        }
    }
    last = write;
    while (first + 1u < last && out_parts->digits[first] == '0')
    {
        ++first;
    }
    if (out_parts->digits[first] == '0' && first + 1u == last)
    {
        out_parts->digits[0] = '0';
        out_parts->length = 1u;
        out_parts->trailing_zeroes = 0u;
    }
    else
    {
        while (last > first + 1u && out_parts->digits[last - 1u] == '0')
        {
            --last;
        }
        out_parts->trailing_zeroes = write - last;
        memmove(out_parts->digits,
                out_parts->digits + first,
                last - first);
        out_parts->length = last - first;
    }
    out_parts->negative = info.negative;
    out_parts->fraction_digits = info.fraction_digits;
    status = big_from_exponent(allocator,
                               lexeme,
                               &info,
                               &out_parts->exponent);
    if (status != TLPS_STATUS_OK)
    {
        tlps_dealloc_raw(allocator,
                         out_parts->digits,
                         out_parts->digits_allocation_size,
                         tlps_default_alignment());
        memset(out_parts, 0, sizeof(*out_parts));
        return status;
    }
    return TLPS_STATUS_OK;
}

static void parts_destroy(NumberParts *parts)
{
    if (parts == NULL)
    {
        return;
    }
    big_destroy(parts->allocator, &parts->exponent);
    if (parts->digits != NULL)
    {
        tlps_dealloc_raw(parts->allocator,
                         parts->digits,
                         parts->digits_allocation_size,
                         tlps_default_alignment());
    }
    memset(parts, 0, sizeof(*parts));
}

static Tlps_Status size_difference(size_t left,
                                   size_t right,
                                   int64_t *out_difference)
{
    size_t difference;

    if (out_difference == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (left >= right)
    {
        difference = left - right;
        if ((uintmax_t)difference > (uintmax_t)INT64_MAX)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        *out_difference = (int64_t)difference;
        return TLPS_STATUS_OK;
    }
    difference = right - left;
    if ((uintmax_t)difference > (uintmax_t)INT64_MAX)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    *out_difference = -(int64_t)difference;
    return TLPS_STATUS_OK;
}

static Tlps_Status parts_scale(const NumberParts *parts,
                               NumberBigSigned *out_scale)
{
    int64_t base;
    Tlps_Status status;

    status = size_difference(parts->fraction_digits,
                             parts->trailing_zeroes,
                             &base);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = big_copy(parts->allocator, &parts->exponent, out_scale);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (out_scale->length != 0u)
    {
        out_scale->negative = out_scale->negative == TLPS_TRUE ? TLPS_FALSE
                                                                : TLPS_TRUE;
    }
    status = big_add_int64(parts->allocator, out_scale, base);
    if (status != TLPS_STATUS_OK)
    {
        big_destroy(parts->allocator, out_scale);
    }
    return status;
}

static Tlps_Status parts_adjusted(const NumberParts *parts,
                                  NumberBigSigned *out_adjusted)
{
    int64_t base;
    Tlps_Status status;

    status = size_difference(parts->length - 1u,
                             parts->fraction_digits,
                             &base);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (parts->trailing_zeroes > (size_t)INT64_MAX)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    if (base >= 0 &&
        parts->trailing_zeroes > (size_t)(INT64_MAX - base))
    {
        return TLPS_STATUS_OVERFLOW;
    }
    if (base < 0 &&
        parts->trailing_zeroes > (size_t)(INT64_MAX + base))
    {
        return TLPS_STATUS_OVERFLOW;
    }
    base += (int64_t)parts->trailing_zeroes;
    status = big_copy(parts->allocator, &parts->exponent, out_adjusted);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = big_add_int64(parts->allocator, out_adjusted, base);
    if (status != TLPS_STATUS_OK)
    {
        big_destroy(parts->allocator, out_adjusted);
    }
    return status;
}

static Tlps_Status integer_magnitude(const NumberParts *parts,
                                     uint64_t maximum,
                                     uint64_t *out_magnitude)
{
    NumberBigSigned scale;
    NumberBigSigned append;
    uint64_t appended;
    uint64_t value = 0u;
    size_t index;
    Tlps_Status status;

    *out_magnitude = 0u;
    if (parts->length == 1u && parts->digits[0] == '0')
    {
        return TLPS_STATUS_OK;
    }
    big_zero(&scale);
    big_zero(&append);
    status = parts_scale(parts, &scale);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (big_compare_int64(&scale, 0) > 0)
    {
        big_destroy(parts->allocator, &scale);
        return TLPS_STATUS_OVERFLOW;
    }
    status = big_copy(parts->allocator, &scale, &append);
    big_destroy(parts->allocator, &scale);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (append.length != 0u)
    {
        append.negative = TLPS_FALSE;
        if (big_to_uint64(&append, &appended) != TLPS_STATUS_OK)
        {
            big_destroy(parts->allocator, &append);
            return TLPS_STATUS_OVERFLOW;
        }
    }
    else
    {
        appended = 0u;
    }
    if (parts->length > 20u || appended > UINT64_C(20) - parts->length)
    {
        big_destroy(parts->allocator, &append);
        return TLPS_STATUS_OVERFLOW;
    }
    for (index = 0u; index < parts->length; ++index)
    {
        uint64_t digit = (uint64_t)(parts->digits[index] - '0');

        if (value > (maximum - digit) / UINT64_C(10))
        {
            big_destroy(parts->allocator, &append);
            return TLPS_STATUS_OVERFLOW;
        }
        value = value * UINT64_C(10) + digit;
    }
    while (appended != 0u)
    {
        if (value > maximum / UINT64_C(10))
        {
            big_destroy(parts->allocator, &append);
            return TLPS_STATUS_OVERFLOW;
        }
        value *= UINT64_C(10);
        --appended;
    }
    big_destroy(parts->allocator, &append);
    *out_magnitude = value;
    return TLPS_STATUS_OK;
}

static Tlps_Status number_parts_for_operation(Tlps_TextView lexeme,
                                              const Tlps_Limits *limits,
                                              NumberParts *out_parts)
{
    return parts_build(lexeme, limits, TLPS_TRUE, out_parts);
}

Tlps_Status Tlps_Number_IsIntegralWithLimits(Tlps_TextView lexeme,
                                             const Tlps_Limits *limits,
                                             Tlps_Bool *out_integral)
{
    NumberParts parts;
    NumberBigSigned scale;
    Tlps_Status status;

    if (out_integral == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_integral = TLPS_FALSE;
    status = number_parts_for_operation(lexeme, limits, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (parts.length == 1u && parts.digits[0] == '0')
    {
        *out_integral = TLPS_TRUE;
        parts_destroy(&parts);
        return TLPS_STATUS_OK;
    }
    big_zero(&scale);
    status = parts_scale(&parts, &scale);
    if (status == TLPS_STATUS_OK)
    {
        *out_integral = big_compare_int64(&scale, 0) <= 0 ? TLPS_TRUE
                                                           : TLPS_FALSE;
    }
    big_destroy(parts.allocator, &scale);
    parts_destroy(&parts);
    return status;
}

Tlps_Status Tlps_Number_IsIntegral(Tlps_TextView lexeme,
                                   Tlps_Bool *out_integral)
{
    NumberParts parts;
    NumberBigSigned scale;
    Tlps_Status status;

    if (out_integral == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_integral = TLPS_FALSE;
    status = parts_build(lexeme, NULL, TLPS_FALSE, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (parts.length == 1u && parts.digits[0] == '0')
    {
        *out_integral = TLPS_TRUE;
        parts_destroy(&parts);
        return TLPS_STATUS_OK;
    }
    big_zero(&scale);
    status = parts_scale(&parts, &scale);
    if (status == TLPS_STATUS_OK)
    {
        *out_integral = big_compare_int64(&scale, 0) <= 0 ? TLPS_TRUE
                                                           : TLPS_FALSE;
    }
    big_destroy(parts.allocator, &scale);
    parts_destroy(&parts);
    return status;
}

static Tlps_Status number_equal_parts(const NumberParts *left,
                                      const NumberParts *right,
                                      Tlps_Bool *out_equal)
{
    NumberBigSigned left_scale;
    NumberBigSigned right_scale;
    Tlps_Status status;

    *out_equal = TLPS_FALSE;
    if (left->length == 1u && left->digits[0] == '0')
    {
        *out_equal = right->length == 1u && right->digits[0] == '0'
                         ? TLPS_TRUE
                         : TLPS_FALSE;
        return TLPS_STATUS_OK;
    }
    if (right->length == 1u && right->digits[0] == '0')
    {
        return TLPS_STATUS_OK;
    }
    if (left->negative != right->negative || left->length != right->length ||
        memcmp(left->digits, right->digits, left->length) != 0)
    {
        return TLPS_STATUS_OK;
    }
    big_zero(&left_scale);
    big_zero(&right_scale);
    status = parts_scale(left, &left_scale);
    if (status == TLPS_STATUS_OK)
    {
        status = parts_scale(right, &right_scale);
    }
    if (status == TLPS_STATUS_OK && big_compare(&left_scale, &right_scale) == 0)
    {
        *out_equal = TLPS_TRUE;
    }
    big_destroy(left->allocator, &left_scale);
    big_destroy(right->allocator, &right_scale);
    return status;
}

Tlps_Status Tlps_Number_EqualWithLimits(Tlps_TextView left,
                                        Tlps_TextView right,
                                        const Tlps_Limits *limits,
                                        Tlps_Bool *out_equal)
{
    NumberParts left_parts;
    NumberParts right_parts;
    Tlps_Status status;

    if (out_equal == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_equal = TLPS_FALSE;
    status = number_parts_for_operation(left, limits, &left_parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = number_parts_for_operation(right, limits, &right_parts);
    if (status == TLPS_STATUS_OK)
    {
        status = number_equal_parts(&left_parts, &right_parts, out_equal);
    }
    parts_destroy(&right_parts);
    parts_destroy(&left_parts);
    return status;
}

Tlps_Status Tlps_Number_Equal(Tlps_TextView left,
                              Tlps_TextView right,
                              Tlps_Bool *out_equal)
{
    NumberParts left_parts;
    NumberParts right_parts;
    Tlps_Status status;

    if (out_equal == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_equal = TLPS_FALSE;
    status = parts_build(left, NULL, TLPS_FALSE, &left_parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = parts_build(right, NULL, TLPS_FALSE, &right_parts);
    if (status == TLPS_STATUS_OK)
    {
        status = number_equal_parts(&left_parts, &right_parts, out_equal);
    }
    parts_destroy(&right_parts);
    parts_destroy(&left_parts);
    return status;
}

static Tlps_Status convert_integer(Tlps_TextView lexeme,
                                   unsigned bits,
                                   Tlps_Bool unsigned_target,
                                   const Tlps_Limits *limits,
                                   uint64_t *out_magnitude,
                                   Tlps_Bool *out_negative)
{
    NumberParts parts;
    uint64_t maximum;
    Tlps_Status status;

    if (bits != 8u && bits != 16u && bits != 32u && bits != 64u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (out_magnitude == NULL || out_negative == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_magnitude = 0u;
    *out_negative = TLPS_FALSE;
    status = number_parts_for_operation(lexeme, limits, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (unsigned_target == TLPS_TRUE)
    {
        maximum = bits == 64u ? UINT64_MAX : (UINT64_C(1) << bits) - 1u;
        if (parts.negative == TLPS_TRUE &&
            !(parts.length == 1u && parts.digits[0] == '0'))
        {
            parts_destroy(&parts);
            return TLPS_STATUS_OVERFLOW;
        }
    }
    else
    {
        maximum = bits == 64u
                      ? UINT64_C(9223372036854775808)
                      : (UINT64_C(1) << (bits - 1u));
        if (parts.negative == TLPS_FALSE)
        {
            maximum -= 1u;
        }
    }
    status = integer_magnitude(&parts, maximum, out_magnitude);
    *out_negative = parts.negative;
    parts_destroy(&parts);
    return status;
}

Tlps_Status Tlps_Number_ToSigned(Tlps_TextView lexeme,
                                 unsigned bits,
                                 const Tlps_Limits *limits,
                                 int64_t *out_value)
{
    uint64_t magnitude;
    Tlps_Bool negative;
    uint64_t negative_limit;
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = 0;
    status = convert_integer(lexeme,
                             bits,
                             TLPS_FALSE,
                             limits,
                             &magnitude,
                             &negative);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    negative_limit = bits == 64u ? UINT64_C(9223372036854775808)
                                 : (UINT64_C(1) << (bits - 1u));
    if (negative == TLPS_TRUE)
    {
        if (magnitude == negative_limit && bits == 64u)
        {
            *out_value = INT64_MIN;
        }
        else if (magnitude > negative_limit)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        else
        {
            *out_value = -(int64_t)magnitude;
        }
    }
    else
    {
        *out_value = (int64_t)magnitude;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Number_ToUnsigned(Tlps_TextView lexeme,
                                   unsigned bits,
                                   const Tlps_Limits *limits,
                                   uint64_t *out_value)
{
    uint64_t magnitude;
    Tlps_Bool negative;
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = 0u;
    status = convert_integer(lexeme,
                             bits,
                             TLPS_TRUE,
                             limits,
                             &magnitude,
                             &negative);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    (void)negative;
    *out_value = magnitude;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Number_ToInt64(Tlps_TextView lexeme,
                                const Tlps_Limits *limits,
                                int64_t *out_value)
{
    return Tlps_Number_ToSigned(lexeme, 64u, limits, out_value);
}

Tlps_Status Tlps_Number_ToUint64(Tlps_TextView lexeme,
                                 const Tlps_Limits *limits,
                                 uint64_t *out_value)
{
    return Tlps_Number_ToUnsigned(lexeme, 64u, limits, out_value);
}

static Tlps_Status normalized_number_text(Tlps_TextView lexeme,
                                          const Tlps_Allocator *allocator,
                                          char **out_text,
                                          size_t *out_length)
{
    size_t index;
    size_t length = 0u;
    size_t write = 0u;
    char *text;
    Tlps_Status status;

    if (out_text == NULL || out_length == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_text = NULL;
    *out_length = 0u;
    for (index = 0u; index < lexeme.length; ++index)
    {
        if (lexeme.data[index] != '_')
        {
            ++length;
        }
    }
    status = allocate_digits(allocator, length, &text);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    for (index = 0u; index < lexeme.length; ++index)
    {
        if (lexeme.data[index] != '_')
        {
            text[write] = lexeme.data[index];
            ++write;
        }
    }
    *out_text = text;
    *out_length = length;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_float_c_locale(Tlps_TextView lexeme,
                                        Tlps_Bool single_precision,
                                        void *out_value)
{
    const Tlps_Allocator *allocator = Tlps_Allocator_Default();
    char *text;
    char *end;
    size_t text_length;
    Tlps_Status status;
    int saved_errno;
#if defined(_WIN32)
    _locale_t c_locale;
#else
    locale_t c_locale;
#endif

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
#if defined(_WIN32)
    c_locale = _create_locale(LC_NUMERIC, "C");
    if (c_locale == NULL)
    {
        return TLPS_STATUS_INTERNAL_ERROR;
    }
#else
    c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (c_locale == (locale_t)0)
    {
        return TLPS_STATUS_INTERNAL_ERROR;
    }
#endif
    status = normalized_number_text(lexeme,
                                    allocator,
                                    &text,
                                    &text_length);
    if (status != TLPS_STATUS_OK)
    {
#if defined(_WIN32)
        _free_locale(c_locale);
#else
        freelocale(c_locale);
#endif
        return status;
    }
    errno = 0;
    if (single_precision == TLPS_TRUE)
    {
        float value;
#if defined(_WIN32)
        value = _strtof_l(text, &end, c_locale);
#else
        value = strtof_l(text, &end, c_locale);
#endif

        if (end != text + text_length || errno == ERANGE ||
            isfinite(value) == 0)
        {
            status = TLPS_STATUS_OVERFLOW;
        }
        else
        {
            *(float *)out_value = value;
            status = TLPS_STATUS_OK;
        }
    }
    else
    {
        double value;
#if defined(_WIN32)
        value = _strtod_l(text, &end, c_locale);
#else
        value = strtod_l(text, &end, c_locale);
#endif

        if (end != text + text_length || errno == ERANGE ||
            isfinite(value) == 0)
        {
            status = TLPS_STATUS_OVERFLOW;
        }
        else
        {
            *(double *)out_value = value;
            status = TLPS_STATUS_OK;
        }
    }
    saved_errno = errno;
#if defined(_WIN32)
    _free_locale(c_locale);
#else
    freelocale(c_locale);
#endif
    errno = saved_errno;
    tlps_dealloc_raw(allocator,
                     text,
                     text_length + 1u,
                     tlps_default_alignment());
    return status;
}

Tlps_Status Tlps_Number_ToFloat32(Tlps_TextView lexeme,
                                  const Tlps_Limits *limits,
                                  float *out_value)
{
    NumberParts parts;
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = 0.0f;
    status = number_parts_for_operation(lexeme, limits, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    parts_destroy(&parts);
    return parse_float_c_locale(lexeme, TLPS_TRUE, out_value);
}

Tlps_Status Tlps_Number_ToFloat64(Tlps_TextView lexeme,
                                  const Tlps_Limits *limits,
                                  double *out_value)
{
    NumberParts parts;
    Tlps_Status status;

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = 0.0;
    status = number_parts_for_operation(lexeme, limits, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    parts_destroy(&parts);
    return parse_float_c_locale(lexeme, TLPS_FALSE, out_value);
}

typedef struct NumberOutput
{
    uint8_t *data;
    size_t length;
    size_t offset;
} NumberOutput;

static void output_byte(NumberOutput *output, uint8_t value)
{
    output->data[output->offset] = value;
    ++output->offset;
}

static void output_bytes(NumberOutput *output, const char *text, size_t length)
{
    memcpy(output->data + output->offset, text, length);
    output->offset += length;
}

static void output_zeroes(NumberOutput *output, size_t count)
{
    memset(output->data + output->offset, '0', count);
    output->offset += count;
}

static void output_big(NumberOutput *output, const NumberBigSigned *value)
{
    if (value->negative == TLPS_TRUE && value->length != 0u)
    {
        output_byte(output, (uint8_t)'-');
    }
    output_bytes(output, value->digits, value->length);
}

static Tlps_Status canonical_output_size(const NumberParts *parts,
                                         const NumberBigSigned *adjusted,
                                         size_t *out_size,
                                         Tlps_Bool *out_plain,
                                         int64_t *out_point)
{
    Tlps_Bool plain;
    int64_t point = 0;
    size_t size = parts->negative == TLPS_TRUE ? 1u : 0u;
    size_t extra;
    Tlps_Status status;

    if (parts->length == 1u && parts->digits[0] == '0')
    {
        *out_size = 1u;
        *out_plain = TLPS_TRUE;
        *out_point = 1;
        return TLPS_STATUS_OK;
    }
    plain = big_compare_int64(adjusted, -6) >= 0 &&
            big_compare_int64(adjusted, 20) <= 0 ? TLPS_TRUE : TLPS_FALSE;
    if (plain == TLPS_TRUE)
    {
        status = big_to_int64(adjusted, &point);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        ++point;
        if (point <= 0)
        {
            extra = (size_t)(-point);
            status = tlps_size_add(size, 2u, &size);
            if (status == TLPS_STATUS_OK)
            {
                status = tlps_size_add(size, extra, &size);
            }
            if (status == TLPS_STATUS_OK)
            {
                status = tlps_size_add(size, parts->length, &size);
            }
        }
        else if ((uint64_t)point >= (uint64_t)parts->length)
        {
            extra = (size_t)point - parts->length;
            status = tlps_size_add(size, parts->length, &size);
            if (status == TLPS_STATUS_OK)
            {
                status = tlps_size_add(size, extra, &size);
            }
        }
        else
        {
            status = tlps_size_add(size, parts->length, &size);
            if (status == TLPS_STATUS_OK)
            {
                status = tlps_size_add(size, 1u, &size);
            }
        }
    }
    else
    {
        status = tlps_size_add(size, parts->length, &size);
        if (status == TLPS_STATUS_OK && parts->length > 1u)
        {
            status = tlps_size_add(size, 1u, &size);
        }
        if (status == TLPS_STATUS_OK)
        {
            status = tlps_size_add(size, 1u, &size);
        }
        if (status == TLPS_STATUS_OK)
        {
            status = tlps_size_add(
                adjusted->length,
                adjusted->negative == TLPS_TRUE ? 1u : 0u,
                &extra);
        }
        if (status == TLPS_STATUS_OK)
        {
            status = tlps_size_add(size, extra, &size);
        }
    }
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    *out_size = size;
    *out_plain = plain;
    *out_point = point;
    return TLPS_STATUS_OK;
}

static Tlps_Status canonical_with_parts(const NumberParts *parts,
                                        const Tlps_Allocator *allocator,
                                        Tlps_OwnedBuffer *out_canonical)
{
    NumberBigSigned adjusted;
    Tlps_Allocator copied_allocator;
    NumberOutput output;
    size_t output_size;
    Tlps_Bool plain;
    int64_t point;
    Tlps_Status status;

    big_zero(&adjusted);
    status = parts_adjusted(parts, &adjusted);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = canonical_output_size(parts,
                                   &adjusted,
                                   &output_size,
                                   &plain,
                                   &point);
    if (status != TLPS_STATUS_OK)
    {
        big_destroy(parts->allocator, &adjusted);
        return status;
    }
    status = tlps_allocator_copy(allocator, &copied_allocator);
    if (status != TLPS_STATUS_OK)
    {
        big_destroy(parts->allocator, &adjusted);
        return status;
    }
    status = tlps_owned_alloc(&copied_allocator, output_size, out_canonical);
    if (status != TLPS_STATUS_OK)
    {
        big_destroy(parts->allocator, &adjusted);
        return status;
    }
    output.data = out_canonical->data;
    output.length = output_size;
    output.offset = 0u;
    if (parts->length == 1u && parts->digits[0] == '0')
    {
        output_byte(&output, (uint8_t)'0');
    }
    else
    {
        if (parts->negative == TLPS_TRUE)
        {
            output_byte(&output, (uint8_t)'-');
        }
        if (plain == TLPS_TRUE)
        {
            if (point <= 0)
            {
                output_bytes(&output, "0.", 2u);
                output_zeroes(&output, (size_t)(-point));
                output_bytes(&output, parts->digits, parts->length);
            }
            else if ((uint64_t)point >= (uint64_t)parts->length)
            {
                output_bytes(&output, parts->digits, parts->length);
                output_zeroes(&output,
                              (size_t)point - parts->length);
            }
            else
            {
                output_bytes(&output, parts->digits, (size_t)point);
                output_byte(&output, (uint8_t)'.');
                output_bytes(&output,
                             parts->digits + point,
                             parts->length - (size_t)point);
            }
        }
        else
        {
            output_byte(&output, (uint8_t)parts->digits[0]);
            if (parts->length > 1u)
            {
                output_byte(&output, (uint8_t)'.');
                output_bytes(&output,
                             parts->digits + 1u,
                             parts->length - 1u);
            }
            output_byte(&output, (uint8_t)'e');
            output_big(&output, &adjusted);
        }
    }
    big_destroy(parts->allocator, &adjusted);
    if (output.offset != output.length)
    {
        (void)tlps_owned_release(&copied_allocator, out_canonical);
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Number_CanonicalWithLimits(
    Tlps_TextView lexeme,
    const Tlps_Limits *limits,
    const Tlps_Allocator *allocator,
    Tlps_OwnedBuffer *out_canonical)
{
    NumberParts parts;
    Tlps_Status status;

    if (out_canonical == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_canonical->data = NULL;
    out_canonical->length = 0u;
    status = number_parts_for_operation(lexeme, limits, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = canonical_with_parts(&parts, allocator, out_canonical);
    parts_destroy(&parts);
    return status;
}

Tlps_Status Tlps_Number_Canonical(Tlps_TextView lexeme,
                                  const Tlps_Allocator *allocator,
                                  Tlps_OwnedBuffer *out_canonical)
{
    NumberParts parts;
    Tlps_Status status;

    if (out_canonical == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_canonical->data = NULL;
    out_canonical->length = 0u;
    status = parts_build(lexeme, NULL, TLPS_FALSE, &parts);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = canonical_with_parts(&parts, allocator, out_canonical);
    parts_destroy(&parts);
    return status;
}

Tlps_DiagnosticCode Tlps_Number_DiagnosticCode(Tlps_Status status)
{
    switch (status)
    {
    case TLPS_STATUS_INVALID_INPUT:
        return TLPS_DIAGNOSTIC_INVALID_NUMBER;
    case TLPS_STATUS_LIMIT_EXCEEDED:
        return TLPS_DIAGNOSTIC_LIMIT;
    case TLPS_STATUS_OVERFLOW:
        return TLPS_DIAGNOSTIC_NUMERIC_RANGE;
    default:
        return 0;
    }
}
