#include "fuzz.h"

#include "lexer/lexer.h"

#include <stdint.h>
#include <string.h>

Tlps_Status tlps_fuzz_lexer_run(Tlps_ByteView input, Tlps_FuzzObservation *out_observation)
{
    Tlps_Limits limits = {0};
    Tlps_Lexer lexer = {0};
    const Tlps_TokenStream *tokens = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    Tlps_Status status = TLPS_STATUS_INTERNAL_ERROR;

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
    status = Tlps_Lexer_Init(&lexer, NULL, &limits, input);
    if (status == TLPS_STATUS_OK)
    {
        status = Tlps_Lexer_Scan(&lexer);
    }
    out_observation->status = status;
    out_observation->parse_status = status;
    tokens = Tlps_Lexer_Tokens(&lexer);
    if (tokens != NULL)
    {
        out_observation->token_count = tokens->count;
        if (Tlps_TokenStream_Diagnostics(tokens, &diagnostics) != TLPS_STATUS_OK)
        {
            out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
            out_observation->classification = TLPS_FUZZ_FAILURE;
            goto cleanup;
        }
    }
    if (tlps_fuzz_capture_diagnostics(diagnostics, out_observation) != TLPS_STATUS_OK)
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    if (((uint64_t)out_observation->input_length >
             out_observation->budget.max_input_bytes &&
         out_observation->status != TLPS_STATUS_LIMIT_EXCEEDED) ||
        ((uint64_t)out_observation->input_length <=
             out_observation->budget.max_input_bytes &&
         (uint64_t)out_observation->token_count >
             out_observation->budget.max_tokens))
    {
        out_observation->status = TLPS_STATUS_INTERNAL_ERROR;
        out_observation->classification = TLPS_FUZZ_FAILURE;
        goto cleanup;
    }
    out_observation->classification = tlps_fuzz_classify(
        out_observation->status, out_observation->diagnostic_count);
    out_observation->expected_error =
        out_observation->classification == TLPS_FUZZ_EXPECTED_ERROR ? TLPS_TRUE
                                                                    : TLPS_FALSE;
    out_observation->budget_exceeded =
        out_observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED ? TLPS_TRUE
                                                                      : TLPS_FALSE;

cleanup:
    Tlps_Lexer_Destroy(&lexer);
    return out_observation->status;
}
