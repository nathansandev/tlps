#include "internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const Tlps_Limits default_limits = {
    .struct_size = (uint32_t)sizeof(Tlps_Limits),
    .reserved = 0u,
    .max_input_bytes = UINT64_C(10) << 20,
    .max_output_bytes = UINT64_C(10) << 20,
    .max_tokens = UINT64_C(2000000),
    .max_depth = UINT64_C(128),
    .max_type_depth = UINT64_C(128),
    .max_type_nodes = UINT64_C(100000),
    .max_declarations = UINT64_C(10000),
    .max_identifier_bytes = UINT64_C(1) << 20,
    .max_struct_fields = UINT64_C(1024),
    .max_map_entries = UINT64_C(100000),
    .max_array_entries = UINT64_C(100000),
    .max_string_bytes = UINT64_C(1) << 20,
    .max_key_bytes = UINT64_C(10) << 20,
    .max_value_nodes = UINT64_C(1000000),
    .max_enum_members = UINT64_C(10000),
    .max_union_branches = UINT64_C(1024),
    .max_total_struct_fields = UINT64_C(100000),
    .max_total_enum_members = UINT64_C(100000),
    .max_total_union_branches = UINT64_C(100000),
    .max_total_array_entries = UINT64_C(1000000),
    .max_total_map_entries = UINT64_C(1000000),
    .max_const_reference_work = UINT64_C(1000000),
    .max_reference_work = UINT64_C(1000000),
    .max_validation_work = UINT64_C(10000000),
    .max_union_work = UINT64_C(10000000),
    .max_diagnostics = UINT64_C(128),
    .max_diagnostic_records = UINT64_C(128),
    .max_related_spans = UINT64_C(256),
    .max_conversion_nodes = UINT64_C(1000000),
    .max_number_digits = UINT64_C(1000000),
    .max_number_exponent = INT64_C(1000000)};

static uint64_t normalized_unsigned(uint64_t value, uint64_t fallback)
{
    return value == 0u ? fallback : value;
}

static int64_t normalized_exponent(int64_t value, int64_t fallback)
{
    return value <= 0 ? fallback : value;
}

static size_t supplied_size(uint32_t struct_size, size_t complete_size)
{
    size_t value = struct_size == 0u ? complete_size : (size_t)struct_size;

    return value < complete_size ? value : complete_size;
}

