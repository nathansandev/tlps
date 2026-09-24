#include "runner.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static char *copy_range(const char *start, size_t length)
{
    char *copy;

    if (length == SIZE_MAX)
    {
        return NULL;
    }
    copy = (char *)malloc(length + 1u);
    if (copy == NULL)
    {
        return NULL;
    }
    if (length != 0u)
    {
        memcpy(copy, start, length);
    }
    copy[length] = '\0';
    return copy;
}

static const char *line_end(const char *cursor, const char *end)
{
    while (cursor < end && *cursor != '\n')
    {
        ++cursor;
    }
    return cursor;
}

static size_t line_length_without_cr(const char *start, const char *finish)
{
    if (finish > start && finish[-1] == '\r')
    {
        return (size_t)(finish - start - 1);
    }
    return (size_t)(finish - start);
}

static Tlps_Bool valid_record_name(const char *start, size_t length)
{
    static const char *const names[] = {
        "document", "schema", "field", "enum-member", "declaration", "value"};
    size_t index;

    for (index = 0u; index < sizeof(names) / sizeof(names[0]); ++index)
    {
        if (strlen(names[index]) == length && memcmp(start, names[index], length) == 0)
        {
            return TLPS_TRUE;
        }
    }
    return TLPS_FALSE;
}

typedef struct JsonCursor
{
    const char *cursor;
    const char *end;
} JsonCursor;

static void json_skip_space(JsonCursor *json)
{
    while (json->cursor < json->end &&
           (*json->cursor == ' ' || *json->cursor == '\t' ||
            *json->cursor == '\r' || *json->cursor == '\n'))
    {
        ++json->cursor;
    }
}

