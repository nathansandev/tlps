#include "runner.h"

#include "fuzz.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef TLPS_FUZZ_LEXER_ROOT
#define TLPS_FUZZ_LEXER_ROOT "../tests/fixtures/fuzz/lexer"
#endif
#ifndef TLPS_FUZZ_PARSER_ROOT
#define TLPS_FUZZ_PARSER_ROOT "../tests/fixtures/fuzz/parser"
#endif
#ifndef TLPS_FUZZ_MARSHAL_ROOT
#define TLPS_FUZZ_MARSHAL_ROOT "../tests/fixtures/fuzz/marshal"
#endif

static int budgets_equal(const Tlps_FuzzBudget *left,
                         const Tlps_FuzzBudget *right)
{
    return left != NULL && right != NULL &&
           left->max_input_bytes == right->max_input_bytes &&
           left->max_output_bytes == right->max_output_bytes &&
           left->max_tokens == right->max_tokens &&
           left->max_depth == right->max_depth &&
           left->max_type_depth == right->max_type_depth &&
           left->max_type_nodes == right->max_type_nodes &&
           left->max_value_nodes == right->max_value_nodes &&
           left->max_reference_work == right->max_reference_work &&
           left->max_validation_work == right->max_validation_work &&
           left->max_union_work == right->max_union_work &&
           left->max_number_digits == right->max_number_digits &&
           left->max_number_exponent == right->max_number_exponent;
}

static int observations_equal(const Tlps_FuzzObservation *left,
                              const Tlps_FuzzObservation *right)
{
    return left != NULL && right != NULL && left->status == right->status &&
           left->parse_status == right->parse_status &&
           left->validation_status == right->validation_status &&
           left->output_status == right->output_status &&
           left->conversion_status == right->conversion_status &&
           left->integral_status == right->integral_status &&
           left->int64_status == right->int64_status &&
           left->uint64_status == right->uint64_status &&
           left->float32_status == right->float32_status &&
           left->float64_status == right->float64_status &&
           left->diagnostic_code == right->diagnostic_code &&
           left->diagnostic_phase == right->diagnostic_phase &&
           left->classification == right->classification &&
           left->budget_enforced == right->budget_enforced &&
           left->document_published == right->document_published &&
           left->expected_error == right->expected_error &&
           left->budget_exceeded == right->budget_exceeded &&
           left->input_length == right->input_length &&
           left->token_count == right->token_count &&
           left->diagnostic_count == right->diagnostic_count &&
           left->output_length == right->output_length &&
           left->output_hash == right->output_hash &&
           budgets_equal(&left->budget, &right->budget);
}

