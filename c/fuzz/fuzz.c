#include "fuzz.h"

#include <string.h>

Tlps_Status tlps_fuzz_limits_init(Tlps_Limits *out_limits)
{
    Tlps_Status status;

    if (out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = Tlps_Limits_Init(out_limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    out_limits->max_input_bytes = TLPS_FUZZ_MAX_INPUT_BYTES;
    out_limits->max_output_bytes = TLPS_FUZZ_MAX_OUTPUT_BYTES;
    out_limits->max_tokens = TLPS_FUZZ_MAX_TOKENS;
    out_limits->max_depth = TLPS_FUZZ_MAX_DEPTH;
    out_limits->max_type_depth = TLPS_FUZZ_MAX_TYPE_DEPTH;
    out_limits->max_type_nodes = TLPS_FUZZ_MAX_TYPE_NODES;
    out_limits->max_declarations = UINT64_C(64);
    out_limits->max_identifier_bytes = UINT64_C(1024);
    out_limits->max_struct_fields = UINT64_C(64);
    out_limits->max_map_entries = UINT64_C(64);
    out_limits->max_array_entries = UINT64_C(64);
    out_limits->max_string_bytes = UINT64_C(1024);
    out_limits->max_key_bytes = TLPS_FUZZ_MAX_INPUT_BYTES;
    out_limits->max_value_nodes = TLPS_FUZZ_MAX_VALUE_NODES;
    out_limits->max_enum_members = UINT64_C(64);
    out_limits->max_union_branches = UINT64_C(32);
    out_limits->max_total_struct_fields = UINT64_C(256);
    out_limits->max_total_enum_members = UINT64_C(256);
    out_limits->max_total_union_branches = UINT64_C(256);
    out_limits->max_total_array_entries = UINT64_C(256);
    out_limits->max_total_map_entries = UINT64_C(256);
    out_limits->max_const_reference_work = TLPS_FUZZ_MAX_REFERENCE_WORK;
    out_limits->max_reference_work = TLPS_FUZZ_MAX_REFERENCE_WORK;
    out_limits->max_validation_work = TLPS_FUZZ_MAX_VALIDATION_WORK;
    out_limits->max_union_work = TLPS_FUZZ_MAX_UNION_WORK;
    out_limits->max_diagnostics = UINT64_C(128);
    out_limits->max_diagnostic_records = UINT64_C(128);
    out_limits->max_related_spans = UINT64_C(256);
    out_limits->max_conversion_nodes = UINT64_C(256);
    out_limits->max_number_digits = TLPS_FUZZ_MAX_NUMBER_DIGITS;
    out_limits->max_number_exponent = TLPS_FUZZ_MAX_NUMBER_EXPONENT;
    return TLPS_STATUS_OK;
}

void tlps_fuzz_observation_begin(Tlps_FuzzObservation *observation,
                                 const Tlps_Limits *limits,
                                 size_t input_length)
{
    if (observation == NULL)
    {
        return;
    }
    memset(observation, 0, sizeof(*observation));
    observation->status = TLPS_STATUS_INTERNAL_ERROR;
    observation->parse_status = TLPS_STATUS_OK;
    observation->validation_status = TLPS_STATUS_OK;
    observation->output_status = TLPS_STATUS_OK;
    observation->conversion_status = TLPS_STATUS_OK;
    observation->integral_status = TLPS_STATUS_OK;
    observation->int64_status = TLPS_STATUS_OK;
    observation->uint64_status = TLPS_STATUS_OK;
    observation->float32_status = TLPS_STATUS_OK;
    observation->float64_status = TLPS_STATUS_OK;
    observation->classification = TLPS_FUZZ_FAILURE;
    observation->input_length = input_length;
    if (limits == NULL)
    {
        return;
    }
    observation->budget_enforced = TLPS_TRUE;
    observation->budget.max_input_bytes = limits->max_input_bytes;
    observation->budget.max_output_bytes = limits->max_output_bytes;
    observation->budget.max_tokens = limits->max_tokens;
    observation->budget.max_depth = limits->max_depth;
    observation->budget.max_type_depth = limits->max_type_depth;
    observation->budget.max_type_nodes = limits->max_type_nodes;
    observation->budget.max_value_nodes = limits->max_value_nodes;
    observation->budget.max_reference_work = limits->max_reference_work;
    observation->budget.max_validation_work = limits->max_validation_work;
    observation->budget.max_union_work = limits->max_union_work;
    observation->budget.max_number_digits = limits->max_number_digits;
    observation->budget.max_number_exponent = limits->max_number_exponent;
}

Tlps_Status tlps_fuzz_input_limit_observation(size_t input_length,
                                              Tlps_FuzzObservation *observation)
{
    Tlps_Limits limits = {0};
    Tlps_Status status;

    if (observation == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = tlps_fuzz_limits_init(&limits);
    if (status != TLPS_STATUS_OK)
    {
        memset(observation, 0, sizeof(*observation));
        observation->status = status;
        observation->classification = TLPS_FUZZ_FAILURE;
        return status;
    }
    tlps_fuzz_observation_begin(observation, &limits, input_length);
    observation->status = TLPS_STATUS_LIMIT_EXCEEDED;
    observation->parse_status = observation->status;
    observation->validation_status = observation->status;
    observation->classification = TLPS_FUZZ_BUDGET_EXCEEDED;
    observation->budget_exceeded = TLPS_TRUE;
    return observation->status;
}

uint64_t tlps_fuzz_hash_bytes(const uint8_t *data, size_t length)
{
    uint64_t hash = UINT64_C(1469598103934665603);

    if (data == NULL && length != 0u)
    {
        return 0u;
    }
    for (size_t index = 0u; index < length; ++index)
    {
        hash ^= (uint64_t)data[index];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

Tlps_Status tlps_fuzz_capture_diagnostics(const Tlps_DiagnosticList *diagnostics,
                                          Tlps_FuzzObservation *observation)
{
    Tlps_Status status;

    if (observation == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    observation->diagnostic_count = 0u;
    observation->diagnostic_code = 0;
    observation->diagnostic_phase = 0;
    if (diagnostics == NULL)
    {
        return TLPS_STATUS_OK;
    }
    status = Tlps_DiagnosticList_Count(diagnostics, &observation->diagnostic_count);
    if (status != TLPS_STATUS_OK || observation->diagnostic_count == 0u)
    {
        return status;
    }
    {
        const Tlps_Diagnostic *diagnostic = NULL;
        Tlps_DiagnosticInfo info = {0};

        status = Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        info.struct_size = (uint32_t)sizeof(info);
        status = Tlps_Diagnostic_GetInfo(diagnostic, &info);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        observation->diagnostic_code = info.code;
        observation->diagnostic_phase = info.phase;
    }
    return TLPS_STATUS_OK;
}

Tlps_Bool tlps_fuzz_status_is_expected(Tlps_Status status)
{
    switch (status)
    {
    case TLPS_STATUS_INVALID_INPUT:
    case TLPS_STATUS_PARSE_ERROR:
    case TLPS_STATUS_TYPE_MISMATCH:
    case TLPS_STATUS_OVERFLOW:
        return TLPS_TRUE;
    default:
        return TLPS_FALSE;
    }
}

Tlps_Bool tlps_fuzz_status_is_budget(Tlps_Status status)
{
    return status == TLPS_STATUS_LIMIT_EXCEEDED ? TLPS_TRUE : TLPS_FALSE;
}

Tlps_FuzzClassification tlps_fuzz_classify(Tlps_Status status,
                                            size_t diagnostic_count)
{
    if (tlps_fuzz_status_is_budget(status) == TLPS_TRUE)
    {
        return TLPS_FUZZ_BUDGET_EXCEEDED;
    }
    if (status == TLPS_STATUS_OK)
    {
        return diagnostic_count == 0u ? TLPS_FUZZ_SUCCESS
                                      : TLPS_FUZZ_EXPECTED_ERROR;
    }
    return tlps_fuzz_status_is_expected(status) == TLPS_TRUE
               ? TLPS_FUZZ_EXPECTED_ERROR
               : TLPS_FUZZ_FAILURE;
}

const char *tlps_fuzz_classification_name(Tlps_FuzzClassification classification)
{
    switch (classification)
    {
    case TLPS_FUZZ_SUCCESS:
        return "success";
    case TLPS_FUZZ_EXPECTED_ERROR:
        return "expected-error";
    case TLPS_FUZZ_BUDGET_EXCEEDED:
        return "budget-exceeded";
    case TLPS_FUZZ_FAILURE:
        return "failure";
    default:
        return "unknown";
    }
}
