#include "tlps_syntax_probe.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static int test_reconstruction_and_positions(void)
{
    const char source[] = "const value = 1;\r\n// comment\r\n";
    Tlps_SyntaxProbeObservation observation = {0};

    CHECK(Tlps_SyntaxProbe_Run(
              (Tlps_ByteView){(const uint8_t *)source, sizeof(source) - 1u},
              &observation) == TLPS_STATUS_OK);
    CHECK(observation.struct_size == sizeof(observation));
    CHECK(observation.reconstructed.length == sizeof(source) - 1u);
    CHECK(memcmp(observation.reconstructed.data,
                 source,
                 observation.reconstructed.length) == 0);
    CHECK(observation.source_span.start.byte_offset == 0u);
    CHECK(observation.source_span.start.line == 1u);
    CHECK(observation.source_span.end.byte_offset == sizeof(source) - 1u);
    CHECK(observation.source_span.end.line == 3u);
    CHECK(observation.token_count > 1u);
    CHECK(observation.trivia_bytes >= 4u);
    CHECK(observation.semantic_resolution_observed == TLPS_FALSE);
    return 0;
}

static int test_error_observation(void)
{
    const uint8_t source[] = {'@', 0xffu, 0u};
    Tlps_SyntaxProbeObservation observation = {0};

    CHECK(Tlps_SyntaxProbe_Run((Tlps_ByteView){source, sizeof(source)},
                               &observation) == TLPS_STATUS_OK);
    CHECK(observation.reconstructed.length == sizeof(source));
    CHECK(observation.error_node_count >= 3u);
    CHECK(observation.missing_token_count == 0u);
    CHECK(observation.recovery_steps == 0u);
    return 0;
}

int main(void)
{
    CHECK(test_reconstruction_and_positions() == 0);
    CHECK(test_error_observation() == 0);
    return 0;
}
