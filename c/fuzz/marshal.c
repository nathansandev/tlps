#include "fuzz.h"

#include "number.h"
#include "tlps/allocator.h"

#include <stdint.h>
#include <string.h>

static Tlps_Status first_conversion_status(const Tlps_FuzzObservation *observation)
{
    const Tlps_Status statuses[] = {observation->integral_status,
                                    observation->int64_status,
                                    observation->uint64_status,
                                    observation->float32_status,
                                    observation->float64_status};

    for (size_t index = 0u; index < sizeof(statuses) / sizeof(statuses[0]); ++index)
    {
        if (statuses[index] != TLPS_STATUS_OK)
        {
            return statuses[index];
        }
    }
    return TLPS_STATUS_OK;
}

static Tlps_Bool conversions_are_safe(const Tlps_FuzzObservation *observation)
{
    const Tlps_Status statuses[] = {observation->integral_status,
                                    observation->int64_status,
                                    observation->uint64_status,
                                    observation->float32_status,
                                    observation->float64_status};

    for (size_t index = 0u; index < sizeof(statuses) / sizeof(statuses[0]); ++index)
    {
        if (statuses[index] != TLPS_STATUS_OK &&
            tlps_fuzz_status_is_expected(statuses[index]) == TLPS_FALSE &&
            tlps_fuzz_status_is_budget(statuses[index]) == TLPS_FALSE)
        {
            return TLPS_FALSE;
        }
    }
    return TLPS_TRUE;
}

Tlps_Status tlps_fuzz_marshal_run(Tlps_TextView input, Tlps_FuzzObservation *out_observation)
{
    Tlps_Allocator allocator = {0};
    Tlps_Limits limits = {0};
    Tlps_OwnedBuffer canonical = {0};
    Tlps_Bool integral = TLPS_FALSE;
    int64_t signed_value = 0;
    uint64_t unsigned_value = 0u;
    float float32_value = 0.0f;
    double float64_value = 0.0;
    Tlps_Status status = TLPS_STATUS_INTERNAL_ERROR;
    Tlps_Status cleanup_status = TLPS_STATUS_OK;

    if (out_observation == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_observation, 0, sizeof(*out_observation));
    out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
    out_observation->classification = TLPS_FUZZ_FAILURE;
    if (input.length != 0u && input.data == NULL)
    {
        out_observation->status = TLPS_STATUS_INVALID_ARGUMENT;
        return out_observation->status;
    }
    status = tlps_fuzz_limits_init(&limits);
    if (status != TLPS_STATUS_OK || Tlps_Allocator_Init(&allocator) != TLPS_STATUS_OK)
    {
        out_observation->status = status == TLPS_STATUS_OK ? TLPS_STATUS_INTERNAL_ERROR
                                                           : status;
        return out_observation->status;
    }
    tlps_fuzz_observation_begin(out_observation, &limits, input.length);
    if ((uint64_t)input.length > limits.max_input_bytes)
    {
        out_observation->status = TLPS_STATUS_LIMIT_EXCEEDED;
        out_observation->validation_status = out_observation->status;
        out_observation->classification = TLPS_FUZZ_BUDGET_EXCEEDED;
        out_observation->budget_exceeded = TLPS_TRUE;
        goto cleanup;
    }
    status = Tlps_Number_Validate(input, &limits);
    out_observation->validation_status = status;
    out_observation->status = status;
    if (status != TLPS_STATUS_OK)
    {
        out_observation->classification = tlps_fuzz_classify(status, 0u);
        out_observation->expected_error =
            out_observation->classification == TLPS_FUZZ_EXPECTED_ERROR ? TLPS_TRUE
                                                                        : TLPS_FALSE;
        out_observation->budget_exceeded =
            out_observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED ? TLPS_TRUE
                                                                          : TLPS_FALSE;
        goto cleanup;
    }
    out_observation->integral_status =
        Tlps_Number_IsIntegralWithLimits(input, &limits, &integral);
    out_observation->int64_status = Tlps_Number_ToInt64(input,
                                                        &limits,
                                                        &signed_value);
    out_observation->uint64_status = Tlps_Number_ToUint64(input,
                                                          &limits,
                                                          &unsigned_value);
    out_observation->float32_status = Tlps_Number_ToFloat32(input,
                                                            &limits,
                                                            &float32_value);
    out_observation->float64_status = Tlps_Number_ToFloat64(input,
                                                             &limits,
                                                             &float64_value);
    out_observation->conversion_status = first_conversion_status(out_observation);
    if (conversions_are_safe(out_observation) == TLPS_FALSE)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    if ((uint64_t)input.length > limits.max_output_bytes)
    {
        out_observation->status = TLPS_STATUS_LIMIT_EXCEEDED;
        out_observation->output_status = out_observation->status;
        out_observation->classification = TLPS_FUZZ_BUDGET_EXCEEDED;
        out_observation->budget_exceeded = TLPS_TRUE;
        goto cleanup;
    }
    status = Tlps_Number_CanonicalWithLimits(input,
                                             &limits,
                                             &allocator,
                                             &canonical);
    out_observation->output_status = status;
    out_observation->status = status;
    if (status != TLPS_STATUS_OK)
    {
        out_observation->classification = status == TLPS_STATUS_LIMIT_EXCEEDED
                                              ? TLPS_FUZZ_BUDGET_EXCEEDED
                                              : TLPS_FUZZ_FAILURE;
        out_observation->budget_exceeded =
            out_observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED ? TLPS_TRUE
                                                                          : TLPS_FALSE;
        goto cleanup;
    }
    out_observation->output_length = canonical.length;
    out_observation->output_hash = tlps_fuzz_hash_bytes(canonical.data,
                                                        canonical.length);
    if ((uint64_t)canonical.length > limits.max_output_bytes)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    out_observation->classification = out_observation->conversion_status ==
                                              TLPS_STATUS_LIMIT_EXCEEDED
                                          ? TLPS_FUZZ_BUDGET_EXCEEDED
                                          : out_observation->conversion_status ==
                                                    TLPS_STATUS_OK
                                                ? TLPS_FUZZ_SUCCESS
                                                : TLPS_FUZZ_EXPECTED_ERROR;
    if (out_observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED)
    {
        out_observation->status = TLPS_STATUS_LIMIT_EXCEEDED;
    }
    out_observation->expected_error =
        out_observation->classification == TLPS_FUZZ_EXPECTED_ERROR ? TLPS_TRUE
                                                                    : TLPS_FALSE;
    out_observation->budget_exceeded =
        out_observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED ? TLPS_TRUE
                                                                      : TLPS_FALSE;

cleanup:
    if (canonical.data != NULL || canonical.length != 0u)
    {
        cleanup_status = Tlps_Allocator_ReleaseBuffer(&allocator, &canonical);
    }
    if (cleanup_status != TLPS_STATUS_OK)
    {
        out_observation->status = cleanup_status;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        out_observation->expected_error = TLPS_FALSE;
        out_observation->budget_exceeded = TLPS_FALSE;
    }
    return out_observation->status;
}