static Tlps_Bool json_hex_digit(char value)
{
    return ((value >= '0' && value <= '9') || (value >= 'a' && value <= 'f') ||
            (value >= 'A' && value <= 'F'))
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Status json_parse_string(JsonCursor *json)
{
    Tlps_Bool escaped = TLPS_FALSE;

    if (json->cursor >= json->end || *json->cursor != '"')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    ++json->cursor;
    while (json->cursor < json->end)
    {
        unsigned char byte = (unsigned char)*json->cursor;

        if (escaped == TLPS_TRUE)
        {
            if (byte == 'u')
            {
                if ((size_t)(json->end - json->cursor) < 5u ||
                    json_hex_digit(json->cursor[1]) == TLPS_FALSE ||
                    json_hex_digit(json->cursor[2]) == TLPS_FALSE ||
                    json_hex_digit(json->cursor[3]) == TLPS_FALSE ||
                    json_hex_digit(json->cursor[4]) == TLPS_FALSE)
                {
                    return TLPS_STATUS_INVALID_INPUT;
                }
                json->cursor += 5u;
                escaped = TLPS_FALSE;
                continue;
            }
            if (byte != '"' && byte != '\\' && byte != '/' && byte != 'b' &&
                byte != 'f' && byte != 'n' && byte != 'r' && byte != 't')
            {
                return TLPS_STATUS_INVALID_INPUT;
            }
            escaped = TLPS_FALSE;
        }
        else if (byte == '\\')
        {
            escaped = TLPS_TRUE;
        }
        else if (byte == '"')
        {
            ++json->cursor;
            return TLPS_STATUS_OK;
        }
        else if (byte < 0x20u)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        ++json->cursor;
    }
    return TLPS_STATUS_INVALID_INPUT;
}

static Tlps_Status json_parse_value(JsonCursor *json);

static Tlps_Status json_parse_object(JsonCursor *json)
{
    if (json->cursor >= json->end || *json->cursor != '{')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    ++json->cursor;
    json_skip_space(json);
    if (json->cursor < json->end && *json->cursor == '}')
    {
        ++json->cursor;
        return TLPS_STATUS_OK;
    }
    while (json->cursor < json->end)
    {
        if (json_parse_string(json) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        json_skip_space(json);
        if (json->cursor >= json->end || *json->cursor != ':')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        ++json->cursor;
        json_skip_space(json);
        if (json_parse_value(json) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        json_skip_space(json);
        if (json->cursor < json->end && *json->cursor == '}')
        {
            ++json->cursor;
            return TLPS_STATUS_OK;
        }
        if (json->cursor >= json->end || *json->cursor != ',')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        ++json->cursor;
        json_skip_space(json);
    }
    return TLPS_STATUS_INVALID_INPUT;
}

static Tlps_Status json_parse_array(JsonCursor *json)
{
    if (json->cursor >= json->end || *json->cursor != '[')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    ++json->cursor;
    json_skip_space(json);
    if (json->cursor < json->end && *json->cursor == ']')
    {
        ++json->cursor;
        return TLPS_STATUS_OK;
    }
    while (json->cursor < json->end)
    {
        if (json_parse_value(json) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        json_skip_space(json);
        if (json->cursor < json->end && *json->cursor == ']')
        {
            ++json->cursor;
            return TLPS_STATUS_OK;
        }
        if (json->cursor >= json->end || *json->cursor != ',')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        ++json->cursor;
        json_skip_space(json);
    }
    return TLPS_STATUS_INVALID_INPUT;
}

static Tlps_Status json_parse_number(JsonCursor *json)
{
    const char *start = json->cursor;

    if (json->cursor < json->end && *json->cursor == '-')
    {
        ++json->cursor;
    }
    if (json->cursor >= json->end || *json->cursor < '0' || *json->cursor > '9')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (*json->cursor == '0')
    {
        ++json->cursor;
        if (json->cursor < json->end && *json->cursor >= '0' && *json->cursor <= '9')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
    }
    else
    {
        while (json->cursor < json->end && *json->cursor >= '0' && *json->cursor <= '9')
        {
            ++json->cursor;
        }
    }
    if (json->cursor < json->end && *json->cursor == '.')
    {
        ++json->cursor;
        if (json->cursor >= json->end || *json->cursor < '0' || *json->cursor > '9')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        while (json->cursor < json->end && *json->cursor >= '0' && *json->cursor <= '9')
        {
            ++json->cursor;
        }
    }
    if (json->cursor < json->end && (*json->cursor == 'e' || *json->cursor == 'E'))
    {
        ++json->cursor;
        if (json->cursor < json->end && (*json->cursor == '+' || *json->cursor == '-'))
        {
            ++json->cursor;
        }
        if (json->cursor >= json->end || *json->cursor < '0' || *json->cursor > '9')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        while (json->cursor < json->end && *json->cursor >= '0' && *json->cursor <= '9')
        {
            ++json->cursor;
        }
    }
    return json->cursor != start ? TLPS_STATUS_OK : TLPS_STATUS_INVALID_INPUT;
}

static Tlps_Status json_parse_value(JsonCursor *json)
{
    static const char *const literals[] = {"true", "false", "null"};
    size_t index;

    json_skip_space(json);
    if (json->cursor >= json->end)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (*json->cursor == '"')
    {
        return json_parse_string(json);
    }
    if (*json->cursor == '{')
    {
        return json_parse_object(json);
    }
    if (*json->cursor == '[')
    {
        return json_parse_array(json);
    }
    for (index = 0u; index < sizeof(literals) / sizeof(literals[0]); ++index)
    {
        size_t length = strlen(literals[index]);

        if ((size_t)(json->end - json->cursor) >= length &&
            memcmp(json->cursor, literals[index], length) == 0)
        {
            json->cursor += length;
            return TLPS_STATUS_OK;
        }
    }
    return json_parse_number(json);
}

static Tlps_Status validate_json(const char *start, size_t length)
{
    JsonCursor json = {start, start + length};

    if (json_parse_value(&json) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    json_skip_space(&json);
    return json.cursor == json.end ? TLPS_STATUS_OK : TLPS_STATUS_INVALID_INPUT;
}

Tlps_Status tlps_validate_values_companion(const char *path)
{
    Tlps_FileContents file = {0};
    const char *cursor;
    const char *end;
    Tlps_Status status;

    status = tlps_read_file(path, &file);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (file.length == 0u)
    {
        tlps_release_file(&file);
        return TLPS_STATUS_INVALID_INPUT;
    }
    cursor = file.data;
    end = file.data + file.length;
    while (cursor < end)
    {
        const char *finish = line_end(cursor, end);
        size_t length = line_length_without_cr(cursor, finish);
        const char *first_tab = (const char *)memchr(cursor, '\t', length);
        const char *second_tab;
        const char *json;
        size_t json_length;

        if (length == 0u || first_tab == NULL ||
            valid_record_name(cursor, (size_t)(first_tab - cursor)) == TLPS_FALSE)
        {
            tlps_release_file(&file);
            return TLPS_STATUS_INVALID_INPUT;
        }
        second_tab = (const char *)memchr(first_tab + 1,
                                          '\t',
                                          (size_t)(cursor + length - first_tab - 1));
        if (second_tab == NULL ||
            (second_tab == first_tab + 1 &&
             (size_t)(first_tab - cursor) != strlen("document")))
        {
            tlps_release_file(&file);
            return TLPS_STATUS_INVALID_INPUT;
        }
        json = second_tab + 1;
        json_length = (size_t)(cursor + length - json);
        while (json_length != 0u && isspace((unsigned char)json[json_length - 1u]) != 0)
        {
            --json_length;
        }
        if (json_length < 2u || json[0] != '{' || json[json_length - 1u] != '}' ||
            validate_json(json, json_length) != TLPS_STATUS_OK)
        {
            tlps_release_file(&file);
            return TLPS_STATUS_INVALID_INPUT;
        }
        cursor = finish < end ? finish + 1 : end;
    }
    tlps_release_file(&file);
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_validate_output_companion(const char *path)
{
    Tlps_FileContents file = {0};
    Tlps_Status status = tlps_read_file(path, &file);

    tlps_release_file(&file);
    return status;
}

static Tlps_Status parse_unsigned(const char *text, uint64_t *out_value)
{
    char *end = NULL;
    unsigned long long value;

    if (text == NULL || out_value == NULL || text[0] == '\0' || text[0] == '-')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    errno = 0;
    value = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_value = (uint64_t)value;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_signed(const char *text, int64_t *out_value)
{
    char *end = NULL;
    long long value;

    if (text == NULL || out_value == NULL || text[0] == '\0')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    errno = 0;
    value = strtoll(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_value = (int64_t)value;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_code(const char *text, Tlps_DiagnosticCode *out_code)
{
    uint64_t value;

    if (text == NULL || strncmp(text, "TLPS", 4u) != 0 || text[4] == '\0' ||
        parse_unsigned(text + 4, &value) != TLPS_STATUS_OK || value > INT32_MAX)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_code = (Tlps_DiagnosticCode)value;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_phase(const char *text, Tlps_DiagnosticPhase *out_phase)
{
    if (text == NULL || out_phase == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (strcmp(text, "lexical") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_LEXICAL;
    }
    else if (strcmp(text, "syntax") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_SYNTAX;
    }
    else if (strcmp(text, "resolution") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_RESOLUTION;
    }
    else if (strcmp(text, "inference") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_INFERENCE;
    }
    else if (strcmp(text, "validation") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_VALIDATION;
    }
    else if (strcmp(text, "conversion") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_CONVERSION;
    }
    else if (strcmp(text, "encoding") == 0)
    {
        *out_phase = TLPS_DIAGNOSTIC_PHASE_ENCODING;
    }
    else
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    return TLPS_STATUS_OK;
}

static void skip_json_ws(const char **cursor, const char *end)
{
    while (*cursor < end)
    {
        char value = **cursor;

        if (value != ' ' && value != '\t' && value != '\n' && value != '\r')
        {
            break;
        }
        ++*cursor;
    }
}

static int take_json_char(const char **cursor, const char *end, char expected)
{
    skip_json_ws(cursor, end);
    if (*cursor >= end || **cursor != expected)
    {
        return 0;
    }
    ++*cursor;
    return 1;
}

static Tlps_Status parse_json_string(const char **cursor,
                                     const char *end,
                                     char **out_text)
{
    char *text;
    size_t capacity = 16u;
    size_t length = 0u;

    *out_text = NULL;
    if (!take_json_char(cursor, end, '"'))
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    text = (char *)malloc(capacity);
    if (text == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    while (*cursor < end && **cursor != '"')
    {
        char value = **cursor;

        ++*cursor;
        if (value == '\\')
        {
            if (*cursor >= end)
            {
                free(text);
                return TLPS_STATUS_INVALID_INPUT;
            }
            value = **cursor;
            ++*cursor;
            switch (value)
            {
            case '"':
            case '\\':
            case '/':
                break;
            case 'b':
                value = '\b';
                break;
            case 'f':
                value = '\f';
                break;
            case 'n':
                value = '\n';
                break;
            case 'r':
                value = '\r';
                break;
            case 't':
                value = '\t';
                break;
            default:
                free(text);
                return TLPS_STATUS_INVALID_INPUT;
            }
        }
        else if ((unsigned char)value < 0x20u)
        {
            free(text);
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (length + 1u >= capacity)
        {
            size_t next = capacity > SIZE_MAX / 2u ? 0u : capacity * 2u;
            char *replacement;

            if (next <= length + 1u)
            {
                free(text);
                return TLPS_STATUS_OVERFLOW;
            }
            replacement = (char *)realloc(text, next);
            if (replacement == NULL)
            {
                free(text);
                return TLPS_STATUS_OUT_OF_MEMORY;
            }
            text = replacement;
            capacity = next;
        }
        text[length] = value;
        ++length;
    }
    if (!take_json_char(cursor, end, '"'))
    {
        free(text);
        return TLPS_STATUS_INVALID_INPUT;
    }
    text[length] = '\0';
    *out_text = text;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_json_u64(const char **cursor, const char *end, uint64_t *out_value)
{
    uint64_t value = 0u;
    int digits = 0;

    skip_json_ws(cursor, end);
    if (*cursor >= end || **cursor < '0' || **cursor > '9')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (**cursor == '0')
    {
        ++*cursor;
        ++digits;
        if (*cursor < end && **cursor >= '0' && **cursor <= '9')
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        *out_value = 0u;
        return TLPS_STATUS_OK;
    }
    while (*cursor < end && **cursor >= '0' && **cursor <= '9')
    {
        uint64_t digit = (uint64_t)(**cursor - '0');

        if (value > (UINT64_MAX - digit) / 10u)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        value = value * 10u + digit;
        ++*cursor;
        ++digits;
    }
    if (digits == 0)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_value = value;
    return TLPS_STATUS_OK;
}

static void release_related(Tlps_ExpectedRelatedSpan *related, size_t count)
{
    size_t index;

    if (related == NULL)
    {
        return;
    }
    for (index = 0u; index < count; ++index)
    {
        free(related[index].label);
    }
    free(related);
}

static Tlps_Status append_related(Tlps_ExpectedRelatedSpan **items,
                                  size_t *count,
                                  Tlps_ExpectedRelatedSpan span)
{
    Tlps_ExpectedRelatedSpan *replacement;
    size_t next = *count + 1u;

    if (next > 256u || next < *count)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    replacement = (Tlps_ExpectedRelatedSpan *)realloc(
        *items, next * sizeof(*replacement));
    if (replacement == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    replacement[*count] = span;
    *items = replacement;
    *count = next;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_related_object(const char **cursor,
                                        const char *end,
                                        Tlps_ExpectedRelatedSpan *out_span)
{
    uint32_t seen = 0u;
    Tlps_ExpectedRelatedSpan span = {0};

    if (!take_json_char(cursor, end, '{'))
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    skip_json_ws(cursor, end);
    if (*cursor < end && **cursor == '}')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    while (*cursor < end && **cursor != '}')
    {
        char *key = NULL;
        uint64_t number = 0u;
        Tlps_Status status;

        status = parse_json_string(cursor, end, &key);
        if (status != TLPS_STATUS_OK)
        {
            free(span.label);
            return status;
        }
        if (!take_json_char(cursor, end, ':'))
        {
            free(key);
            free(span.label);
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (strcmp(key, "label") == 0)
        {
            free(key);
            if ((seen & 1u) != 0u)
            {
                free(span.label);
                return TLPS_STATUS_INVALID_INPUT;
            }
            status = parse_json_string(cursor, end, &span.label);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
            seen |= 1u;
        }
        else
        {
            uint32_t bit = 0u;
            uint64_t *slot = NULL;

            status = parse_json_u64(cursor, end, &number);
            if (status != TLPS_STATUS_OK)
            {
                free(key);
                free(span.label);
                return status;
            }
            if (strcmp(key, "offset") == 0)
            {
                bit = 2u;
                slot = &span.offset;
            }
            else if (strcmp(key, "end_offset") == 0)
            {
                bit = 4u;
                slot = &span.end_offset;
            }
            else if (strcmp(key, "line") == 0)
            {
                bit = 8u;
            }
            else if (strcmp(key, "end_line") == 0)
            {
                bit = 16u;
            }
            else if (strcmp(key, "column") == 0)
            {
                bit = 32u;
            }
            else if (strcmp(key, "end_column") == 0)
            {
                bit = 64u;
            }
            else
            {
                free(key);
                free(span.label);
                return TLPS_STATUS_INVALID_INPUT;
            }
            free(key);
            if ((seen & bit) != 0u || (slot == NULL && number > UINT32_MAX))
            {
                free(span.label);
                return TLPS_STATUS_INVALID_INPUT;
            }
            if (slot != NULL)
            {
                *slot = number;
            }
            else if (bit == 8u)
            {
                span.line = (uint32_t)number;
            }
            else if (bit == 16u)
            {
                span.end_line = (uint32_t)number;
            }
            else if (bit == 32u)
            {
                span.column = (uint32_t)number;
            }
            else
            {
                span.end_column = (uint32_t)number;
            }
            seen |= bit;
        }
        skip_json_ws(cursor, end);
        if (*cursor < end && **cursor == ',')
        {
            ++*cursor;
            skip_json_ws(cursor, end);
            if (*cursor >= end || **cursor == '}')
            {
                free(span.label);
                return TLPS_STATUS_INVALID_INPUT;
            }
            continue;
        }
        break;
    }
    if (!take_json_char(cursor, end, '}') || seen != 127u)
    {
        free(span.label);
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_span = span;
    return TLPS_STATUS_OK;
}

static Tlps_Status parse_related(const char *text,
                                 Tlps_ExpectedRelatedSpan **out_related,
                                 size_t *out_count)
{
    const char *cursor = text;
    const char *end = text + strlen(text);
    Tlps_ExpectedRelatedSpan *related = NULL;
    size_t count = 0u;

    *out_related = NULL;
    *out_count = 0u;
    if (!take_json_char(&cursor, end, '['))
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    skip_json_ws(&cursor, end);
    if (cursor < end && *cursor == ']')
    {
        ++cursor;
        skip_json_ws(&cursor, end);
        return cursor == end ? TLPS_STATUS_OK : TLPS_STATUS_INVALID_INPUT;
    }
    while (cursor < end)
    {
        Tlps_ExpectedRelatedSpan span = {0};
        Tlps_Status status = parse_related_object(&cursor, end, &span);

        if (status != TLPS_STATUS_OK)
        {
            release_related(related, count);
            return status;
        }
        status = append_related(&related, &count, span);
        if (status != TLPS_STATUS_OK)
        {
            free(span.label);
            release_related(related, count);
            return status;
        }
        skip_json_ws(&cursor, end);
        if (cursor < end && *cursor == ',')
        {
            ++cursor;
            skip_json_ws(&cursor, end);
            if (cursor >= end || *cursor == ']')
            {
                release_related(related, count);
                return TLPS_STATUS_INVALID_INPUT;
            }
            continue;
        }
        break;
    }
    if (!take_json_char(&cursor, end, ']'))
    {
        release_related(related, count);
        return TLPS_STATUS_INVALID_INPUT;
    }
    skip_json_ws(&cursor, end);
    if (cursor != end)
    {
        release_related(related, count);
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_related = related;
    *out_count = count;
    return TLPS_STATUS_OK;
}

static Tlps_Bool known_error_key(const char *key)
{
    static const char *const keys[] = {"category", "code", "phase", "offset",
                                       "end_offset", "line", "end_line", "column",
                                       "end_column", "path", "cause", "related"};
    size_t index;

    for (index = 0u; index < sizeof(keys) / sizeof(keys[0]); ++index)
    {
        if (strcmp(key, keys[index]) == 0)
        {
            return TLPS_TRUE;
        }
    }
    return TLPS_FALSE;
}

static Tlps_Status set_error_field(Tlps_ExpectedError *error,
                                   const char *key,
                                   const char *value)
{
    uint64_t unsigned_value;
    char **text_slot = NULL;
    Tlps_Status status;

    if (!known_error_key(key) || value == NULL || value[0] == '\0')
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (strcmp(key, "category") == 0)
    {
        text_slot = &error->category;
    }
    else if (strcmp(key, "path") == 0)
    {
        text_slot = &error->path;
    }
    else if (strcmp(key, "cause") == 0)
    {
        text_slot = &error->cause;
    }
    if (text_slot != NULL)
    {
        if (*text_slot != NULL)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        *text_slot = copy_range(value, strlen(value));
        return *text_slot == NULL ? TLPS_STATUS_OUT_OF_MEMORY : TLPS_STATUS_OK;
    }
    if (strcmp(key, "related") == 0)
    {
        if (error->has_related == TLPS_TRUE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        status = parse_related(value, &error->related, &error->related_count);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        error->has_related = TLPS_TRUE;
        return TLPS_STATUS_OK;
    }
    if (strcmp(key, "code") == 0)
    {
        if (error->has_code == TLPS_TRUE || parse_code(value, &error->code) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        error->has_code = TLPS_TRUE;
        return TLPS_STATUS_OK;
    }
    if (strcmp(key, "phase") == 0)
    {
        if (error->has_phase == TLPS_TRUE ||
            parse_phase(value, &error->phase) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        error->has_phase = TLPS_TRUE;
        return TLPS_STATUS_OK;
    }
    if (strcmp(key, "offset") == 0 || strcmp(key, "end_offset") == 0)
    {
        if (parse_unsigned(value, &unsigned_value) != TLPS_STATUS_OK)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        if (strcmp(key, "offset") == 0)
        {
            if (error->has_offset == TLPS_TRUE)
            {
                return TLPS_STATUS_INVALID_INPUT;
            }
            error->offset = unsigned_value;
            error->has_offset = TLPS_TRUE;
        }
        else
        {
            if (error->has_end_offset == TLPS_TRUE)
            {
                return TLPS_STATUS_INVALID_INPUT;
            }
            error->end_offset = unsigned_value;
            error->has_end_offset = TLPS_TRUE;
        }
        return TLPS_STATUS_OK;
    }
    if (parse_unsigned(value, &unsigned_value) != TLPS_STATUS_OK ||
        unsigned_value > UINT32_MAX)
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (strcmp(key, "line") == 0)
    {
        if (error->has_line == TLPS_TRUE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        error->line = (uint32_t)unsigned_value;
        error->has_line = TLPS_TRUE;
    }
    else if (strcmp(key, "end_line") == 0)
    {
        if (error->has_end_line == TLPS_TRUE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        error->end_line = (uint32_t)unsigned_value;
        error->has_end_line = TLPS_TRUE;
    }
    else if (strcmp(key, "column") == 0)
    {
        if (error->has_column == TLPS_TRUE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        error->column = (uint32_t)unsigned_value;
        error->has_column = TLPS_TRUE;
    }
    else if (strcmp(key, "end_column") == 0)
    {
        if (error->has_end_column == TLPS_TRUE)
        {
            return TLPS_STATUS_INVALID_INPUT;
        }
        error->end_column = (uint32_t)unsigned_value;
        error->has_end_column = TLPS_TRUE;
    }
    else
    {
        return TLPS_STATUS_INVALID_INPUT;
    }
    return TLPS_STATUS_OK;
}

void tlps_expected_error_release(Tlps_ExpectedError *error)
{
    if (error == NULL)
    {
        return;
    }
    free(error->category);
    free(error->path);
    free(error->cause);
    release_related(error->related, error->related_count);
    memset(error, 0, sizeof(*error));
}

Tlps_Status tlps_load_expected_error(const char *path,
                                     Tlps_ExpectedError *out_error)
{
    Tlps_FileContents file = {0};
    const char *cursor;
    const char *end;
    Tlps_Status status;

    if (path == NULL || out_error == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_error, 0, sizeof(*out_error));
    status = tlps_read_file(path, &file);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    cursor = file.data;
    end = file.data + file.length;
    while (cursor < end)
    {
        const char *finish = line_end(cursor, end);
        size_t length = line_length_without_cr(cursor, finish);
        const char *equal = (const char *)memchr(cursor, '=', length);
        char *key;
        char *value;

        if (length == 0u || equal == NULL || equal == cursor ||
            (size_t)(equal - cursor) >= length)
        {
            status = TLPS_STATUS_INVALID_INPUT;
            break;
        }
        key = copy_range(cursor, (size_t)(equal - cursor));
        value = copy_range(equal + 1, (size_t)(cursor + length - equal - 1));
        if (key == NULL || value == NULL)
        {
            free(key);
            free(value);
            status = TLPS_STATUS_OUT_OF_MEMORY;
            break;
        }
        status = set_error_field(out_error, key, value);
        free(key);
        free(value);
        if (status != TLPS_STATUS_OK)
        {
            break;
        }
        cursor = finish < end ? finish + 1 : end;
    }
    if (status == TLPS_STATUS_OK &&
        (out_error->category == NULL || out_error->has_offset == TLPS_FALSE ||
         out_error->has_line == TLPS_FALSE || out_error->has_column == TLPS_FALSE))
    {
        status = TLPS_STATUS_INVALID_INPUT;
    }
    if (status == TLPS_STATUS_OK &&
        ((out_error->has_end_offset == TLPS_TRUE) !=
         (out_error->has_end_line == TLPS_TRUE) ||
         (out_error->has_end_offset == TLPS_TRUE) !=
         (out_error->has_end_column == TLPS_TRUE)))
    {
        status = TLPS_STATUS_INVALID_INPUT;
    }
    tlps_release_file(&file);
    if (status != TLPS_STATUS_OK)
    {
        tlps_expected_error_release(out_error);
    }
    return status;
}

typedef struct LimitField
{
    const char *name;
    size_t offset;
    Tlps_Bool signed_value;
} LimitField;

#define LIMIT_FIELD(member) {"max_" #member, offsetof(Tlps_Limits, max_##member), TLPS_FALSE}

static const LimitField limit_fields[] = {
    LIMIT_FIELD(input_bytes),
    LIMIT_FIELD(output_bytes),
    LIMIT_FIELD(tokens),
    LIMIT_FIELD(depth),
    LIMIT_FIELD(type_depth),
    LIMIT_FIELD(type_nodes),
    LIMIT_FIELD(declarations),
    LIMIT_FIELD(identifier_bytes),
    LIMIT_FIELD(struct_fields),
    LIMIT_FIELD(map_entries),
    LIMIT_FIELD(array_entries),
    LIMIT_FIELD(string_bytes),
    LIMIT_FIELD(key_bytes),
    LIMIT_FIELD(value_nodes),
    LIMIT_FIELD(enum_members),
    LIMIT_FIELD(union_branches),
    LIMIT_FIELD(total_struct_fields),
    LIMIT_FIELD(total_enum_members),
    LIMIT_FIELD(total_union_branches),
    LIMIT_FIELD(total_array_entries),
    LIMIT_FIELD(total_map_entries),
    LIMIT_FIELD(const_reference_work),
    LIMIT_FIELD(reference_work),
    LIMIT_FIELD(validation_work),
    LIMIT_FIELD(union_work),
    LIMIT_FIELD(diagnostics),
    LIMIT_FIELD(diagnostic_records),
    LIMIT_FIELD(related_spans),
    LIMIT_FIELD(conversion_nodes),
    LIMIT_FIELD(number_digits),
    {"max_number_exponent", offsetof(Tlps_Limits, max_number_exponent), TLPS_TRUE}};

Tlps_Status tlps_load_limits(const char *path, Tlps_Limits *out_limits)
{
    Tlps_FileContents file = {0};
    const char *cursor;
    const char *end;
    uint64_t seen = 0u;
    Tlps_Status status;

    if (path == NULL || out_limits == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = Tlps_Limits_Init(out_limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = tlps_read_file(path, &file);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    cursor = file.data;
    end = file.data + file.length;
    while (cursor < end)
    {
        const char *finish = line_end(cursor, end);
        size_t length = line_length_without_cr(cursor, finish);
        const char *equal = (const char *)memchr(cursor, '=', length);
        char *key = NULL;
        char *value = NULL;
        size_t index;
        Tlps_Bool found = TLPS_FALSE;

        if (length == 0u || equal == NULL || equal == cursor)
        {
            status = TLPS_STATUS_INVALID_INPUT;
            break;
        }
        key = copy_range(cursor, (size_t)(equal - cursor));
        value = copy_range(equal + 1, (size_t)(cursor + length - equal - 1));
        if (key == NULL || value == NULL)
        {
            free(key);
            free(value);
            status = TLPS_STATUS_OUT_OF_MEMORY;
            break;
        }
        for (index = 0u; index < sizeof(limit_fields) / sizeof(limit_fields[0]); ++index)
        {
            if (strcmp(key, limit_fields[index].name) == 0)
            {
                uint64_t unsigned_value;
                int64_t signed_value;

                if (index >= 64u || (seen & (UINT64_C(1) << index)) != 0u)
                {
                    status = TLPS_STATUS_INVALID_INPUT;
                    found = TLPS_TRUE;
                    break;
                }
                if (limit_fields[index].signed_value == TLPS_TRUE)
                {
                    status = parse_signed(value, &signed_value);
                    if (status == TLPS_STATUS_OK)
                    {
                        *(int64_t *)((unsigned char *)out_limits +
                                     limit_fields[index].offset) = signed_value;
                    }
                }
                else
                {
                    status = parse_unsigned(value, &unsigned_value);
                    if (status == TLPS_STATUS_OK)
                    {
                        *(uint64_t *)((unsigned char *)out_limits +
                                      limit_fields[index].offset) = unsigned_value;
                        /*
                         * Alias spellings fill both public fields, matching the
                         * Go fixture runner so normalize does not discard the
                         * fixture value when only one spelling is present.
                         */
                        if (strcmp(key, "max_reference_work") == 0 ||
                            strcmp(key, "max_const_reference_work") == 0)
                        {
                            out_limits->max_reference_work = unsigned_value;
                            out_limits->max_const_reference_work = unsigned_value;
                        }
                        else if (strcmp(key, "max_diagnostics") == 0 ||
                                 strcmp(key, "max_diagnostic_records") == 0)
                        {
                            out_limits->max_diagnostics = unsigned_value;
                            out_limits->max_diagnostic_records = unsigned_value;
                        }
                    }
                }
                /*
                 * Treat alias spellings as one key so mixed or repeated
                 * spellings are rejected the same way as the Go runner.
                 */
                if (strcmp(key, "max_reference_work") == 0 ||
                    strcmp(key, "max_const_reference_work") == 0)
                {
                    size_t pair_index;

                    for (pair_index = 0u;
                         pair_index <
                         sizeof(limit_fields) / sizeof(limit_fields[0]);
                         ++pair_index)
                    {
                        if (pair_index < 64u &&
                            (strcmp(limit_fields[pair_index].name,
                                    "max_reference_work") == 0 ||
                             strcmp(limit_fields[pair_index].name,
                                    "max_const_reference_work") == 0))
                        {
                            seen |= UINT64_C(1) << pair_index;
                        }
                    }
                }
                else if (strcmp(key, "max_diagnostics") == 0 ||
                         strcmp(key, "max_diagnostic_records") == 0)
                {
                    size_t pair_index;

                    for (pair_index = 0u;
                         pair_index <
                         sizeof(limit_fields) / sizeof(limit_fields[0]);
                         ++pair_index)
                    {
                        if (pair_index < 64u &&
                            (strcmp(limit_fields[pair_index].name,
                                    "max_diagnostics") == 0 ||
                             strcmp(limit_fields[pair_index].name,
                                    "max_diagnostic_records") == 0))
                        {
                            seen |= UINT64_C(1) << pair_index;
                        }
                    }
                }
                else
                {
                    seen |= UINT64_C(1) << index;
                }
                found = TLPS_TRUE;
                break;
            }
        }
        if (found == TLPS_FALSE)
        {
            status = TLPS_STATUS_INVALID_INPUT;
        }
        free(key);
        free(value);
        if (status != TLPS_STATUS_OK)
        {
            break;
        }
        cursor = finish < end ? finish + 1 : end;
    }
    if (status == TLPS_STATUS_OK && seen == 0u)
    {
        status = TLPS_STATUS_INVALID_INPUT;
    }
    tlps_release_file(&file);
    return status;
}
