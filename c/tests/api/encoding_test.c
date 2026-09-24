#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/document.h"
#include "tlps/encode.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static char *read_file(const char *path, size_t *out_length)
{
    FILE *file;
    long size;
    char *data;

    file = fopen(path, "rb");
    if (file == NULL)
    {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0)
    {
        (void)fclose(file);
        return NULL;
    }
    size = ftell(file);
    if (size < 0)
    {
        (void)fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0)
    {
        (void)fclose(file);
        return NULL;
    }
    data = (char *)malloc((size_t)size + 1u);
    if (data == NULL)
    {
        (void)fclose(file);
        return NULL;
    }
    if (size != 0 && fread(data, 1u, (size_t)size, file) != (size_t)size)
    {
        free(data);
        (void)fclose(file);
        return NULL;
    }
    data[size] = '\0';
    (void)fclose(file);
    if (out_length != NULL)
    {
        *out_length = (size_t)size;
    }
    return data;
}

static const char *fixture_root(void)
{
    const char *env = getenv("TLPS_FIXTURE_ROOT");
    return env != NULL ? env : "../tests/fixtures/spec/canonical";
}

static char *join_path(const char *root, const char *name)
{
    size_t root_length = strlen(root);
    size_t name_length = strlen(name);
    char *path = (char *)malloc(root_length + name_length + 2u);

    if (path == NULL)
    {
        return NULL;
    }
    memcpy(path, root, root_length);
    path[root_length] = '/';
    memcpy(path + root_length + 1u, name, name_length + 1u);
    return path;
}

static int encode_matches(const char *input_name, const char *expected_name)
{
    const char *root = fixture_root();
    char *input_path = join_path(root, input_name);
    char *expected_path = join_path(root, expected_name);
    size_t input_length = 0u;
    size_t expected_length = 0u;
    char *input = NULL;
    char *expected = NULL;
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_Document *reparsed = NULL;
    size_t required = 0u;
    uint8_t *buffer = NULL;
    Tlps_EncodedBuffer *owned = NULL;
    Tlps_ByteView owned_view = {0};
    Tlps_Status status;
    int result = 1;

    if (input_path == NULL || expected_path == NULL)
    {
        goto cleanup;
    }
    input = read_file(input_path, &input_length);
    expected = read_file(expected_path, &expected_length);
    if (input == NULL || expected == NULL)
    {
        /* Fixture path may be relative to repo root. */
        free(input_path);
        free(expected_path);
        input_path = join_path("../../tests/fixtures/spec/canonical", input_name);
        expected_path =
            join_path("../../tests/fixtures/spec/canonical", expected_name);
        free(input);
        free(expected);
        input = read_file(input_path, &input_length);
        expected = read_file(expected_path, &expected_length);
        if (input == NULL || expected == NULL)
        {
            goto cleanup;
        }
    }
    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)input, input_length},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    status = Tlps_Document_EncodeCanonical(document,
                                           &encode_options,
                                           NULL,
                                           0u,
                                           &required);
    CHECK(status == TLPS_STATUS_OK);
    CHECK(required == expected_length);
    buffer = (uint8_t *)malloc(required + 1u);
    CHECK(buffer != NULL);
    buffer[required] = (uint8_t)0xA5;
    status = Tlps_Document_EncodeCanonical(document,
                                           &encode_options,
                                           buffer,
                                           required > 0u ? required - 1u : 0u,
                                           &required);
    if (expected_length != 0u)
    {
        CHECK(status == TLPS_STATUS_BUFFER_TOO_SMALL);
        CHECK(buffer[required] == (uint8_t)0xA5 || required == expected_length);
    }
    required = expected_length;
    CHECK(Tlps_Document_EncodeCanonical(document,
                                        &encode_options,
                                        buffer,
                                        required,
                                        &required) == TLPS_STATUS_OK);
    CHECK(required == expected_length);
    CHECK(memcmp(buffer, expected, expected_length) == 0);
    CHECK(Tlps_Document_EncodeOwned(document, &encode_options, &owned) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_EncodedBuffer_Data(owned, &owned_view) == TLPS_STATUS_OK);
    CHECK(owned_view.length == expected_length);
    CHECK(memcmp(owned_view.data, expected, expected_length) == 0);
    CHECK(Tlps_Document_ParseMemory(context,
                                    owned_view,
                                    &parse_options,
                                    &reparsed,
                                    NULL) == TLPS_STATUS_OK);
    {
        Tlps_EncodedBuffer *second = NULL;
        Tlps_ByteView second_view = {0};
        CHECK(Tlps_Document_EncodeOwned(reparsed, &encode_options, &second) ==
              TLPS_STATUS_OK);
        CHECK(Tlps_EncodedBuffer_Data(second, &second_view) == TLPS_STATUS_OK);
        CHECK(second_view.length == expected_length);
        CHECK(memcmp(second_view.data, expected, expected_length) == 0);
        CHECK(Tlps_EncodedBuffer_Release(second) == TLPS_STATUS_OK);
    }
    CHECK(Tlps_EncodedBuffer_Release(owned) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(reparsed) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    result = 0;

cleanup:
    free(buffer);
    free(input);
    free(expected);
    free(input_path);
    free(expected_path);
    return result;
}