static int observation_is_acceptable(const Tlps_FuzzObservation *observation,
                                     Tlps_SpecCategory category)
{
    if (observation == NULL || observation->budget_enforced == TLPS_FALSE ||
        observation->budget.max_input_bytes == 0u ||
        observation->budget.max_output_bytes == 0u ||
        observation->budget.max_tokens == 0u ||
        observation->budget.max_depth == 0u ||
        observation->budget.max_type_depth == 0u ||
        observation->budget.max_type_nodes == 0u ||
        observation->budget.max_value_nodes == 0u ||
        observation->budget.max_reference_work == 0u ||
        observation->budget.max_validation_work == 0u ||
        observation->budget.max_union_work == 0u ||
        observation->budget.max_number_digits == 0u ||
        observation->budget.max_number_exponent <= 0 ||
        observation->classification == TLPS_FUZZ_FAILURE)
    {
        return 0;
    }
    if ((uint64_t)observation->input_length > observation->budget.max_input_bytes &&
        observation->status != TLPS_STATUS_LIMIT_EXCEEDED)
    {
        return 0;
    }
    if ((uint64_t)observation->token_count > observation->budget.max_tokens ||
        (uint64_t)observation->output_length > observation->budget.max_output_bytes)
    {
        return 0;
    }
    if (category == TLPS_FUZZ_PARSER && observation->parse_status != TLPS_STATUS_OK &&
        observation->classification == TLPS_FUZZ_EXPECTED_ERROR &&
        observation->diagnostic_count == 0u)
    {
        return 0;
    }
    if (category == TLPS_FUZZ_LEXER && observation->status != TLPS_STATUS_OK &&
        observation->status != TLPS_STATUS_LIMIT_EXCEEDED &&
        observation->diagnostic_count == 0u)
    {
        return 0;
    }
    if (category == TLPS_FUZZ_PARSER && observation->parse_status != TLPS_STATUS_OK &&
        observation->document_published == TLPS_TRUE)
    {
        return 0;
    }
    if (category == TLPS_FUZZ_PARSER && observation->parse_status == TLPS_STATUS_OK &&
        observation->document_published == TLPS_FALSE)
    {
        return 0;
    }
    if (observation->classification == TLPS_FUZZ_EXPECTED_ERROR &&
        observation->expected_error == TLPS_FALSE)
    {
        return 0;
    }
    if (observation->classification == TLPS_FUZZ_BUDGET_EXCEEDED &&
        (observation->budget_exceeded == TLPS_FALSE ||
         observation->status != TLPS_STATUS_LIMIT_EXCEEDED))
    {
        return 0;
    }
    if (observation->classification == TLPS_FUZZ_SUCCESS &&
        (observation->status != TLPS_STATUS_OK ||
         observation->expected_error == TLPS_TRUE ||
         observation->budget_exceeded == TLPS_TRUE))
    {
        return 0;
    }
    return 1;
}

