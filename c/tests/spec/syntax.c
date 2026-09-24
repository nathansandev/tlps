#include "runner.h"

#include "tlps_syntax_probe.h"
#include "tlps/diagnostic.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef TLPS_FUZZ_PARSER_ROOT
#define TLPS_FUZZ_PARSER_ROOT "../tests/fixtures/fuzz/parser"
#endif

static int check_probe(const Tlps_FileContents *input,
                       Tlps_Bool require_error,
                       Tlps_Bool require_missing)
{
    Tlps_SyntaxProbeObservation observation = {0};

    if (input == NULL ||
        Tlps_SyntaxProbe_Run(
            (Tlps_ByteView){(const uint8_t *)input->data, input->length},
            &observation) != TLPS_STATUS_OK ||
        observation.reconstructed.length != input->length ||
        (input->length != 0u &&
         memcmp(observation.reconstructed.data, input->data, input->length) != 0) ||
        observation.source_span.start.byte_offset != 0u ||
        observation.source_span.end.byte_offset != input->length ||
        observation.source_span.start.line != 1u ||
        observation.semantic_resolution_observed != TLPS_FALSE)
    {
        return 0;
    }
    if (require_error == TLPS_TRUE && observation.error_node_count == 0u)
    {
        return 0;
    }
    if (require_missing == TLPS_TRUE && observation.missing_token_count == 0u &&
        observation.recovery_steps == 0u)
    {
        return 0;
    }
    return 1;
}

static int check_local_cases(void)
{
    static char error_source[] = "const = @;\n";
    static char missing_source[] = "struct Item { value: string\n";
    static const char *const invalid_number_sources[] = {
        "const value = .5;\n",
        "const value = +1;\n"};
    Tlps_FileContents error_input = {error_source, sizeof(error_source) - 1u};
    Tlps_FileContents missing_input = {missing_source, sizeof(missing_source) - 1u};

    if (!check_probe(&error_input, TLPS_TRUE, TLPS_FALSE) ||
        !check_probe(&missing_input, TLPS_FALSE, TLPS_TRUE))
    {
        return 0;
    }
    for (size_t index = 0u;
         index < sizeof(invalid_number_sources) / sizeof(invalid_number_sources[0]);
         ++index)
    {
        const char *source = invalid_number_sources[index];
        Tlps_SyntaxProbeObservation observation = {0};

        if (Tlps_SyntaxProbe_Run(
                (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
                &observation) != TLPS_STATUS_OK ||
            observation.error_node_count != 0u ||
            observation.missing_token_count != 0u ||
            observation.recovery_steps != 0u ||
            observation.invalid_number_token_diagnostic_code !=
                TLPS_DIAGNOSTIC_INVALID_NUMBER)
        {
            return 0;
        }
    }
    return 1;
}

int main(void)
{
    Tlps_FixtureSet parser = {0};
    size_t index;
    int result = 1;

    if (tlps_discover_fixtures(TLPS_FUZZ_PARSER_ROOT,
                               TLPS_FUZZ_PARSER,
                               &parser) != TLPS_STATUS_OK ||
        tlps_fixture_set_report(&parser, stdout) != TLPS_STATUS_OK ||
        !check_local_cases())
    {
        goto cleanup;
    }
    for (index = 0u; index < parser.count; ++index)
    {
        Tlps_FileContents input = {0};

        if (tlps_read_file(parser.items[index].input_path, &input) != TLPS_STATUS_OK ||
            !check_probe(&input, TLPS_FALSE, TLPS_FALSE))
        {
            tlps_release_file(&input);
            goto cleanup;
        }
        tlps_release_file(&input);
    }
    result = 0;

cleanup:
    tlps_fixture_set_release(&parser);
    return result;
}