static int test_roundtrip_bounds_and_value_encoding(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_Document *reparsed = NULL;
    Tlps_EncodedBuffer *owned = NULL;
    const Tlps_Value *alias = NULL;
    Tlps_ByteView owned_view = {0};
    size_t required = 0u;
    size_t second_required = 0u;
    uint8_t *buffer = NULL;
    uint8_t *second = NULL;
    Tlps_Status status;
    const char *source =
        "const z = {\"default\": \"reserved\", \"lib-a\": \"ok\", "
        "plain: 2,};\n"
        "const alias = z;\n"
        "default alias;\n";
    const char *expected =
        "const z = {\"default\": \"reserved\", \"lib-a\": \"ok\", "
        "plain: 2};\n"
        "const alias = z;\n"
        "default alias;\n";

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    context_options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    status = Tlps_Document_EncodeCanonical(document,
                                            &encode_options,
                                            NULL,
                                            0u,
                                            &required);
    CHECK(status == TLPS_STATUS_OK);
    CHECK(required == strlen(expected));
    buffer = (uint8_t *)malloc(required + 1u);
    second = (uint8_t *)malloc(required + 1u);
    CHECK(buffer != NULL && second != NULL);
    memset(buffer, 0xA5, required + 1u);
    status = Tlps_Document_EncodeCanonical(document,
                                            &encode_options,
                                            buffer,
                                            required == 0u ? 0u : required - 1u,
                                            &second_required);
    CHECK(status == TLPS_STATUS_BUFFER_TOO_SMALL);
    CHECK(second_required == required);
    for (size_t index = 0u; index <= required; ++index)
    {
        CHECK(buffer[index] == 0xA5);
    }
    CHECK(Tlps_Document_EncodeCanonical(document,
                                        &encode_options,
                                        buffer,
                                        required,
                                        &second_required) == TLPS_STATUS_OK);
    CHECK(second_required == required);
    CHECK(memcmp(buffer, expected, required) == 0);
    CHECK(Tlps_Document_EncodeCanonical(document,
                                        &encode_options,
                                        second,
                                        required,
                                        &second_required) == TLPS_STATUS_OK);
    CHECK(memcmp(buffer, second, required) == 0);
    CHECK(Tlps_Document_EncodeOwned(document, &encode_options, &owned) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_EncodedBuffer_Data(owned, &owned_view) == TLPS_STATUS_OK);
    CHECK(owned_view.length == required);
    CHECK(memcmp(owned_view.data, expected, required) == 0);
    CHECK(Tlps_Document_ParseMemory(context,
                                    owned_view,
                                    &parse_options,
                                    &reparsed,
                                    NULL) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_EncodeCanonical(reparsed,
                                        &encode_options,
                                        second,
                                        required,
                                        &second_required) == TLPS_STATUS_OK);
    CHECK(second_required == required);
    CHECK(memcmp(second, expected, required) == 0);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"alias", 5u},
                              &alias) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_EncodeCanonical(alias,
                                     &encode_options,
                                     NULL,
                                     0u,
                                     &second_required) == TLPS_STATUS_OK);
    CHECK(second_required == 1u);
    CHECK(Tlps_Value_EncodeCanonical(alias,
                                     &encode_options,
                                     second,
                                     1u,
                                     &second_required) == TLPS_STATUS_OK);
    CHECK(second[0] == (uint8_t)'z');
    CHECK(Tlps_EncodedBuffer_Release(owned) == TLPS_STATUS_OK);
    owned = NULL;
    encode_options.max_output_bytes = required == 0u ? 1u : required - 1u;
    CHECK(Tlps_Document_EncodeOwned(document, &encode_options, &owned) ==
          TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(owned == NULL);
    required = 0u;
    CHECK(Tlps_Document_EncodeCanonical(document,
                                        &encode_options,
                                        NULL,
                                        0u,
                                        &required) == TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(required == 0u);
    CHECK(Tlps_Document_Release(reparsed) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    free(buffer);
    free(second);
    return 0;
}

static int test_control_byte_canonical_escape(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    size_t required = 0u;
    const char *source =
        "const controls = \"\\x00\\b\\f\\n\\r\\t\\x1F\";\n"
        "const object = {\"control\\x01\": \"\\x01\"};\n";
    const char expected[] =
        "const controls = \"\\u0000\\b\\f\\n\\r\\t\\u001F\";\n"
        "const object = {\"control\\x01\": \"\\u0001\"};\n";
    uint8_t encoded[sizeof(expected)];

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    context_options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_EncodeCanonical(document,
                                        &encode_options,
                                        encoded,
                                        sizeof(encoded),
                                        &required) == TLPS_STATUS_OK);
    CHECK(required == sizeof(expected) - 1u);
    CHECK(memcmp(encoded, expected, required) == 0);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

int main(void)
{
    CHECK(encode_matches("basic.tlps", "basic.expected.output") == 0);
    CHECK(encode_matches("empty.tlps", "empty.expected.output") == 0);
    CHECK(encode_matches("references.tlps", "references.expected.output") == 0);
    CHECK(encode_matches("schema.tlps", "schema.expected.output") == 0);
    CHECK(encode_matches("schema-only.tlps", "schema-only.expected.output") == 0);
    CHECK(encode_matches("optional-presence.tlps",
                         "optional-presence.expected.output") == 0);
    CHECK(encode_matches("float-zero.tlps", "float-zero.expected.output") == 0);
    CHECK(encode_matches("object-union-discriminator.tlps",
                         "object-union-discriminator.expected.output") == 0);
    CHECK(encode_matches("numbers-and-keys.tlps",
                         "numbers-and-keys.expected.output") == 0);
    CHECK(test_roundtrip_bounds_and_value_encoding() == 0);
    CHECK(test_control_byte_canonical_escape() == 0);
    return 0;
}
