#ifndef TLPS_SYNTAX_PROBE_H
#define TLPS_SYNTAX_PROBE_H

#include <stddef.h>
#include <stdint.h>

#include "tlps/abi.h"

typedef struct Tlps_SyntaxProbeObservation
{
    uint32_t struct_size;
    Tlps_ByteView reconstructed;
    Tlps_SourceSpan source_span;
    size_t token_count;
    size_t trivia_bytes;
    size_t missing_token_count;
    size_t error_node_count;
    size_t recovery_steps;
    size_t unresolved_ast_origin_count;
    int32_t invalid_number_token_diagnostic_code;
    Tlps_Bool semantic_resolution_observed;
} Tlps_SyntaxProbeObservation;

Tlps_Status Tlps_SyntaxProbe_Run(Tlps_ByteView source,
                                 Tlps_SyntaxProbeObservation *out_observation);

#endif