Tlps_Status tlps_limits_normalize(const Tlps_Limits *input,
                                  Tlps_Limits *out_limits)
{
    Tlps_Limits input_copy;
    const Tlps_Limits *source = input;
    size_t copy_size;

    if (out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (input == out_limits && input != NULL)
    {
        input_copy = *input;
        source = &input_copy;
    }
    *out_limits = default_limits;
    if (source != NULL)
    {
        copy_size = supplied_size(source->struct_size, sizeof(*out_limits));
        if (source->struct_size != 0u &&
            source->struct_size < sizeof(uint32_t) * 2u)
        {
            return TLPS_STATUS_INVALID_ARGUMENT;
        }
        memcpy(out_limits, source, copy_size);
    }
    out_limits->struct_size = (uint32_t)sizeof(*out_limits);
    out_limits->max_input_bytes = normalized_unsigned(
        out_limits->max_input_bytes, default_limits.max_input_bytes);
    out_limits->max_output_bytes = normalized_unsigned(
        out_limits->max_output_bytes, default_limits.max_output_bytes);
    out_limits->max_tokens =
        normalized_unsigned(out_limits->max_tokens, default_limits.max_tokens);
    out_limits->max_depth =
        normalized_unsigned(out_limits->max_depth, default_limits.max_depth);
    out_limits->max_type_depth = normalized_unsigned(
        out_limits->max_type_depth, default_limits.max_type_depth);
    out_limits->max_type_nodes = normalized_unsigned(
        out_limits->max_type_nodes, default_limits.max_type_nodes);
    out_limits->max_declarations = normalized_unsigned(
        out_limits->max_declarations, default_limits.max_declarations);
    out_limits->max_identifier_bytes = normalized_unsigned(
        out_limits->max_identifier_bytes, default_limits.max_identifier_bytes);
    out_limits->max_struct_fields = normalized_unsigned(
        out_limits->max_struct_fields, default_limits.max_struct_fields);
    out_limits->max_map_entries = normalized_unsigned(
        out_limits->max_map_entries, default_limits.max_map_entries);
    out_limits->max_array_entries = normalized_unsigned(
        out_limits->max_array_entries, default_limits.max_array_entries);
    out_limits->max_string_bytes = normalized_unsigned(
        out_limits->max_string_bytes, default_limits.max_string_bytes);
    out_limits->max_key_bytes =
        normalized_unsigned(out_limits->max_key_bytes, default_limits.max_key_bytes);
    out_limits->max_value_nodes = normalized_unsigned(
        out_limits->max_value_nodes, default_limits.max_value_nodes);
    out_limits->max_enum_members = normalized_unsigned(
        out_limits->max_enum_members, default_limits.max_enum_members);
    out_limits->max_union_branches = normalized_unsigned(
        out_limits->max_union_branches, default_limits.max_union_branches);
    out_limits->max_total_struct_fields = normalized_unsigned(
        out_limits->max_total_struct_fields,
        default_limits.max_total_struct_fields);
    out_limits->max_total_enum_members = normalized_unsigned(
        out_limits->max_total_enum_members,
        default_limits.max_total_enum_members);
    out_limits->max_total_union_branches = normalized_unsigned(
        out_limits->max_total_union_branches,
        default_limits.max_total_union_branches);
    out_limits->max_total_array_entries = normalized_unsigned(
        out_limits->max_total_array_entries,
        default_limits.max_total_array_entries);
    out_limits->max_total_map_entries = normalized_unsigned(
        out_limits->max_total_map_entries,
        default_limits.max_total_map_entries);
    if (out_limits->max_const_reference_work == 0u)
    {
        out_limits->max_const_reference_work =
            out_limits->max_reference_work == 0u
                ? default_limits.max_const_reference_work
                : out_limits->max_reference_work;
    }
    out_limits->max_reference_work = out_limits->max_const_reference_work;
    out_limits->max_validation_work = normalized_unsigned(
        out_limits->max_validation_work, default_limits.max_validation_work);
    out_limits->max_union_work =
        normalized_unsigned(out_limits->max_union_work, default_limits.max_union_work);
    if (out_limits->max_diagnostics == 0u)
    {
        out_limits->max_diagnostics =
            out_limits->max_diagnostic_records == 0u
                ? default_limits.max_diagnostics
                : out_limits->max_diagnostic_records;
    }
    out_limits->max_diagnostic_records = out_limits->max_diagnostics;
    out_limits->max_related_spans = normalized_unsigned(
        out_limits->max_related_spans, default_limits.max_related_spans);
    out_limits->max_conversion_nodes = normalized_unsigned(
        out_limits->max_conversion_nodes, default_limits.max_conversion_nodes);
    out_limits->max_number_digits = normalized_unsigned(
        out_limits->max_number_digits, default_limits.max_number_digits);
    out_limits->max_number_exponent = normalized_exponent(
        out_limits->max_number_exponent, default_limits.max_number_exponent);
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_limits_write(const Tlps_Limits *limits,
                             Tlps_Limits *out_limits)
{
    size_t copy_size;
    uint32_t requested_size;

    if (out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    requested_size = out_limits->struct_size;
    copy_size = supplied_size(requested_size, sizeof(*out_limits));
    memset(out_limits, 0, copy_size);
    if (requested_size != 0u && requested_size < sizeof(uint32_t) * 2u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memcpy(out_limits, limits, copy_size);
    out_limits->struct_size = (uint32_t)sizeof(*out_limits);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Limits_Init(Tlps_Limits *limits)
{
    if (limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *limits = default_limits;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_ContextOptions_Init(Tlps_ContextOptions *options)
{
    if (options == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = (uint32_t)sizeof(*options);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_ParseOptions_Init(Tlps_ParseOptions *options)
{
    if (options == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = (uint32_t)sizeof(*options);
    return TLPS_STATUS_OK;
}
