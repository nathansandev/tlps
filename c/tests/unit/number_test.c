#include "number.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static Tlps_TextView number_view(const char *text)
{
    return (Tlps_TextView){text, strlen(text)};
}

static int check_canonical(const char *input, const char *expected)
{
    Tlps_OwnedBuffer output = {NULL, 0u};
    const Tlps_Allocator *allocator = Tlps_Allocator_Default();

    CHECK(Tlps_Number_Canonical(number_view(input), allocator, &output) ==
          TLPS_STATUS_OK);
    CHECK(output.length == strlen(expected));
    CHECK(memcmp(output.data, expected, output.length) == 0);
    CHECK(Tlps_Allocator_ReleaseBuffer(allocator, &output) == TLPS_STATUS_OK);
    return 0;
}

static int test_lexical_validation(void)
{
    Tlps_Limits limits;
    size_t digit_count = 0u;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Number_ValidateLexeme(number_view("1_000.25e-2"),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_OK);
    CHECK(digit_count == 7u);
    CHECK(Tlps_Number_Validate(number_view("1_000.25e-2"), &limits) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Number_ValidateLexeme(number_view("1."),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_INVALID_INPUT);
    CHECK(Tlps_Number_ValidateLexeme(number_view(".1"),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_INVALID_INPUT);
    CHECK(Tlps_Number_ValidateLexeme(number_view("1__2"),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_INVALID_INPUT);
    CHECK(Tlps_Number_ValidateLexeme(number_view("+1"),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_INVALID_INPUT);
    limits.max_number_digits = 3u;
    CHECK(Tlps_Number_ValidateLexeme(number_view("1_2_3"),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_OK);
    CHECK(digit_count == 3u);
    CHECK(Tlps_Number_ValidateLexeme(number_view("1_2_3_4"),
                                     &limits,
                                     &digit_count) == TLPS_STATUS_LIMIT_EXCEEDED);
    limits.max_number_digits = 100u;
    limits.max_number_exponent = 2;
    CHECK(Tlps_Number_Validate(number_view("1e3"), &limits) ==
          TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(Tlps_Number_DiagnosticCode(TLPS_STATUS_INVALID_INPUT) ==
          TLPS_DIAGNOSTIC_INVALID_NUMBER);
    CHECK(Tlps_Number_DiagnosticCode(TLPS_STATUS_LIMIT_EXCEEDED) ==
          TLPS_DIAGNOSTIC_LIMIT);
    CHECK(Tlps_Number_DiagnosticCode(TLPS_STATUS_OVERFLOW) ==
          TLPS_DIAGNOSTIC_NUMERIC_RANGE);
    return 0;
}

static int test_exact_integer_conversion(void)
{
    Tlps_Limits limits;
    int64_t signed_value;
    uint64_t unsigned_value;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Number_ToInt64(number_view("9_223_372_036_854_775_807"),
                              &limits,
                              &signed_value) == TLPS_STATUS_OK);
    CHECK(signed_value == INT64_MAX);
    CHECK(Tlps_Number_ToInt64(number_view("-9_223_372_036_854_775_808"),
                              &limits,
                              &signed_value) == TLPS_STATUS_OK);
    CHECK(signed_value == INT64_MIN);
    CHECK(Tlps_Number_ToInt64(number_view("9_223_372_036_854_775_808"),
                              &limits,
                              &signed_value) == TLPS_STATUS_OVERFLOW);
    CHECK(Tlps_Number_ToInt64(number_view("1.0"),
                              &limits,
                              &signed_value) == TLPS_STATUS_OK);
    CHECK(signed_value == 1);
    CHECK(Tlps_Number_ToInt64(number_view("1.5"),
                              &limits,
                              &signed_value) == TLPS_STATUS_OVERFLOW);
    CHECK(Tlps_Number_ToInt64(number_view("1e3"),
                              &limits,
                              &signed_value) == TLPS_STATUS_OK);
    CHECK(signed_value == 1000);
    CHECK(Tlps_Number_ToUint64(number_view("18_446_744_073_709_551_615"),
                               &limits,
                               &unsigned_value) == TLPS_STATUS_OK);
    CHECK(unsigned_value == UINT64_MAX);
    CHECK(Tlps_Number_ToUint64(number_view("-1"),
                               &limits,
                               &unsigned_value) == TLPS_STATUS_OVERFLOW);
    CHECK(Tlps_Number_ToUint64(number_view("-0"),
                               &limits,
                               &unsigned_value) == TLPS_STATUS_OK);
    CHECK(unsigned_value == 0u);
    CHECK(Tlps_Number_ToSigned(number_view("127"),
                               8u,
                               &limits,
                               &signed_value) == TLPS_STATUS_OK);
    CHECK(signed_value == 127);
    CHECK(Tlps_Number_ToSigned(number_view("128"),
                               8u,
                               &limits,
                               &signed_value) == TLPS_STATUS_OVERFLOW);
    CHECK(Tlps_Number_ToUnsigned(number_view("255"),
                                 8u,
                                 &limits,
                                 &unsigned_value) == TLPS_STATUS_OK);
    CHECK(unsigned_value == 255u);
    CHECK(Tlps_Number_ToUnsigned(number_view("256"),
                                 8u,
                                 &limits,
                                 &unsigned_value) == TLPS_STATUS_OVERFLOW);
    return 0;
}

static int test_canonical_and_equality(void)
{
    Tlps_Bool equal = TLPS_FALSE;
    Tlps_Bool integral = TLPS_FALSE;

    CHECK(check_canonical("1_000e-2", "10") == 0);
    CHECK(check_canonical("1.2300", "1.23") == 0);
    CHECK(check_canonical("0.000001", "0.000001") == 0);
    CHECK(check_canonical("0.0000001", "1e-7") == 0);
    CHECK(check_canonical("100000000000000000000", "100000000000000000000") ==
          0);
    CHECK(check_canonical("1000000000000000000000", "1e21") == 0);
    CHECK(check_canonical("-0.0", "0") == 0);
    CHECK(Tlps_Number_Equal(number_view("-0"),
                            number_view("0.0"),
                            &equal) == TLPS_STATUS_OK);
    CHECK(equal == TLPS_TRUE);
    CHECK(Tlps_Number_Equal(number_view("1_000.50e-1"),
                            number_view("100.05"),
                            &equal) == TLPS_STATUS_OK);
    CHECK(equal == TLPS_TRUE);
    CHECK(Tlps_Number_IsIntegral(number_view("10.0"), &integral) ==
          TLPS_STATUS_OK);
    CHECK(integral == TLPS_TRUE);
    CHECK(Tlps_Number_IsIntegral(number_view("10.01"), &integral) ==
          TLPS_STATUS_OK);
    CHECK(integral == TLPS_FALSE);
    CHECK(Tlps_Number_IsIntegral(number_view("1e1000001"), &integral) ==
          TLPS_STATUS_OK);
    CHECK(integral == TLPS_TRUE);
    CHECK(Tlps_Number_Canonical(number_view("1/2"),
                                Tlps_Allocator_Default(),
                                &(Tlps_OwnedBuffer){NULL, 0u}) ==
          TLPS_STATUS_INVALID_INPUT);
    return 0;
}

static int test_float_conversion_and_limits(void)
{
    Tlps_Limits limits;
    double double_value;
    float float_value;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Number_ToFloat64(number_view("3.5"),
                                &limits,
                                &double_value) == TLPS_STATUS_OK);
    CHECK(double_value == 3.5);
    CHECK(Tlps_Number_ToFloat32(number_view("3.5"),
                                &limits,
                                &float_value) == TLPS_STATUS_OK);
    CHECK(float_value == 3.5f);
    CHECK(Tlps_Number_ToFloat64(number_view("-0"),
                                &limits,
                                &double_value) == TLPS_STATUS_OK);
    CHECK(signbit(double_value) != 0);
    CHECK(Tlps_Number_ToFloat64(number_view("1e400"),
                                &limits,
                                &double_value) == TLPS_STATUS_OVERFLOW);
    CHECK(Tlps_Number_ToFloat64(number_view("1e+"),
                                &limits,
                                &double_value) == TLPS_STATUS_INVALID_INPUT);
    limits.max_number_exponent = 2;
    CHECK(Tlps_Number_ToFloat64(number_view("1e3"),
                                &limits,
                                &double_value) == TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(Tlps_Number_CanonicalWithLimits(number_view("1e3"),
                                          &limits,
                                          Tlps_Allocator_Default(),
                                          &(Tlps_OwnedBuffer){NULL, 0u}) ==
          TLPS_STATUS_LIMIT_EXCEEDED);
    return 0;
}

int main(void)
{
    CHECK(test_lexical_validation() == 0);
    CHECK(test_exact_integer_conversion() == 0);
    CHECK(test_canonical_and_equality() == 0);
    CHECK(test_float_conversion_and_limits() == 0);
    return 0;
}
