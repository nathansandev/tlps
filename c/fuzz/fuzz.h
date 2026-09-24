#ifndef TLPS_FUZZ_ENTRY_POINTS_H
#define TLPS_FUZZ_ENTRY_POINTS_H

#include "tlps/abi.h"

#include <stddef.h>

#include "runner.h"

#define TLPS_FUZZ_REPLAY_COUNT 2u

#define TLPS_FUZZ_MAX_INPUT_BYTES UINT64_C(4096)
#define TLPS_FUZZ_MAX_OUTPUT_BYTES UINT64_C(4096)
#define TLPS_FUZZ_MAX_TOKENS UINT64_C(4096)
#define TLPS_FUZZ_MAX_DEPTH UINT64_C(32)
#define TLPS_FUZZ_MAX_TYPE_DEPTH UINT64_C(32)
#define TLPS_FUZZ_MAX_TYPE_NODES UINT64_C(256)
#define TLPS_FUZZ_MAX_VALUE_NODES UINT64_C(256)
#define TLPS_FUZZ_MAX_REFERENCE_WORK UINT64_C(256)
#define TLPS_FUZZ_MAX_VALIDATION_WORK UINT64_C(4096)
#define TLPS_FUZZ_MAX_UNION_WORK UINT64_C(4096)
#define TLPS_FUZZ_MAX_NUMBER_DIGITS UINT64_C(4096)
#define TLPS_FUZZ_MAX_NUMBER_EXPONENT INT64_C(4096)

Tlps_Status tlps_fuzz_limits_init(Tlps_Limits *out_limits);
void tlps_fuzz_observation_begin(Tlps_FuzzObservation *observation,
                                 const Tlps_Limits *limits,
                                 size_t input_length);
Tlps_Status tlps_fuzz_input_limit_observation(size_t input_length,
                                              Tlps_FuzzObservation *observation);
uint64_t tlps_fuzz_hash_bytes(const uint8_t *data, size_t length);
Tlps_Status tlps_fuzz_capture_diagnostics(const Tlps_DiagnosticList *diagnostics,
                                          Tlps_FuzzObservation *observation);
Tlps_Bool tlps_fuzz_status_is_expected(Tlps_Status status);
Tlps_Bool tlps_fuzz_status_is_budget(Tlps_Status status);
Tlps_FuzzClassification tlps_fuzz_classify(Tlps_Status status,
                                            size_t diagnostic_count);
const char *tlps_fuzz_classification_name(Tlps_FuzzClassification classification);

Tlps_Status tlps_fuzz_lexer_run(Tlps_ByteView input, Tlps_FuzzObservation *out_observation);
Tlps_Status tlps_fuzz_parser_run(Tlps_ByteView input, Tlps_FuzzObservation *out_observation);
Tlps_Status tlps_fuzz_marshal_run(Tlps_TextView input, Tlps_FuzzObservation *out_observation);

#endif
