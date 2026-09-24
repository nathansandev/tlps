#define _POSIX_C_SOURCE 200809L

#include "runner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static int make_directory(char *path, size_t capacity)
{
    const char pattern[] = "/tmp/tlps-spec-runner-XXXXXX";

    if (strlen(pattern) + 1u > capacity)
    {
        return 0;
    }
    memcpy(path, pattern, sizeof(pattern));
    return mkdtemp(path) != NULL;
}

static int write_text(const char *root, const char *name, const char *text)
{
    char path[512];
    FILE *file;
    size_t length;

    if (snprintf(path, sizeof(path), "%s/%s", root, name) < 0 ||
        strlen(root) + strlen(name) + 2u >= sizeof(path))
    {
        return 0;
    }
    file = fopen(path, "wb");
    if (file == NULL)
    {
        return 0;
    }
    length = strlen(text);
    if (length != 0u && fwrite(text, 1u, length, file) != length)
    {
        (void)fclose(file);
        return 0;
    }
    return fclose(file) == 0;
}

static void remove_file(const char *root, const char *name)
{
    char path[512];

    if (snprintf(path, sizeof(path), "%s/%s", root, name) >= 0)
    {
        (void)unlink(path);
    }
}

static int test_missing_and_empty_roots(void)
{
    char directory[64];
    Tlps_FixtureSet set = {0};

    CHECK(tlps_discover_fixtures("/tmp/tlps-spec-runner-does-not-exist",
                                 TLPS_SPEC_VALID,
                                 &set) != TLPS_STATUS_OK);
    CHECK(make_directory(directory, sizeof(directory)) != 0);
    CHECK(tlps_discover_fixtures(directory, TLPS_SPEC_VALID, &set) != TLPS_STATUS_OK);
    tlps_fixture_set_release(&set);
    CHECK(rmdir(directory) == 0);
    return 0;
}

static int test_missing_and_malformed_companions(void)
{
    char directory[64];
    Tlps_FixtureSet set = {0};

    CHECK(make_directory(directory, sizeof(directory)) != 0);
    CHECK(write_text(directory, "case.tlps", "const value = 1;\n") != 0);
    CHECK(tlps_discover_fixtures(directory, TLPS_SPEC_VALID, &set) != TLPS_STATUS_OK);
    tlps_fixture_set_release(&set);
    CHECK(write_text(directory, "case.expected.values", "not a record\n") != 0);
    CHECK(tlps_discover_fixtures(directory, TLPS_SPEC_VALID, &set) != TLPS_STATUS_OK);
    tlps_fixture_set_release(&set);
    remove_file(directory, "case.tlps");
    remove_file(directory, "case.expected.values");
    CHECK(rmdir(directory) == 0);
    return 0;
}

static int test_duplicate_and_unsupported_categories(void)
{
    Tlps_Fixture duplicates[2] = {
        {(char *)"same", NULL, NULL, NULL, NULL, NULL},
        {(char *)"same", NULL, NULL, NULL, NULL, NULL}};
    Tlps_FixtureSet set = {0};

    CHECK(tlps_fixture_validate_records(duplicates, 2u) != TLPS_STATUS_OK);
    CHECK(tlps_discover_fixtures("/tmp", TLPS_SPEC_CATEGORY_COUNT, &set) !=
          TLPS_STATUS_OK);
    CHECK(tlps_discover_fixtures("/tmp", (Tlps_SpecCategory)-1, &set) !=
          TLPS_STATUS_OK);
    return 0;
}

static int test_deterministic_order(void)
{
    char directory[64];
    Tlps_FixtureSet set = {0};

    CHECK(make_directory(directory, sizeof(directory)) != 0);
    CHECK(write_text(directory, "z.tlps", "const value = 1;\n") != 0);
    CHECK(write_text(directory,
                     "z.expected.values",
                     "document\t\t{}\n") != 0);
    CHECK(write_text(directory, "a.tlps", "const value = 1;\n") != 0);
    CHECK(write_text(directory,
                     "a.expected.values",
                     "document\t\t{}\n") != 0);
    CHECK(tlps_discover_fixtures(directory, TLPS_SPEC_VALID, &set) == TLPS_STATUS_OK);
    CHECK(set.count == 2u);
    CHECK(strcmp(set.items[0].identity, "a") == 0);
    CHECK(strcmp(set.items[1].identity, "z") == 0);
    tlps_fixture_set_release(&set);
    remove_file(directory, "z.tlps");
    remove_file(directory, "z.expected.values");
    remove_file(directory, "a.tlps");
    remove_file(directory, "a.expected.values");
    CHECK(rmdir(directory) == 0);
    return 0;
}

