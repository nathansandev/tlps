#ifndef TLPS_SPEC_RUNNER_H
#define TLPS_SPEC_RUNNER_H

#include "tlps/document.h"

#include <stdio.h>

typedef enum Tlps_SpecCategory
{
    TLPS_SPEC_VALID = 0,
    TLPS_SPEC_INVALID,
    TLPS_SPEC_CANONICAL,
    TLPS_SPEC_LIMITS,
    TLPS_FUZZ_LEXER,
    TLPS_FUZZ_PARSER,
    TLPS_FUZZ_MARSHAL,
    TLPS_SPEC_CATEGORY_COUNT
} Tlps_SpecCategory;

typedef struct Tlps_FileContents
{
    char *data;
    size_t length;
} Tlps_FileContents;

typedef struct Tlps_Fixture
{
    char *identity;
    char *input_path;
    char *values_path;
    char *error_path;
    char *output_path;
    char *limits_path;
} Tlps_Fixture;

typedef struct Tlps_FixtureSet
{
    Tlps_SpecCategory category;
    char *root;
    Tlps_Fixture *items;
    size_t count;
} Tlps_FixtureSet;

typedef struct Tlps_ExpectedRelatedSpan
{
    uint64_t offset;
    uint64_t end_offset;
    uint32_t line;
    uint32_t end_line;
    uint32_t column;
    uint32_t end_column;
    char *label;
} Tlps_ExpectedRelatedSpan;

typedef struct Tlps_ExpectedError
{
    char *category;
    Tlps_Bool has_code;
    Tlps_DiagnosticCode code;
    Tlps_Bool has_phase;
    Tlps_DiagnosticPhase phase;
    Tlps_Bool has_offset;
    Tlps_Bool has_end_offset;
    Tlps_Bool has_line;
    Tlps_Bool has_end_line;
    Tlps_Bool has_column;
    Tlps_Bool has_end_column;
    uint64_t offset;
    uint64_t end_offset;
    uint32_t line;
    uint32_t end_line;
    uint32_t column;
    uint32_t end_column;
    char *path;
    char *cause;
    Tlps_Bool has_related;
    Tlps_ExpectedRelatedSpan *related;
    size_t related_count;
} Tlps_ExpectedError;

typedef enum Tlps_FuzzClassification
{
    TLPS_FUZZ_SUCCESS = 0,
    TLPS_FUZZ_EXPECTED_ERROR,
    TLPS_FUZZ_BUDGET_EXCEEDED,
    TLPS_FUZZ_FAILURE
} Tlps_FuzzClassification;

typedef struct Tlps_FuzzBudget
{
    uint64_t max_input_bytes;
    uint64_t max_output_bytes;
    uint64_t max_tokens;
    uint64_t max_depth;
    uint64_t max_type_depth;
    uint64_t max_type_nodes;
    uint64_t max_value_nodes;
    uint64_t max_reference_work;
    uint64_t max_validation_work;
    uint64_t max_union_work;
    uint64_t max_number_digits;
    int64_t max_number_exponent;
} Tlps_FuzzBudget;

typedef struct Tlps_FuzzObservation
{
    Tlps_Status status;
    Tlps_Status parse_status;
    Tlps_Status validation_status;
    Tlps_Status output_status;
    Tlps_Status conversion_status;
    Tlps_Status integral_status;
    Tlps_Status int64_status;
    Tlps_Status uint64_status;
    Tlps_Status float32_status;
    Tlps_Status float64_status;
    Tlps_DiagnosticCode diagnostic_code;
    Tlps_DiagnosticPhase diagnostic_phase;
    Tlps_FuzzClassification classification;
    Tlps_Bool budget_enforced;
    Tlps_Bool document_published;
    Tlps_Bool expected_error;
    Tlps_Bool budget_exceeded;
    size_t input_length;
    size_t token_count;
    size_t diagnostic_count;
    size_t output_length;
    uint64_t output_hash;
    Tlps_FuzzBudget budget;
} Tlps_FuzzObservation;

Tlps_Status tlps_read_file(const char *path, Tlps_FileContents *out_file);
Tlps_Status tlps_read_file_limited(const char *path,
                                   size_t max_length,
                                   Tlps_FileContents *out_file);
void tlps_release_file(Tlps_FileContents *file);

Tlps_Status tlps_discover_fixtures(const char *root,
                                   Tlps_SpecCategory category,
                                   Tlps_FixtureSet *out_set);
void tlps_fixture_set_release(Tlps_FixtureSet *set);
Tlps_Status tlps_fixture_set_report(const Tlps_FixtureSet *set, FILE *output);
Tlps_Status tlps_fixture_validate_records(const Tlps_Fixture *items,
                                          size_t count);

Tlps_Status tlps_load_expected_error(const char *path,
                                     Tlps_ExpectedError *out_error);
void tlps_expected_error_release(Tlps_ExpectedError *error);
Tlps_Status tlps_load_limits(const char *path, Tlps_Limits *out_limits);
Tlps_Status tlps_validate_values_companion(const char *path);
Tlps_Status tlps_validate_output_companion(const char *path);
Tlps_Status tlps_promote_fuzz_input(const char *source_path,
                                    const char *root,
                                    const char *identity,
                                    Tlps_SpecCategory category);

int tlps_spec_run_valid(const Tlps_FixtureSet *set);
int tlps_spec_run_invalid(const Tlps_FixtureSet *set);
int tlps_spec_run_canonical(const Tlps_FixtureSet *set);
int tlps_spec_run_limits(const Tlps_FixtureSet *set);
int tlps_spec_valid_case(const Tlps_Fixture *fixture);
int tlps_spec_invalid_case(const Tlps_Fixture *fixture);
int tlps_spec_canonical_case(const Tlps_Fixture *fixture);
int tlps_spec_limits_case(const Tlps_Fixture *fixture);
int tlps_spec_compare_values_file(const char *input_path, const char *expected_path);
int tlps_spec_compare_error_file(const char *input_path, const char *expected_path);
int tlps_spec_compare_limits_fixture(const Tlps_Fixture *fixture);
int tlps_spec_compare_canonical_fixture(const Tlps_Fixture *fixture);

#endif
