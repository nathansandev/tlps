#include "runner.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *copy_text(const char *text)
{
    size_t length;
    char *copy;

    if (text == NULL)
    {
        return NULL;
    }
    length = strlen(text);
    if (length == SIZE_MAX)
    {
        return NULL;
    }
    copy = (char *)malloc(length + 1u);
    if (copy == NULL)
    {
        return NULL;
    }
    memcpy(copy, text, length + 1u);
    return copy;
}

static Tlps_Status read_file_with_limit(const char *path,
                                        size_t max_length,
                                        Tlps_FileContents *out_file)
{
    FILE *file;
    long end;
    size_t length;
    char *data;

    if (path == NULL || out_file == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_file->data = NULL;
    out_file->length = 0u;
    file = fopen(path, "rb");
    if (file == NULL)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    if (fseek(file, 0L, SEEK_END) != 0)
    {
        (void)fclose(file);
        return TLPS_STATUS_INVALID_INPUT;
    }
    end = ftell(file);
    if (end < 0L)
    {
        (void)fclose(file);
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (fseek(file, 0L, SEEK_SET) != 0)
    {
        (void)fclose(file);
        return TLPS_STATUS_INVALID_INPUT;
    }
    length = (size_t)end;
    if (length == SIZE_MAX)
    {
        (void)fclose(file);
        return TLPS_STATUS_OVERFLOW;
    }
    if (length > max_length)
    {
        out_file->length = length;
        (void)fclose(file);
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    data = (char *)malloc(length + 1u);
    if (data == NULL)
    {
        (void)fclose(file);
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (length != 0u && fread(data, 1u, length, file) != length)
    {
        free(data);
        (void)fclose(file);
        return TLPS_STATUS_INVALID_INPUT;
    }
    data[length] = '\0';
    if (fclose(file) != 0)
    {
        free(data);
        return TLPS_STATUS_INVALID_INPUT;
    }
    out_file->data = data;
    out_file->length = length;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_read_file(const char *path, Tlps_FileContents *out_file)
{
    return read_file_with_limit(path, SIZE_MAX - 1u, out_file);
}

Tlps_Status tlps_read_file_limited(const char *path,
                                   size_t max_length,
                                   Tlps_FileContents *out_file)
{
    return read_file_with_limit(path, max_length, out_file);
}

void tlps_release_file(Tlps_FileContents *file)
{
    if (file == NULL)
    {
        return;
    }
    free(file->data);
    file->data = NULL;
    file->length = 0u;
}

static Tlps_Bool has_suffix(const char *name, const char *suffix)
{
    size_t name_length;
    size_t suffix_length;

    if (name == NULL || suffix == NULL)
    {
        return TLPS_FALSE;
    }
    name_length = strlen(name);
    suffix_length = strlen(suffix);
    return name_length >= suffix_length &&
           memcmp(name + name_length - suffix_length, suffix, suffix_length) == 0
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static char *identity_for(const char *name, const char *suffix)
{
    size_t name_length;
    size_t suffix_length;
    size_t identity_length;
    char *identity;

    if (!has_suffix(name, suffix))
    {
        return NULL;
    }
    name_length = strlen(name);
    suffix_length = strlen(suffix);
    identity_length = name_length - suffix_length;
    if (identity_length == 0u)
    {
        return NULL;
    }
    identity = (char *)malloc(identity_length + 1u);
    if (identity == NULL)
    {
        return NULL;
    }
    memcpy(identity, name, identity_length);
    identity[identity_length] = '\0';
    return identity;
}

static char *join_path(const char *root, const char *name)
{
    size_t root_length;
    size_t name_length;
    size_t separator = 1u;
    char *path;

    if (root == NULL || name == NULL)
    {
        return NULL;
    }
    root_length = strlen(root);
    name_length = strlen(name);
    if (root_length != 0u && root[root_length - 1u] == '/')
    {
        separator = 0u;
    }
    if (root_length > SIZE_MAX - name_length - separator - 1u)
    {
        return NULL;
    }
    path = (char *)malloc(root_length + separator + name_length + 1u);
    if (path == NULL)
    {
        return NULL;
    }
    memcpy(path, root, root_length);
    if (separator != 0u)
    {
        path[root_length] = '/';
    }
    memcpy(path + root_length + separator, name, name_length + 1u);
    return path;
}

static void fixture_release(Tlps_Fixture *fixture)
{
    if (fixture == NULL)
    {
        return;
    }
    free(fixture->identity);
    free(fixture->input_path);
    free(fixture->values_path);
    free(fixture->error_path);
    free(fixture->output_path);
    free(fixture->limits_path);
    memset(fixture, 0, sizeof(*fixture));
}

void tlps_fixture_set_release(Tlps_FixtureSet *set)
{
    size_t index;

    if (set == NULL)
    {
        return;
    }
    for (index = 0u; index < set->count; ++index)
    {
        fixture_release(&set->items[index]);
    }
    free(set->items);
    free(set->root);
    memset(set, 0, sizeof(*set));
}

static Tlps_Fixture *find_fixture(Tlps_FixtureSet *set, const char *identity)
{
    size_t index;

    for (index = 0u; index < set->count; ++index)
    {
        if (strcmp(set->items[index].identity, identity) == 0)
        {
            return &set->items[index];
        }
    }
    return NULL;
}

static Tlps_Status add_fixture(Tlps_FixtureSet *set, const char *identity)
{
    Tlps_Fixture *replacement;
    size_t new_count;

    if (find_fixture(set, identity) != NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (set->count == SIZE_MAX)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    new_count = set->count + 1u;
    replacement = (Tlps_Fixture *)realloc(set->items,
                                          new_count * sizeof(*replacement));
    if (replacement == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    set->items = replacement;
    memset(&set->items[set->count], 0, sizeof(set->items[set->count]));
    set->items[set->count].identity = copy_text(identity);
    if (set->items[set->count].identity == NULL)
    {
        memset(&set->items[set->count], 0, sizeof(set->items[set->count]));
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    set->count = new_count;
    return TLPS_STATUS_OK;
}

typedef enum FixtureSlot
{
    FIXTURE_INPUT,
    FIXTURE_VALUES,
    FIXTURE_ERROR,
    FIXTURE_OUTPUT,
    FIXTURE_LIMITS
} FixtureSlot;

static Tlps_Status attach_file(Tlps_FixtureSet *set,
                               const char *name,
                               const char *suffix,
                               FixtureSlot slot_kind)
{
    char *identity;
    Tlps_Fixture *fixture;
    char *path;
    char **slot;
    Tlps_Status status;

    identity = identity_for(name, suffix);
    if (identity == NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    fixture = find_fixture(set, identity);
    if (fixture == NULL)
    {
        status = add_fixture(set, identity);
        if (status != TLPS_STATUS_OK)
        {
            free(identity);
            return status;
        }
        fixture = find_fixture(set, identity);
    }
    free(identity);
    if (fixture == NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    switch (slot_kind)
    {
    case FIXTURE_INPUT:
        slot = &fixture->input_path;
        break;
    case FIXTURE_VALUES:
        slot = &fixture->values_path;
        break;
    case FIXTURE_ERROR:
        slot = &fixture->error_path;
        break;
    case FIXTURE_OUTPUT:
        slot = &fixture->output_path;
        break;
    case FIXTURE_LIMITS:
        slot = &fixture->limits_path;
        break;
    default:
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (*slot != NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    path = join_path(set->root, name);
    if (path == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    *slot = path;
    return TLPS_STATUS_OK;
}

static int fixture_compare(const void *left, const void *right)
{
    const Tlps_Fixture *left_fixture = (const Tlps_Fixture *)left;
    const Tlps_Fixture *right_fixture = (const Tlps_Fixture *)right;

    return strcmp(left_fixture->identity, right_fixture->identity);
}

Tlps_Status tlps_fixture_validate_records(const Tlps_Fixture *items,
                                          size_t count)
{
    size_t left;
    size_t right;

    if (count != 0u && items == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    for (left = 0u; left < count; ++left)
    {
        if (items[left].identity == NULL || items[left].identity[0] == '\0')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        for (right = left + 1u; right < count; ++right)
        {
            if (items[right].identity == NULL ||
                strcmp(items[left].identity, items[right].identity) == 0)
            {
                return TLPS_STATUS_INVALID_INPUT;
            }
        }
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status validate_fixture(const Tlps_Fixture *fixture,
                                    Tlps_SpecCategory category)
{
    Tlps_Status status;

    if (fixture == NULL || fixture->input_path == NULL)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (category != TLPS_FUZZ_MARSHAL &&
        !has_suffix(fixture->input_path, ".tlps"))
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    switch (category)
    {
    case TLPS_SPEC_VALID:
        if (fixture->values_path == NULL || fixture->error_path != NULL ||
            fixture->output_path != NULL || fixture->limits_path != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        return tlps_validate_values_companion(fixture->values_path);
    case TLPS_SPEC_INVALID:
        if (fixture->error_path == NULL || fixture->values_path != NULL ||
            fixture->output_path != NULL || fixture->limits_path != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        {
            Tlps_ExpectedError error = {0};

            status = tlps_load_expected_error(fixture->error_path, &error);
            tlps_expected_error_release(&error);
            return status;
        }
    case TLPS_SPEC_CANONICAL:
        if (fixture->values_path == NULL || fixture->output_path == NULL ||
            fixture->error_path != NULL || fixture->limits_path != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        status = tlps_validate_values_companion(fixture->values_path);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        return tlps_validate_output_companion(fixture->output_path);
    case TLPS_SPEC_LIMITS:
        if (fixture->limits_path == NULL ||
            (fixture->values_path == NULL) == (fixture->error_path == NULL) ||
            fixture->output_path != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        status = tlps_load_limits(fixture->limits_path, &(Tlps_Limits){0});
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        if (fixture->values_path != NULL)
        {
            return tlps_validate_values_companion(fixture->values_path);
        }
        {
            Tlps_ExpectedError error = {0};

            status = tlps_load_expected_error(fixture->error_path, &error);
            tlps_expected_error_release(&error);
            return status;
        }
    case TLPS_FUZZ_LEXER:
    case TLPS_FUZZ_PARSER:
        if (fixture->values_path != NULL || fixture->error_path != NULL ||
            fixture->output_path != NULL || fixture->limits_path != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (!has_suffix(fixture->input_path, ".tlps"))
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        return TLPS_STATUS_OK;
    case TLPS_FUZZ_MARSHAL:
        if (fixture->input_path == NULL || fixture->values_path != NULL ||
            fixture->error_path != NULL || fixture->output_path != NULL ||
            fixture->limits_path != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (!has_suffix(fixture->input_path, ".number"))
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        return TLPS_STATUS_OK;
    case TLPS_SPEC_CATEGORY_COUNT:
        break;
    }
    return TLPS_STATUS_INVALID_ARGUMENT;
}

Tlps_Status tlps_discover_fixtures(const char *root,
                                   Tlps_SpecCategory category,
                                   Tlps_FixtureSet *out_set)
{
    DIR *directory;
    struct dirent *entry;
    struct stat root_stat;
    Tlps_FixtureSet set = {0};
    Tlps_Status status = TLPS_STATUS_OK;

    if (root == NULL || out_set == NULL || (int)category < 0 ||
        category >= TLPS_SPEC_CATEGORY_COUNT)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_set, 0, sizeof(*out_set));
    if (stat(root, &root_stat) != 0 || !S_ISDIR(root_stat.st_mode))
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    set.category = category;
    set.root = copy_text(root);
    if (set.root == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    directory = opendir(root);
    if (directory == NULL)
    {
        tlps_fixture_set_release(&set);
        return TLPS_STATUS_NOT_FOUND;
    }
    while ((entry = readdir(directory)) != NULL)
    {
        const char *name = entry->d_name;
        struct stat file_stat;
        char *path;
        Tlps_Bool recognized = TLPS_FALSE;

        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        {
            continue;
        }
        path = join_path(root, name);
        if (path == NULL)
        {
            status = TLPS_STATUS_OUT_OF_MEMORY;
            break;
        }
        if (stat(path, &file_stat) != 0 || !S_ISREG(file_stat.st_mode))
        {
            free(path);
            status = TLPS_STATUS_INVALID_INPUT;
            break;
        }
        free(path);
        if (has_suffix(name, ".tlps"))
        {
            status = attach_file(&set, name, ".tlps", FIXTURE_INPUT);
            recognized = TLPS_TRUE;
        }
        else if (has_suffix(name, ".expected.values"))
        {
            status = attach_file(&set, name, ".expected.values", FIXTURE_VALUES);
            recognized = TLPS_TRUE;
        }
        else if (has_suffix(name, ".expected.error"))
        {
            status = attach_file(&set, name, ".expected.error", FIXTURE_ERROR);
            recognized = TLPS_TRUE;
        }
        else if (has_suffix(name, ".expected.output"))
        {
            status = attach_file(&set, name, ".expected.output", FIXTURE_OUTPUT);
            recognized = TLPS_TRUE;
        }
        else if (has_suffix(name, ".limits"))
        {
            status = attach_file(&set, name, ".limits", FIXTURE_LIMITS);
            recognized = TLPS_TRUE;
        }
        else if (has_suffix(name, ".number"))
        {
            status = attach_file(&set, name, ".number", FIXTURE_INPUT);
            recognized = TLPS_TRUE;
        }
        if (recognized == TLPS_FALSE)
        {
            (void)fprintf(stderr,
                          "fixture discovery: unsupported file '%s/%s'\n",
                          root,
                          name);
            status = TLPS_STATUS_UNSUPPORTED;
        }
        if (status != TLPS_STATUS_OK)
        {
            break;
        }
    }
    (void)closedir(directory);
    if (status == TLPS_STATUS_OK && set.count == 0u)
    {
        status = TLPS_STATUS_INVALID_INPUT;
    }
    if (status == TLPS_STATUS_OK)
    {
        status = tlps_fixture_validate_records(set.items, set.count);
    }
    if (status == TLPS_STATUS_OK)
    {
        qsort(set.items, set.count, sizeof(*set.items), fixture_compare);
        for (size_t index = 0u; index < set.count; ++index)
        {
            status = validate_fixture(&set.items[index], category);
            if (status != TLPS_STATUS_OK)
            {
                const Tlps_Fixture *fixture = &set.items[index];

                (void)fprintf(stderr,
                              "fixture validation failed: case '%s' (status %d), input '%s'",
                              fixture->identity,
                              (int)status,
                              fixture->input_path == NULL ? "<missing>"
                                                         : fixture->input_path);
                if (fixture->values_path != NULL)
                {
                    (void)fprintf(stderr, ", values '%s'", fixture->values_path);
                }
                if (fixture->error_path != NULL)
                {
                    (void)fprintf(stderr, ", error '%s'", fixture->error_path);
                }
                if (fixture->output_path != NULL)
                {
                    (void)fprintf(stderr, ", output '%s'", fixture->output_path);
                }
                if (fixture->limits_path != NULL)
                {
                    (void)fprintf(stderr, ", limits '%s'", fixture->limits_path);
                }
                (void)fputc('\n', stderr);
                break;
            }
        }
    }
    if (status != TLPS_STATUS_OK)
    {
        tlps_fixture_set_release(&set);
        return status;
    }
    *out_set = set;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_fixture_set_report(const Tlps_FixtureSet *set, FILE *output)
{
    size_t index;

    if (set == NULL || output == NULL || set->root == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (fprintf(output, "fixture root: %s\n", set->root) < 0)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    for (index = 0u; index < set->count; ++index)
    {
        const Tlps_Fixture *fixture = &set->items[index];

        if (fprintf(output, "fixture input: %s\n", fixture->input_path) < 0)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (fixture->values_path != NULL &&
            fprintf(output, "fixture companion: %s\n", fixture->values_path) < 0)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (fixture->error_path != NULL &&
            fprintf(output, "fixture companion: %s\n", fixture->error_path) < 0)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (fixture->output_path != NULL &&
            fprintf(output, "fixture companion: %s\n", fixture->output_path) < 0)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (fixture->limits_path != NULL &&
            fprintf(output, "fixture companion: %s\n", fixture->limits_path) < 0)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
    }
    return TLPS_STATUS_OK;
}

static const char *fuzz_input_suffix(Tlps_SpecCategory category)
{
    switch (category)
    {
    case TLPS_FUZZ_LEXER:
    case TLPS_FUZZ_PARSER:
        return ".tlps";
    case TLPS_FUZZ_MARSHAL:
        return ".number";
    default:
        return NULL;
    }
}

static Tlps_Bool valid_fuzz_identity(const char *identity)
{
    size_t index;

    if (identity == NULL || identity[0] == '\0' || strcmp(identity, ".") == 0 ||
        strcmp(identity, "..") == 0)
    {
        return TLPS_FALSE;
    }
    for (index = 0u; identity[index] != '\0'; ++index)
    {
        unsigned char value = (unsigned char)identity[index];

        if (!((value >= (unsigned char)'a' && value <= (unsigned char)'z') ||
              (value >= (unsigned char)'A' && value <= (unsigned char)'Z') ||
              (value >= (unsigned char)'0' && value <= (unsigned char)'9') ||
              value == (unsigned char)'_' || value == (unsigned char)'-'))
        {
            return TLPS_FALSE;
        }
    }
    return TLPS_TRUE;
}

Tlps_Status tlps_promote_fuzz_input(const char *source_path,
                                    const char *root,
                                    const char *identity,
                                    Tlps_SpecCategory category)
{
    const char *suffix = fuzz_input_suffix(category);
    Tlps_FileContents source = {0};
    struct stat destination_stat;
    char *filename = NULL;
    char *destination = NULL;
    FILE *file = NULL;
    size_t identity_length;
    size_t suffix_length;
    Tlps_Status status = TLPS_STATUS_OK;

    if (source_path == NULL || root == NULL || !valid_fuzz_identity(identity) ||
        suffix == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_read_file(source_path, &source) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    identity_length = strlen(identity);
    suffix_length = strlen(suffix);
    if (identity_length > SIZE_MAX - suffix_length - 1u)
    {
        status = TLPS_STATUS_OVERFLOW;
        goto cleanup;
    }
    filename = (char *)malloc(identity_length + suffix_length + 1u);
    if (filename == NULL)
    {
        status = TLPS_STATUS_OUT_OF_MEMORY;
        goto cleanup;
    }
    memcpy(filename, identity, identity_length);
    memcpy(filename + identity_length, suffix, suffix_length + 1u);
    destination = join_path(root, filename);
    if (destination == NULL)
    {
        status = TLPS_STATUS_OUT_OF_MEMORY;
        goto cleanup;
    }
    errno = 0;
    if (stat(destination, &destination_stat) == 0 || errno != ENOENT)
    {
        status = TLPS_STATUS_INVALID_INPUT;
        goto cleanup;
    }
    file = fopen(destination, "wb");
    if (file == NULL)
    {
        status = TLPS_STATUS_INVALID_INPUT;
        goto cleanup;
    }
    if (source.length != 0u && fwrite(source.data, 1u, source.length, file) != source.length)
    {
        status = TLPS_STATUS_INVALID_INPUT;
    }
    if (fclose(file) != 0)
    {
        file = NULL;
        status = TLPS_STATUS_INVALID_INPUT;
    }
    else
    {
        file = NULL;
    }
    if (status != TLPS_STATUS_OK)
    {
        (void)remove(destination);
    }

cleanup:
    if (file != NULL)
    {
        (void)fclose(file);
        if (destination != NULL)
        {
            (void)remove(destination);
        }
    }
    free(destination);
    free(filename);
    tlps_release_file(&source);
    return status;
}