static int test_semantic_path_escaping(void)
{
    char directory[64];
    char input_path[128];
    char values_path[128];
    const char expected[] =
        "document\t\t{\"version\":\"v0.3.0\",\"root_kind\":\"object\","
        "\"constants\":[\"value\"],\"default\":null}\n"
        "declaration\t/declarations/0\t{\"index\":0,\"kind\":\"const\","
        "\"name\":\"value\",\"declared_type\":null,"
        "\"inferred_type\":\"map<number>\",\"dependencies\":[],"
        "\"value_path\":\"/values/value\"}\n"
        "value\t/values/value\t{\"category\":\"object\","
        "\"type\":\"map<number>\",\"keys\":[\"a~/b\"],\"mixed\":false}\n"
        "value\t/values/value/a~0~1b\t{\"category\":\"number\","
        "\"type\":\"number\",\"lexeme\":\"1\",\"canonical\":\"1\"}\n";

    CHECK(make_directory(directory, sizeof(directory)) != 0);
    CHECK(write_text(directory,
                     "path.tlps",
                     "const value = {\"a~/b\": 1};\n") != 0);
    CHECK(write_text(directory, "path.expected.values", expected) != 0);
    CHECK(snprintf(input_path,
                   sizeof(input_path),
                   "%s/%s",
                   directory,
                   "path.tlps") > 0);
    CHECK(snprintf(values_path,
                   sizeof(values_path),
                   "%s/%s",
                   directory,
                   "path.expected.values") > 0);
    CHECK(tlps_spec_compare_values_file(input_path, values_path) != 0);
    remove_file(directory, "path.tlps");
    remove_file(directory, "path.expected.values");
    CHECK(rmdir(directory) == 0);
    return 0;
}

static int test_unsupported_file(void)
{
    char directory[64];
    Tlps_FixtureSet set = {0};

    CHECK(make_directory(directory, sizeof(directory)) != 0);
    CHECK(write_text(directory, "case.unsupported", "data\n") != 0);
    CHECK(tlps_discover_fixtures(directory, TLPS_FUZZ_LEXER, &set) ==
          TLPS_STATUS_UNSUPPORTED);
    tlps_fixture_set_release(&set);
    remove_file(directory, "case.unsupported");
    CHECK(write_text(directory, "case.number", "1\n") != 0);
    CHECK(tlps_discover_fixtures(directory, TLPS_FUZZ_LEXER, &set) !=
          TLPS_STATUS_OK);
    tlps_fixture_set_release(&set);
    remove_file(directory, "case.number");
    CHECK(rmdir(directory) == 0);
    return 0;
}

static int test_fuzz_promotion(void)
{
    char source_directory[64];
    char destination_directory[64];
    char source_path[512];
    Tlps_FixtureSet set = {0};

    CHECK(make_directory(source_directory, sizeof(source_directory)) != 0);
    CHECK(make_directory(destination_directory, sizeof(destination_directory)) != 0);
    CHECK(write_text(source_directory, "minimized.input", "const value = 1;\n") != 0);
    CHECK(snprintf(source_path,
                   sizeof(source_path),
                   "%s/%s",
                   source_directory,
                   "minimized.input") > 0);
    CHECK(tlps_promote_fuzz_input(source_path,
                                  destination_directory,
                                  "promoted-case",
                                  TLPS_FUZZ_LEXER) == TLPS_STATUS_OK);
    CHECK(tlps_discover_fixtures(destination_directory,
                                 TLPS_FUZZ_LEXER,
                                 &set) == TLPS_STATUS_OK);
    CHECK(set.count == 1u);
    CHECK(strcmp(set.items[0].identity, "promoted-case") == 0);
    CHECK(tlps_promote_fuzz_input(source_path,
                                  destination_directory,
                                  "promoted-case",
                                  TLPS_FUZZ_LEXER) != TLPS_STATUS_OK);
    tlps_fixture_set_release(&set);
    remove_file(source_directory, "minimized.input");
    CHECK(rmdir(source_directory) == 0);
    remove_file(destination_directory, "promoted-case.tlps");
    CHECK(rmdir(destination_directory) == 0);
    return 0;
}

int main(void)
{
    CHECK(test_missing_and_empty_roots() == 0);
    CHECK(test_missing_and_malformed_companions() == 0);
    CHECK(test_duplicate_and_unsupported_categories() == 0);
    CHECK(test_deterministic_order() == 0);
    CHECK(test_semantic_path_escaping() == 0);
    CHECK(test_unsupported_file() == 0);
    CHECK(test_fuzz_promotion() == 0);
    return 0;
}
