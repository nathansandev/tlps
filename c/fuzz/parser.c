#include "fuzz.h"

#include "tlps/allocator.h"
#include "tlps/document.h"
#include "tlps/encode.h"

#include <stdint.h>
#include <string.h>

Tlps_Status tlps_fuzz_parser_run(Tlps_ByteView input, Tlps_FuzzObservation *out_observation)
{
    Tlps_Allocator allocator = {0};
    Tlps_Limits limits = {0};
    Tlps_ContextOptions context_options = {0};
    Tlps_ParseOptions parse_options = {0};
    Tlps_EncodeOptions encode_options = {0};
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_Document *roundtrip_document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    Tlps_DiagnosticList *roundtrip_diagnostics = NULL;
    Tlps_EncodedBuffer *encoded = NULL;
    Tlps_ByteView encoded_view = {0};
    Tlps_Status status = TLPS_STATUS_INTERNAL_ERROR;
    Tlps_Status parse_status = TLPS_STATUS_INTERNAL_ERROR;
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
    if (status != TLPS_STATUS_OK)
    {
        out_observation->status = status;
        return status;
    }
    tlps_fuzz_observation_begin(out_observation, &limits, input.length);
    if (Tlps_Allocator_Init(&allocator) != TLPS_STATUS_OK ||
        Tlps_ContextOptions_Init(&context_options) != TLPS_STATUS_OK ||
        Tlps_ParseOptions_Init(&parse_options) != TLPS_STATUS_OK)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        return out_observation->status;
    }
    context_options.allocator = &allocator;
    context_options.limits = &limits;
    parse_options.limits = &limits;
    status = Tlps_Context_Create(&context_options, &context);
    if (status != TLPS_STATUS_OK)
    {
        out_observation->status = status;
        goto cleanup;
    }
    parse_status = Tlps_Document_ParseMemory(context,
                                              input,
                                              &parse_options,
                                              &document,
                                              &diagnostics);
    out_observation->parse_status = parse_status;
    out_observation->status = parse_status;
    if (tlps_fuzz_capture_diagnostics(diagnostics, out_observation) != TLPS_STATUS_OK)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    out_observation->document_published = document != NULL ? TLPS_TRUE : TLPS_FALSE;
    if ((parse_status == TLPS_STATUS_OK &&
         (document == NULL || out_observation->diagnostic_count != 0u)) ||
        (parse_status != TLPS_STATUS_OK && document != NULL))
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    if (parse_status != TLPS_STATUS_OK)
    {
        out_observation->classification = tlps_fuzz_classify(
            parse_status, out_observation->diagnostic_count);
        out_observation->expected_error =
            out_observation->classification == TLPS_FUZZ_EXPECTED_ERROR ? TLPS_TRUE
                                                                        : TLPS_FALSE;
        out_observation->budget_exceeded =
            out_observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED ? TLPS_TRUE
                                                                          : TLPS_FALSE;
        goto cleanup;
    }
    if (Tlps_EncodeOptions_Init(&encode_options) != TLPS_STATUS_OK)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    encode_options.max_output_bytes = limits.max_output_bytes;
    status = Tlps_Document_EncodeOwned(document, &encode_options, &encoded);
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
    if (encoded == NULL || Tlps_EncodedBuffer_Data(encoded, &encoded_view) != TLPS_STATUS_OK ||
        (encoded_view.length != 0u && encoded_view.data == NULL))
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    out_observation->output_length = encoded_view.length;
    out_observation->output_hash = tlps_fuzz_hash_bytes(encoded_view.data,
                                                        encoded_view.length);
    if ((uint64_t)encoded_view.length > limits.max_output_bytes)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    status = Tlps_Document_ParseMemory(context,
                                       encoded_view,
                                       &parse_options,
                                       &roundtrip_document,
                                       &roundtrip_diagnostics);
    if (status != TLPS_STATUS_OK || roundtrip_document == NULL)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    if (roundtrip_diagnostics != NULL)
    {
        size_t roundtrip_diagnostic_count = 0u;

        if (Tlps_DiagnosticList_Count(roundtrip_diagnostics,
                                      &roundtrip_diagnostic_count) != TLPS_STATUS_OK ||
            roundtrip_diagnostic_count != 0u)
        {
            out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
            out_observation->classification = TLPS_FUZZ_FAILURE;
            goto cleanup;
        }
    }
    out_observation->classification = TLPS_FUZZ_SUCCESS;

cleanup:
    if (encoded != NULL && Tlps_EncodedBuffer_Release(encoded) != TLPS_STATUS_OK)
    {
        cleanup_status = TLPS_STATUS_INTERNAL_ERROR;
    }
    if (roundtrip_diagnostics != NULL &&
        Tlps_DiagnosticList_Release(roundtrip_diagnostics) != TLPS_STATUS_OK)
    {
        cleanup_status = TLPS_STATUS_INTERNAL_ERROR;
    }
    if (roundtrip_document != NULL &&
        Tlps_Document_Release(roundtrip_document) != TLPS_STATUS_OK)
    {
        cleanup_status = TLPS_STATUS_INTERNAL_ERROR;
    }
    if (diagnostics != NULL && Tlps_DiagnosticList_Release(diagnostics) != TLPS_STATUS_OK)
    {
        cleanup_status = TLPS_STATUS_INTERNAL_ERROR;
    }
    if (document != NULL && Tlps_Document_Release(document) != TLPS_STATUS_OK)
    {
        cleanup_status = TLPS_STATUS_INTERNAL_ERROR;
    }
    if (context != NULL && Tlps_Context_Release(context) != TLPS_STATUS_OK)
    {
        cleanup_status = TLPS_STATUS_INTERNAL_ERROR;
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