static Tlps_Status run_observation(const Tlps_Fixture *fixture,
                                   Tlps_SpecCategory category,
                                   Tlps_FuzzObservation *out_observation)
{
    Tlps_FileContents input = {0};
    Tlps_Status status;

    if (fixture == NULL || out_observation == NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    status = tlps_read_file_limited(fixture->input_path,
                                    (size_t)TLPS_FUZZ_MAX_INPUT_BYTES,
                                    &input);
    if (status == TLPS_STATUS_LIMIT_EXCEEDED)
    {
        size_t input_length = input.length;

        tlps_release_file(&input);
        return tlps_fuzz_input_limit_observation(input_length, out_observation);
    }
    if (status != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (category == TLPS_FUZZ_MARSHAL)
    {
        status = tlps_fuzz_marshal_run((Tlps_TextView){input.data, input.length},
                                       out_observation);
    }
    else if (category == TLPS_FUZZ_LEXER)
    {
        status = tlps_fuzz_lexer_run(
            (Tlps_ByteView){(const uint8_t *)input.data, input.length},
            out_observation);
    }
    else
    {
        status = tlps_fuzz_parser_run(
            (Tlps_ByteView){(const uint8_t *)input.data, input.length},
            out_observation);
    }
    tlps_release_file(&input);
    return status;
}

static int replay_one(const Tlps_Fixture *fixture, Tlps_SpecCategory category)
{
    Tlps_FuzzObservation observations[TLPS_FUZZ_REPLAY_COUNT] = {{0}};
    Tlps_Status statuses[TLPS_FUZZ_REPLAY_COUNT] = {0};

    for (size_t index = 0u; index < TLPS_FUZZ_REPLAY_COUNT; ++index)
    {
        statuses[index] = run_observation(fixture, category, &observations[index]);
        if (statuses[index] != observations[index].status ||
            !observation_is_acceptable(&observations[index], category))
        {
            fprintf(stderr,
                    "fuzz replay classification: %s\n",
                    tlps_fuzz_classification_name(observations[index].classification));
            return 0;
        }
    }
    if (!observations_equal(&observations[0], &observations[1]))
    {
        fprintf(stderr,
                "fuzz replay classification changed: %s, %s\n",
                tlps_fuzz_classification_name(observations[0].classification),
                tlps_fuzz_classification_name(observations[1].classification));
        return 0;
    }
    return 1;
}

static const char *category_name(Tlps_SpecCategory category)
{
    switch (category)
    {
    case TLPS_FUZZ_LEXER:
        return "lexer";
    case TLPS_FUZZ_PARSER:
        return "parser";
    case TLPS_FUZZ_MARSHAL:
        return "marshal";
    default:
        return NULL;
    }
}

static const char *category_root(Tlps_SpecCategory category)
{
    switch (category)
    {
    case TLPS_FUZZ_LEXER:
        return TLPS_FUZZ_LEXER_ROOT;
    case TLPS_FUZZ_PARSER:
        return TLPS_FUZZ_PARSER_ROOT;
    case TLPS_FUZZ_MARSHAL:
        return TLPS_FUZZ_MARSHAL_ROOT;
    default:
        return NULL;
    }
}

static int parse_category(const char *text, Tlps_SpecCategory *out_category)
{
    if (text == NULL || out_category == NULL)
    {
        return 0;
    }
    if (strcmp(text, "lexer") == 0)
    {
        *out_category = TLPS_FUZZ_LEXER;
        return 1;
    }
    if (strcmp(text, "parser") == 0)
    {
        *out_category = TLPS_FUZZ_PARSER;
        return 1;
    }
    if (strcmp(text, "marshal") == 0)
    {
        *out_category = TLPS_FUZZ_MARSHAL;
        return 1;
    }
    return 0;
}

static int replay_set(const Tlps_FixtureSet *set, Tlps_SpecCategory category)
{
    size_t index;
    int result = 1;

    if (set == NULL || set->count == 0u ||
        tlps_fixture_set_report(set, stdout) != TLPS_STATUS_OK)
    {
        return 0;
    }
    for (index = 0u; index < set->count; ++index)
    {
        if (!replay_one(&set->items[index], category))
        {
            fprintf(stderr,
                    "fuzz fixture failed: %s (%s)\n",
                    set->items[index].identity,
                    category_name(category));
            fprintf(stderr,
                    "minimized input promotion: ./tlps_fuzz_replay_test --promote %s %s %s\n",
                    category_name(category),
                    set->items[index].input_path,
                    set->items[index].identity);
            result = 0;
        }
    }
    return result;
}

static int promote_input(const char *source_path,
                         const char *category_text,
                         const char *identity)
{
    Tlps_SpecCategory category;
    const char *root;

    if (!parse_category(category_text, &category))
    {
        return 0;
    }
    root = category_root(category);
    if (root == NULL ||
        tlps_promote_fuzz_input(source_path, root, identity, category) !=
            TLPS_STATUS_OK)
    {
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    Tlps_FixtureSet lexer = {0};
    Tlps_FixtureSet parser = {0};
    Tlps_FixtureSet marshal = {0};
    int result = 1;

    if (argc == 5 && strcmp(argv[1], "--promote") == 0)
    {
        return promote_input(argv[3], argv[2], argv[4]) ? 0 : 1;
    }
    if (argc != 1)
    {
        fprintf(stderr,
                "usage: %s [--promote lexer|parser|marshal SOURCE IDENTITY]\n",
                argv[0]);
        return 1;
    }
    if (tlps_discover_fixtures(TLPS_FUZZ_LEXER_ROOT, TLPS_FUZZ_LEXER, &lexer) !=
            TLPS_STATUS_OK ||
        tlps_discover_fixtures(TLPS_FUZZ_PARSER_ROOT, TLPS_FUZZ_PARSER, &parser) !=
            TLPS_STATUS_OK ||
        tlps_discover_fixtures(TLPS_FUZZ_MARSHAL_ROOT, TLPS_FUZZ_MARSHAL, &marshal) !=
            TLPS_STATUS_OK ||
        !replay_set(&lexer, TLPS_FUZZ_LEXER) ||
        !replay_set(&parser, TLPS_FUZZ_PARSER) ||
        !replay_set(&marshal, TLPS_FUZZ_MARSHAL))
    {
        goto cleanup;
    }
    result = 0;

cleanup:
    tlps_fixture_set_release(&lexer);
    tlps_fixture_set_release(&parser);
    tlps_fixture_set_release(&marshal);
    return result;
}
