#include "runner.h"

#include "number.h"
#include "tlps/allocator.h"
#include "tlps/encode.h"
#include "tlps/schema.h"
#include "tlps/value.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef TLPS_SPEC_VALID_ROOT
#define TLPS_SPEC_VALID_ROOT "../tests/fixtures/spec/valid"
#endif
#ifndef TLPS_SPEC_INVALID_ROOT
#define TLPS_SPEC_INVALID_ROOT "../tests/fixtures/spec/invalid"
#endif
#ifndef TLPS_SPEC_CANONICAL_ROOT
#define TLPS_SPEC_CANONICAL_ROOT "../tests/fixtures/spec/canonical"
#endif
#ifndef TLPS_SPEC_LIMITS_ROOT
#define TLPS_SPEC_LIMITS_ROOT "../tests/fixtures/spec/limits"
#endif

typedef struct TextBuffer
{
    char *data;
    size_t length;
    size_t capacity;
} TextBuffer;

static void buffer_release(TextBuffer *buffer)
{
    if (buffer == NULL)
    {
        return;
    }
    free(buffer->data);
    memset(buffer, 0, sizeof(*buffer));
}

static int buffer_reserve(TextBuffer *buffer, size_t additional)
{
    size_t needed;
    size_t capacity;
    char *replacement;

    if (buffer == NULL || additional > SIZE_MAX - buffer->length - 1u)
    {
        return 0;
    }
    needed = buffer->length + additional + 1u;
    if (needed <= buffer->capacity)
    {
        return 1;
    }
    capacity = buffer->capacity == 0u ? 256u : buffer->capacity;
    while (capacity < needed)
    {
        if (capacity > SIZE_MAX / 2u)
        {
            capacity = needed;
            break;
        }
        capacity *= 2u;
    }
    replacement = (char *)realloc(buffer->data, capacity);
    if (replacement == NULL)
    {
        return 0;
    }
    buffer->data = replacement;
    buffer->capacity = capacity;
    buffer->data[buffer->length] = '\0';
    return 1;
}

static int buffer_append_bytes(TextBuffer *buffer, const void *data, size_t length)
{
    if (length != 0u && data == NULL)
    {
        return 0;
    }
    if (!buffer_reserve(buffer, length))
    {
        return 0;
    }
    if (length != 0u)
    {
        memcpy(buffer->data + buffer->length, data, length);
        buffer->length += length;
    }
    buffer->data[buffer->length] = '\0';
    return 1;
}

static int buffer_append_text(TextBuffer *buffer, const char *text)
{
    return text != NULL && buffer_append_bytes(buffer, text, strlen(text));
}

static int buffer_append_char(TextBuffer *buffer, char value)
{
    return buffer_append_bytes(buffer, &value, 1u);
}

static int buffer_append_format(TextBuffer *buffer, const char *format, ...)
{
    va_list arguments;
    va_list copy;
    int written;
    size_t needed;

    if (buffer == NULL || format == NULL)
    {
        return 0;
    }
    va_start(arguments, format);
    va_copy(copy, arguments);
    written = vsnprintf(NULL, 0u, format, copy);
    va_end(copy);
    if (written < 0)
    {
        va_end(arguments);
        return 0;
    }
    needed = (size_t)written;
    if (!buffer_reserve(buffer, needed))
    {
        va_end(arguments);
        return 0;
    }
    (void)vsnprintf(buffer->data + buffer->length,
                    buffer->capacity - buffer->length,
                    format,
                    arguments);
    va_end(arguments);
    buffer->length += needed;
    return 1;
}

static int text_equal(Tlps_TextView left, const char *right)
{
    size_t length;

    if (right == NULL)
    {
        return left.length == 0u;
    }
    length = strlen(right);
    return left.length == length &&
           (length == 0u || memcmp(left.data, right, length) == 0);
}

static int append_json_string(TextBuffer *buffer, Tlps_TextView value)
{
    size_t index;

    if (!buffer_append_char(buffer, '"'))
    {
        return 0;
    }
    for (index = 0u; index < value.length; ++index)
    {
        unsigned char byte = (unsigned char)value.data[index];

        if (byte == '"' || byte == '\\')
        {
            if (!buffer_append_char(buffer, '\\') ||
                !buffer_append_char(buffer, (char)byte))
            {
                return 0;
            }
        }
        else if (byte == '\b' || byte == '\f' || byte == '\n' || byte == '\r' ||
                 byte == '\t')
        {
            char escaped = 'b';

            if (byte == '\f')
            {
                escaped = 'f';
            }
            else if (byte == '\n')
            {
                escaped = 'n';
            }
            else if (byte == '\r')
            {
                escaped = 'r';
            }
            else if (byte == '\t')
            {
                escaped = 't';
            }
            if (!buffer_append_char(buffer, '\\') ||
                !buffer_append_char(buffer, escaped))
            {
                return 0;
            }
        }
        else if (byte < 0x20u)
        {
            if (!buffer_append_format(buffer,
                                      "\\u%04x",
                                      (unsigned int)byte))
            {
                return 0;
            }
        }
        else if (!buffer_append_char(buffer, (char)byte))
        {
            return 0;
        }
    }
    return buffer_append_char(buffer, '"');
}

static int append_path_segment(TextBuffer *buffer, Tlps_TextView segment)
{
    size_t index;

    if (!buffer_append_char(buffer, '/'))
    {
        return 0;
    }
    for (index = 0u; index < segment.length; ++index)
    {
        unsigned char byte = (unsigned char)segment.data[index];

        if (byte == '~' || byte == '/')
        {
            if (!buffer_append_char(buffer, '~') ||
                !buffer_append_char(buffer, byte == '~' ? '0' : '1'))
            {
                return 0;
            }
        }
        else if (byte < 0x20u)
        {
            if (!buffer_append_format(buffer, "\\u%04x", (unsigned int)byte))
            {
                return 0;
            }
        }
        else if (!buffer_append_char(buffer, (char)byte))
        {
            return 0;
        }
    }
    return 1;
}

static int append_key(TextBuffer *buffer, const char *key, Tlps_Bool *first)
{
    if (*first == TLPS_FALSE && !buffer_append_char(buffer, ','))
    {
        return 0;
    }
    *first = TLPS_FALSE;
    if (!append_json_string(buffer, (Tlps_TextView){key, strlen(key)}) ||
        !buffer_append_char(buffer, ':'))
    {
        return 0;
    }
    return 1;
}

static int append_string_field(TextBuffer *buffer,
                               const char *key,
                               Tlps_TextView value,
                               Tlps_Bool *first)
{
    return append_key(buffer, key, first) && append_json_string(buffer, value);
}

static int append_bool_field(TextBuffer *buffer,
                             const char *key,
                             Tlps_Bool value,
                             Tlps_Bool *first)
{
    return append_key(buffer, key, first) &&
           buffer_append_text(buffer, value == TLPS_TRUE ? "true" : "false");
}

static int append_size_field(TextBuffer *buffer,
                             const char *key,
                             size_t value,
                             Tlps_Bool *first)
{
    return append_key(buffer, key, first) && buffer_append_format(buffer, "%zu", value);
}

static int append_uint64_field(TextBuffer *buffer,
                               const char *key,
                               uint64_t value,
                               Tlps_Bool *first)
{
    return append_key(buffer, key, first) &&
           buffer_append_format(buffer, "%llu", (unsigned long long)value);
}

static int append_uint32_field(TextBuffer *buffer,
                               const char *key,
                               uint32_t value,
                               Tlps_Bool *first)
{
    return append_key(buffer, key, first) &&
           buffer_append_format(buffer, "%u", (unsigned int)value);
}

static int type_info(const Tlps_Type *type, Tlps_TypeInfo *out_info)
{
    if (type == NULL || out_info == NULL)
    {
        return 0;
    }
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = (uint32_t)sizeof(*out_info);
    return Tlps_Type_GetInfo(type, out_info) == TLPS_STATUS_OK;
}

static Tlps_TextView type_label(const Tlps_Type *type, Tlps_TypeInfo *out_info)
{
    if (!type_info(type, out_info))
    {
        return (Tlps_TextView){NULL, 0u};
    }
    if (out_info->name.length != 0u)
    {
        return out_info->name;
    }
    return out_info->canonical;
}

static int append_type_display(TextBuffer *buffer,
                               const Tlps_Type *type,
                               size_t depth)
{
    Tlps_TypeInfo info = {0};

    if (type == NULL || depth > 64u || !type_info(type, &info))
    {
        return 0;
    }
    if (info.name.length != 0u)
    {
        return buffer_append_bytes(buffer, info.name.data, info.name.length);
    }
    if (info.kind == TLPS_TYPE_ARRAY || info.kind == TLPS_TYPE_MAP ||
        info.kind == TLPS_TYPE_OPTIONAL || info.kind == TLPS_TYPE_TUPLE)
    {
        const char *name = info.kind == TLPS_TYPE_ARRAY
                               ? "array"
                               : info.kind == TLPS_TYPE_MAP
                                     ? "map"
                                     : info.kind == TLPS_TYPE_OPTIONAL
                                           ? "optional"
                                           : "tuple";
        if (!buffer_append_text(buffer, name) || !buffer_append_char(buffer, '<'))
        {
            return 0;
        }
        for (size_t index = 0u; index < info.argument_count; ++index)
        {
            const Tlps_Type *argument = NULL;

            if (Tlps_Type_ArgumentAt(type, index, &argument) != TLPS_STATUS_OK ||
                (index != 0u && !buffer_append_text(buffer, ", ")) ||
                !append_type_display(buffer, argument, depth + 1u))
            {
                return 0;
            }
        }
        return buffer_append_char(buffer, '>');
    }
    if (info.kind == TLPS_TYPE_UNION)
    {
        for (size_t index = 0u; index < info.branch_count; ++index)
        {
            const Tlps_Type *branch = NULL;

            if (Tlps_Type_BranchAt(type, index, &branch) != TLPS_STATUS_OK ||
                (index != 0u && !buffer_append_text(buffer, " | ")) ||
                !append_type_display(buffer, branch, depth + 1u))
            {
                return 0;
            }
        }
        return 1;
    }
    if (info.kind == TLPS_TYPE_ALIAS && info.underlying != NULL)
    {
        return append_type_display(buffer, info.underlying, depth + 1u);
    }
    return info.canonical.length == 0u
               ? buffer_append_bytes(buffer, info.name.data, info.name.length)
               : buffer_append_bytes(buffer, info.canonical.data, info.canonical.length);
}

static int append_type_field(TextBuffer *buffer,
                             const char *key,
                             const Tlps_Type *type,
                             Tlps_Bool *first)
{
    TextBuffer display = {0};
    int result = 0;

    if (!append_key(buffer, key, first) || !append_type_display(&display, type, 0u) ||
        !append_json_string(buffer,
                            (Tlps_TextView){display.data, display.length}))
    {
        buffer_release(&display);
        return 0;
    }
    result = 1;
    buffer_release(&display);
    return result;
}

static const char *type_kind_name(Tlps_TypeKind kind)
{
    switch (kind)
    {
    case TLPS_TYPE_ALIAS:
        return "alias";
    case TLPS_TYPE_STRUCT:
        return "struct";
    case TLPS_TYPE_ENUM:
        return "enum";
    case TLPS_TYPE_UNION:
        return "union";
    default:
        return "type";
    }
}

static const char *declaration_kind_name(Tlps_DeclarationKind kind)
{
    switch (kind)
    {
    case TLPS_DECLARATION_CONST:
        return "const";
    case TLPS_DECLARATION_STRUCT:
        return "struct";
    case TLPS_DECLARATION_TYPE:
        return "type";
    case TLPS_DECLARATION_ENUM:
        return "enum";
    case TLPS_DECLARATION_DEFAULT:
        return "default";
    default:
        return "unknown";
    }
}

static const char *value_category_name(Tlps_ValueCategory category)
{
    switch (category)
    {
    case TLPS_VALUE_NULL:
        return "null";
    case TLPS_VALUE_BOOL:
        return "bool";
    case TLPS_VALUE_STRING:
        return "string";
    case TLPS_VALUE_NUMBER:
        return "number";
    case TLPS_VALUE_ARRAY:
        return "array";
    case TLPS_VALUE_OBJECT:
        return "object";
    default:
        return "unknown";
    }
}

static int append_names_array(TextBuffer *buffer,
                              const char *key,
                              const Tlps_Document *document,
                              Tlps_Bool *first)
{
    size_t count;
    size_t index;

    if (Tlps_Document_NameCount(document, &count) != TLPS_STATUS_OK ||
        !append_key(buffer, key, first) || !buffer_append_char(buffer, '['))
    {
        return 0;
    }
    for (index = 0u; index < count; ++index)
    {
        Tlps_TextView name = {0};

        if (Tlps_Document_NameAt(document, index, &name) != TLPS_STATUS_OK)
        {
            return 0;
        }
        if (index != 0u && !buffer_append_char(buffer, ','))
        {
            return 0;
        }
        if (!append_json_string(buffer, name))
        {
            return 0;
        }
    }
    return buffer_append_char(buffer, ']');
}

static int append_number_canonical(TextBuffer *buffer, Tlps_TextView lexeme)
{
    Tlps_Allocator allocator;
    Tlps_OwnedBuffer canonical = {0};
    int result = 0;

    if (Tlps_Allocator_Init(&allocator) != TLPS_STATUS_OK ||
        Tlps_Number_Canonical(lexeme, &allocator, &canonical) != TLPS_STATUS_OK)
    {
        return 0;
    }
    result = append_json_string(buffer,
                                (Tlps_TextView){(const char *)canonical.data,
                                                canonical.length});
    if (Tlps_Allocator_ReleaseBuffer(&allocator, &canonical) != TLPS_STATUS_OK)
    {
        result = 0;
    }
    return result;
}

static int append_value_json(TextBuffer *buffer,
                             const Tlps_Value *value,
                             Tlps_Bool inline_value,
                             Tlps_Bool include_declared,
                             size_t depth);

static int append_reference_origin(TextBuffer *buffer,
                                   const Tlps_ValueInfo *info,
                                   Tlps_Bool origin_first,
                                   Tlps_Bool *first)
{
    if (origin_first == TLPS_TRUE)
    {
        return (info->origin.length == 0u ||
                append_string_field(buffer, "origin", info->origin, first)) &&
               (info->reference.length == 0u ||
                append_string_field(buffer, "reference", info->reference, first));
    }
    return (info->reference.length == 0u ||
            append_string_field(buffer, "reference", info->reference, first)) &&
           (info->origin.length == 0u ||
            append_string_field(buffer, "origin", info->origin, first));
}

static int append_object_keys(TextBuffer *buffer,
                              const Tlps_Value *value,
                              size_t length,
                              Tlps_Bool *first)
{
    if (!append_key(buffer, "keys", first) || !buffer_append_char(buffer, '['))
    {
        return 0;
    }
    for (size_t index = 0u; index < length; ++index)
    {
        Tlps_TextView key = {0};

        if (Tlps_Value_KeyAt(value, index, &key) != TLPS_STATUS_OK)
        {
            return 0;
        }
        if (index != 0u && !buffer_append_char(buffer, ','))
        {
            return 0;
        }
        if (!append_json_string(buffer, key))
        {
            return 0;
        }
    }
    return buffer_append_char(buffer, ']');
}

static int nested_declared_type_is_observable(const Tlps_Type *type)
{
    Tlps_TypeInfo info = {0};

    if (!type_info(type, &info))
    {
        return 0;
    }
    switch (info.kind)
    {
    case TLPS_TYPE_ALIAS:
    case TLPS_TYPE_ENUM:
    case TLPS_TYPE_UNION:
    case TLPS_TYPE_NULL:
    case TLPS_TYPE_INT8:
    case TLPS_TYPE_INT16:
    case TLPS_TYPE_INT32:
    case TLPS_TYPE_INT64:
    case TLPS_TYPE_UINT8:
    case TLPS_TYPE_UINT16:
    case TLPS_TYPE_UINT32:
    case TLPS_TYPE_UINT64:
    case TLPS_TYPE_FLOAT32:
    case TLPS_TYPE_FLOAT64:
    case TLPS_TYPE_ARRAY:
    case TLPS_TYPE_MAP:
    case TLPS_TYPE_TUPLE:
    case TLPS_TYPE_OPTIONAL:
        return 1;
    default:
        return 0;
    }
}

static int append_value_json(TextBuffer *buffer,
                             const Tlps_Value *value,
                             Tlps_Bool inline_value,
                             Tlps_Bool include_declared,
                             size_t depth)
{
    Tlps_ValueInfo info = {0};
    Tlps_TypeInfo resolved_info = {0};
    Tlps_Bool first = TLPS_TRUE;
    Tlps_Bool object_keys_written = TLPS_FALSE;
    size_t length;
    size_t index;
    int result = 0;

    if (value == NULL || depth > 256u)
    {
        return 0;
    }
    info.struct_size = (uint32_t)sizeof(info);
    if (Tlps_Value_GetInfo(value, &info) != TLPS_STATUS_OK)
    {
        return 0;
    }
    if (!buffer_append_char(buffer, '{') ||
        !append_string_field(buffer,
                             "category",
                             (Tlps_TextView){value_category_name(info.category),
                                             strlen(value_category_name(info.category))},
                             &first))
    {
        return 0;
    }
    if (inline_value == TLPS_FALSE || info.category == TLPS_VALUE_NULL ||
        info.category == TLPS_VALUE_ARRAY || info.category == TLPS_VALUE_OBJECT)
    {
        if (info.resolved_type != NULL)
        {
            if (!append_type_field(buffer, "type", info.resolved_type, &first))
            {
                return 0;
            }
        }
        else if (!append_string_field(buffer,
                                      "type",
                                      (Tlps_TextView){value_category_name(info.category),
                                                      strlen(value_category_name(info.category))},
                                      &first))
        {
            return 0;
        }
    }
    if (include_declared == TLPS_TRUE && info.declared_type != NULL &&
        !append_type_field(buffer, "declared_type", info.declared_type, &first))
    {
        return 0;
    }
    if (info.category == TLPS_VALUE_OBJECT && info.struct_name.length != 0u)
    {
        if (!append_string_field(buffer, "struct", info.struct_name, &first))
        {
            return 0;
        }
        /* Const-reference struct views omit forced/absent instantiation metadata. */
        if (info.reference.length == 0u &&
            !append_bool_field(buffer,
                               "forced",
                               (info.flags & TLPS_VALUE_FLAG_FORCED) != 0u ? TLPS_TRUE
                                                                           : TLPS_FALSE,
                               &first))
        {
            return 0;
        }
    }
    if ((info.category == TLPS_VALUE_OBJECT || info.category == TLPS_VALUE_ARRAY) &&
        Tlps_Value_Length(value, &length) != TLPS_STATUS_OK)
    {
        return 0;
    }
    if (info.category == TLPS_VALUE_ARRAY)
    {
        if (!append_size_field(buffer, "length", length, &first))
        {
            return 0;
        }
        if (type_info(info.resolved_type, &resolved_info) &&
            (resolved_info.kind == TLPS_TYPE_ARRAY || resolved_info.kind == TLPS_TYPE_MAP) &&
            !append_bool_field(buffer,
                               "mixed",
                               (resolved_info.flags & TLPS_TYPE_FLAG_MIXED) != 0u
                                   ? TLPS_TRUE
                                   : TLPS_FALSE,
                               &first))
        {
            return 0;
        }
    }
    if (info.category == TLPS_VALUE_OBJECT)
    {
        if (!append_reference_origin(buffer,
                                     &info,
                                     info.struct_name.length != 0u
                                         ? TLPS_TRUE
                                         : TLPS_FALSE,
                                     &first))
        {
            return 0;
        }
        if (info.union_branch.length != 0u)
        {
            if (!append_object_keys(buffer, value, length, &first) ||
                info.dynamic_type == NULL ||
                !append_type_field(buffer, "dynamic_type", info.dynamic_type, &first))
            {
                return 0;
            }
            object_keys_written = TLPS_TRUE;
        }
        if (info.union_branch.length != 0u &&
            !append_string_field(buffer, "union_branch", info.union_branch, &first))
        {
            return 0;
        }
        if (info.union_discriminator.length != 0u)
        {
            if (!append_string_field(buffer,
                                     "selected_branch",
                                     type_label(info.dynamic_type, &resolved_info),
                                     &first) ||
                !append_key(buffer, "union_path", &first) || !buffer_append_char(buffer, '['))
            {
                return 0;
            }
            for (index = 0u; index < info.union_path_count; ++index)
            {
                Tlps_TextView branch = {0};

                if (Tlps_Value_UnionPathAt(value, index, &branch) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                if (index != 0u && !buffer_append_char(buffer, ','))
                {
                    return 0;
                }
                if (!append_json_string(buffer, branch))
                {
                    return 0;
                }
            }
            if (!buffer_append_char(buffer, ']') ||
                !append_string_field(buffer,
                                     "discriminator",
                                     info.union_discriminator,
                                     &first) ||
                !append_string_field(buffer,
                                     "contract_version",
                                     (Tlps_TextView){"v0.4.0", 6u},
                                     &first) ||
                !append_string_field(buffer,
                                     "discriminator_key",
                                     info.union_discriminator_key,
                                     &first) ||
                !append_key(buffer, "discriminator_position", &first) ||
                !buffer_append_char(buffer, '{'))
            {
                return 0;
            }
            {
                Tlps_Bool position_first = TLPS_TRUE;

                if (!append_uint32_field(buffer,
                                         "line",
                                         info.union_discriminator_span.start.line,
                                         &position_first) ||
                    !append_uint32_field(buffer,
                                         "column",
                                         info.union_discriminator_span.start.column,
                                         &position_first) ||
                    !append_uint64_field(buffer,
                                         "offset",
                                         info.union_discriminator_span.start.byte_offset,
                                         &position_first) ||
                    !buffer_append_char(buffer, '}'))
                {
                    return 0;
                }
            }
        }
        if (object_keys_written == TLPS_FALSE &&
            !append_object_keys(buffer, value, length, &first))
        {
            return 0;
        }
        if (info.struct_name.length != 0u && info.reference.length == 0u)
        {
            size_t absent_count;

            if (Tlps_Value_AbsentFieldCount(value, &absent_count) != TLPS_STATUS_OK ||
                !append_key(buffer, "absent_fields", &first) ||
                !buffer_append_char(buffer, '['))
            {
                return 0;
            }
            for (index = 0u; index < absent_count; ++index)
            {
                Tlps_TextView absent = {0};

                if (Tlps_Value_AbsentFieldAt(value, index, &absent) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                if (index != 0u && !buffer_append_char(buffer, ','))
                {
                    return 0;
                }
                if (!append_json_string(buffer, absent))
                {
                    return 0;
                }
            }
            if (!buffer_append_char(buffer, ']'))
            {
                return 0;
            }
        }
        else if (info.struct_name.length == 0u &&
                 type_info(info.resolved_type, &resolved_info) &&
                 (resolved_info.kind == TLPS_TYPE_MAP ||
                  resolved_info.kind == TLPS_TYPE_ALIAS) &&
                 !append_bool_field(buffer,
                                    "mixed",
                                    (resolved_info.flags & TLPS_TYPE_FLAG_MIXED) != 0u
                                        ? TLPS_TRUE
                                        : TLPS_FALSE,
                                    &first))
        {
            return 0;
        }
    }
    if (info.category != TLPS_VALUE_OBJECT && info.dynamic_type != NULL &&
        info.union_branch.length != 0u)
    {
        if (!append_type_field(buffer, "dynamic_type", info.dynamic_type, &first) ||
            !append_string_field(buffer, "union_branch", info.union_branch, &first))
        {
            return 0;
        }
    }
    if (info.enum_name.length != 0u &&
        (!append_string_field(buffer, "enum", info.enum_name, &first) ||
         !append_string_field(buffer, "member", info.enum_member, &first)))
    {
        return 0;
    }
    if (info.category == TLPS_VALUE_BOOL)
    {
        Tlps_Bool value_bool = TLPS_FALSE;

        if (Tlps_Value_GetBool(value, &value_bool) != TLPS_STATUS_OK ||
            !append_bool_field(buffer, "value", value_bool, &first))
        {
            return 0;
        }
    }
    else if (info.category == TLPS_VALUE_STRING)
    {
        Tlps_TextView string_value = {0};

        if (Tlps_Value_GetString(value, &string_value) != TLPS_STATUS_OK ||
            !append_string_field(buffer, "value", string_value, &first))
        {
            return 0;
        }
    }
    else if (info.category == TLPS_VALUE_NUMBER)
    {
        Tlps_TextView lexeme = {0};

        if (Tlps_Value_GetNumber(value, &lexeme) != TLPS_STATUS_OK ||
            !append_string_field(buffer, "lexeme", lexeme, &first) ||
            !append_key(buffer, "canonical", &first) || !append_number_canonical(buffer, lexeme))
        {
            return 0;
        }
    }
    if (info.category != TLPS_VALUE_OBJECT &&
        !append_reference_origin(buffer, &info, TLPS_FALSE, &first))
    {
        return 0;
    }
    if ((info.flags & TLPS_VALUE_FLAG_EXTRA) != 0u &&
        !append_bool_field(buffer, "extra", TLPS_TRUE, &first))
    {
        return 0;
    }
    if (!buffer_append_char(buffer, '}'))
    {
        return 0;
    }
    result = 1;
    return result;
}

static int append_record(TextBuffer *buffer,
                         const char *kind,
                         const char *path,
                         const Tlps_Value *value,
                         Tlps_Bool inline_value,
                         Tlps_Bool include_declared)
{
    if (!buffer_append_text(buffer, kind) || !buffer_append_char(buffer, '\t') ||
        !buffer_append_text(buffer, path == NULL ? "" : path) ||
        !buffer_append_char(buffer, '\t'))
    {
        return 0;
    }
    if (value != NULL &&
        !append_value_json(buffer, value, inline_value, include_declared, 0u))
    {
        return 0;
    }
    return buffer_append_char(buffer, '\n');
}

static int append_value_records(TextBuffer *buffer,
                                const Tlps_Value *value,
                                const char *path,
                                size_t depth)
{
    Tlps_ValueInfo info = {0};
    Tlps_Bool include_declared;
    size_t length;
    size_t index;

    if (value == NULL || path == NULL || depth > 256u)
    {
        return 0;
    }
    info.struct_size = (uint32_t)sizeof(info);
    if (Tlps_Value_GetInfo(value, &info) != TLPS_STATUS_OK)
    {
        return 0;
    }
    include_declared =
        depth == 0u || nested_declared_type_is_observable(info.declared_type)
            ? TLPS_TRUE
            : TLPS_FALSE;
    if (!append_record(buffer, "value", path, value, TLPS_FALSE, include_declared))
    {
        return 0;
    }
    /* Nested const references and root struct references keep a compact view. */
    if (info.reference.length != 0u &&
        (depth != 0u || info.struct_name.length != 0u))
    {
        return 1;
    }
    if ((info.category != TLPS_VALUE_ARRAY && info.category != TLPS_VALUE_OBJECT) ||
        Tlps_Value_Length(value, &length) != TLPS_STATUS_OK)
    {
        return info.category != TLPS_VALUE_ARRAY && info.category != TLPS_VALUE_OBJECT;
    }
    for (index = 0u; index < length; ++index)
    {
        const Tlps_Value *child = NULL;
        TextBuffer child_path = {0};

        if (info.category == TLPS_VALUE_ARRAY)
        {
            if (Tlps_Value_At(value, index, &child) != TLPS_STATUS_OK ||
                !buffer_append_format(&child_path, "%s/%zu", path, index))
            {
                buffer_release(&child_path);
                return 0;
            }
        }
        else
        {
            Tlps_TextView key = {0};

            if (Tlps_Value_KeyAt(value, index, &key) != TLPS_STATUS_OK ||
                Tlps_Value_At(value, index, &child) != TLPS_STATUS_OK ||
                !buffer_append_text(&child_path, path) ||
                !append_path_segment(&child_path, key))
            {
                buffer_release(&child_path);
                return 0;
            }
        }
        if (!append_value_records(buffer, child, child_path.data, depth + 1u))
        {
            buffer_release(&child_path);
            return 0;
        }
        buffer_release(&child_path);
    }
    return 1;
}

static int append_inline_value(TextBuffer *buffer,
                               const char *key,
                               const Tlps_Value *value,
                               Tlps_Bool *first)
{
    if (!append_key(buffer, key, first))
    {
        return 0;
    }
    return append_value_json(buffer, value, TLPS_TRUE, TLPS_FALSE, 0u);
}

static int append_union_labels(TextBuffer *buffer,
                               const Tlps_Type *type,
                               Tlps_Bool *first);

static int append_schema_records(TextBuffer *buffer, const Tlps_Schema *schema)
{
    size_t count;
    size_t index;

    if (Tlps_Schema_TypeCount(schema, &count) != TLPS_STATUS_OK)
    {
        return 0;
    }
    for (index = 0u; index < count; ++index)
    {
        const Tlps_Type *type = NULL;
        Tlps_TypeInfo info = {0};
        Tlps_Bool first = TLPS_TRUE;
        Tlps_Bool record_closed = TLPS_FALSE;

        if (Tlps_Schema_TypeAt(schema, index, &type) != TLPS_STATUS_OK ||
            !type_info(type, &info))
        {
            return 0;
        }
        if (info.kind != TLPS_TYPE_ALIAS && info.kind != TLPS_TYPE_STRUCT &&
            info.kind != TLPS_TYPE_ENUM && info.kind != TLPS_TYPE_UNION)
        {
            continue;
        }
        if (!buffer_append_text(buffer, "schema\t/types") ||
            !append_path_segment(buffer, info.name) ||
            !buffer_append_text(buffer, "\t{"))
        {
            return 0;
        }
        if (!append_string_field(buffer,
                                 "kind",
                                 (Tlps_TextView){type_kind_name(info.kind),
                                                 strlen(type_kind_name(info.kind))},
                                 &first) ||
            !append_string_field(buffer, "name", info.name, &first))
        {
            return 0;
        }
        if (info.kind == TLPS_TYPE_ALIAS || info.kind == TLPS_TYPE_ENUM)
        {
            if (!append_type_field(buffer, "underlying", info.underlying, &first))
            {
                return 0;
            }
        }
        if (info.kind != TLPS_TYPE_UNION &&
            !append_string_field(buffer, "identity", info.identity, &first))
        {
            return 0;
        }
        if (info.kind == TLPS_TYPE_STRUCT)
        {
            size_t field_count;

            if (Tlps_Type_FieldCount(type, &field_count) != TLPS_STATUS_OK ||
                !append_key(buffer, "fields", &first) || !buffer_append_char(buffer, '['))
            {
                return 0;
            }
            for (size_t field_index = 0u; field_index < field_count; ++field_index)
            {
                const Tlps_Field *field = NULL;
                Tlps_FieldInfo field_info = {0};

                if (Tlps_Type_FieldAt(type, field_index, &field) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                field_info.struct_size = (uint32_t)sizeof(field_info);
                if (Tlps_Field_GetInfo(field, &field_info) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                if (field_index != 0u && !buffer_append_char(buffer, ','))
                {
                    return 0;
                }
                if (!append_json_string(buffer, field_info.name))
                {
                    return 0;
                }
            }
            if (!buffer_append_char(buffer, ']'))
            {
                return 0;
            }
            if (!buffer_append_text(buffer, "}\n"))
            {
                return 0;
            }
            record_closed = TLPS_TRUE;
            for (size_t field_index = 0u; field_index < field_count; ++field_index)
            {
                const Tlps_Field *field = NULL;
                Tlps_FieldInfo field_info = {0};

                if (Tlps_Type_FieldAt(type, field_index, &field) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                field_info.struct_size = (uint32_t)sizeof(field_info);
                if (Tlps_Field_GetInfo(field, &field_info) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                if (!buffer_append_text(buffer, "field\t/types") ||
                    !append_path_segment(buffer, info.name) ||
                    !buffer_append_text(buffer, "/fields") ||
                    !append_path_segment(buffer, field_info.name) ||
                    !buffer_append_text(buffer, "\t{"))
                {
                    return 0;
                }
                {
                    Tlps_Bool field_first = TLPS_TRUE;

                    if (!append_string_field(buffer, "name", field_info.name, &field_first) ||
                        !append_type_field(buffer, "type", field_info.type, &field_first) ||
                        !append_bool_field(buffer,
                                           "required",
                                           field_info.required,
                                           &field_first) ||
                        !append_bool_field(buffer,
                                           "optional",
                                           field_info.optional,
                                           &field_first) ||
                        !append_bool_field(buffer,
                                           "has_default",
                                           field_info.has_default,
                                           &field_first))
                    {
                        return 0;
                    }
                    if (field_info.has_default == TLPS_TRUE &&
                        !append_inline_value(buffer,
                                             "default",
                                             field_info.default_value,
                                             &field_first))
                    {
                        return 0;
                    }
                }
                if (!buffer_append_text(buffer, "}\n"))
                {
                    return 0;
                }
            }
        }
        else if (info.kind == TLPS_TYPE_ENUM)
        {
            size_t member_count;

            if (Tlps_Type_EnumMemberCount(type, &member_count) != TLPS_STATUS_OK ||
                !append_key(buffer, "members", &first) || !buffer_append_char(buffer, '['))
            {
                return 0;
            }
            for (size_t member_index = 0u; member_index < member_count; ++member_index)
            {
                const Tlps_EnumMember *member = NULL;
                Tlps_EnumMemberInfo member_info = {0};

                if (Tlps_Type_EnumMemberAt(type, member_index, &member) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                member_info.struct_size = (uint32_t)sizeof(member_info);
                if (Tlps_EnumMember_GetInfo(member, &member_info) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                if (member_index != 0u && !buffer_append_char(buffer, ','))
                {
                    return 0;
                }
                if (!append_json_string(buffer, member_info.name))
                {
                    return 0;
                }
            }
            if (!buffer_append_char(buffer, ']'))
            {
                return 0;
            }
            if (!buffer_append_text(buffer, "}\n"))
            {
                return 0;
            }
            record_closed = TLPS_TRUE;
            for (size_t member_index = 0u; member_index < member_count; ++member_index)
            {
                const Tlps_EnumMember *member = NULL;
                Tlps_EnumMemberInfo member_info = {0};
                TextBuffer path = {0};

                if (Tlps_Type_EnumMemberAt(type, member_index, &member) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                member_info.struct_size = (uint32_t)sizeof(member_info);
                if (Tlps_EnumMember_GetInfo(member, &member_info) != TLPS_STATUS_OK ||
                    !buffer_append_text(&path, "/types") ||
                    !append_path_segment(&path, info.name) ||
                    !buffer_append_format(&path, "/members/%zu", member_index) ||
                    !buffer_append_text(buffer, "enum-member\t") ||
                    !buffer_append_text(buffer, path.data) ||
                    !buffer_append_text(buffer, "\t{"))
                {
                    buffer_release(&path);
                    return 0;
                }
                {
                    Tlps_Bool member_first = TLPS_TRUE;

                    if (!append_string_field(buffer,
                                             "name",
                                             member_info.name,
                                             &member_first) ||
                        !append_inline_value(buffer,
                                             "value",
                                             member_info.value,
                                             &member_first))
                    {
                        buffer_release(&path);
                        return 0;
                    }
                }
                if (!buffer_append_text(buffer, "}\n"))
                {
                    buffer_release(&path);
                    return 0;
                }
                buffer_release(&path);
            }
        }
        else if (info.kind == TLPS_TYPE_UNION)
        {
            size_t branch_count = info.branch_count;

            if (!append_key(buffer, "branches", &first) || !buffer_append_char(buffer, '['))
            {
                return 0;
            }
            for (size_t branch_index = 0u; branch_index < branch_count; ++branch_index)
            {
                const Tlps_Type *branch = NULL;
                TextBuffer branch_text = {0};

                if (Tlps_Type_BranchAt(type, branch_index, &branch) != TLPS_STATUS_OK)
                {
                    return 0;
                }
                if (branch_index != 0u && !buffer_append_char(buffer, ','))
                {
                    return 0;
                }
                if (!append_type_display(&branch_text, branch, 0u) ||
                    !append_json_string(buffer,
                                        (Tlps_TextView){branch_text.data,
                                                        branch_text.length}))
                {
                    buffer_release(&branch_text);
                    return 0;
                }
                buffer_release(&branch_text);
            }
            if (!buffer_append_char(buffer, ']'))
            {
                return 0;
            }
            if (!append_string_field(buffer, "identity", info.identity, &first))
            {
                return 0;
            }
            if (info.requires_discriminator == TLPS_TRUE)
            {
                if (!append_string_field(buffer,
                                         "contract_version",
                                         (Tlps_TextView){"v0.4.0", 6u},
                                         &first) ||
                    !append_bool_field(buffer,
                                       "discriminator_required",
                                       TLPS_TRUE,
                                       &first) ||
                    !append_string_field(buffer,
                                         "discriminator_key",
                                         info.discriminator_key,
                                         &first) ||
                    !append_key(buffer, "branch_labels", &first) ||
                    !buffer_append_char(buffer, '['))
                {
                    return 0;
                }
                {
                    Tlps_Bool label_first = TLPS_TRUE;
                    for (size_t branch_index = 0u; branch_index < branch_count;
                         ++branch_index)
                    {
                        const Tlps_Type *branch = NULL;

                        if (Tlps_Type_BranchAt(type, branch_index, &branch) !=
                                TLPS_STATUS_OK ||
                            !append_union_labels(buffer, branch, &label_first))
                        {
                            return 0;
                        }
                    }
                }
                if (!buffer_append_char(buffer, ']'))
                {
                    return 0;
                }
            }
        }
        if (record_closed == TLPS_FALSE && !buffer_append_text(buffer, "}\n"))
        {
            return 0;
        }
    }
    return 1;
}

static int append_union_labels(TextBuffer *buffer,
                               const Tlps_Type *type,
                               Tlps_Bool *first)
{
    Tlps_TypeInfo info = {0};

    if (!type_info(type, &info))
    {
        return 0;
    }
    if (info.kind == TLPS_TYPE_ALIAS && info.underlying != NULL)
    {
        Tlps_TypeInfo underlying_info = {0};

        if (type_info(info.underlying, &underlying_info) &&
            underlying_info.kind == TLPS_TYPE_UNION)
        {
            return append_union_labels(buffer, info.underlying, first);
        }
    }
    if (info.kind == TLPS_TYPE_UNION)
    {
        for (size_t index = 0u; index < info.branch_count; ++index)
        {
            const Tlps_Type *branch = NULL;

            if (Tlps_Type_BranchAt(type, index, &branch) != TLPS_STATUS_OK ||
                !append_union_labels(buffer, branch, first))
            {
                return 0;
            }
        }
        return 1;
    }
    /* Discriminator branch labels are named leaves only. */
    if (info.name.length == 0u)
    {
        return 1;
    }
    if (*first == TLPS_FALSE && !buffer_append_char(buffer, ','))
    {
        return 0;
    }
    *first = TLPS_FALSE;
    return append_json_string(buffer, info.name);
}

static int append_declaration_records(TextBuffer *buffer, const Tlps_Document *document)
{
    size_t count;

    if (Tlps_Document_DeclarationCount(document, &count) != TLPS_STATUS_OK)
    {
        return 0;
    }
    for (size_t index = 0u; index < count; ++index)
    {
        const Tlps_Declaration *declaration = NULL;
        Tlps_DeclarationInfo info = {0};
        Tlps_Bool first = TLPS_TRUE;

        if (Tlps_Document_DeclarationAt(document, index, &declaration) != TLPS_STATUS_OK)
        {
            return 0;
        }
        info.struct_size = (uint32_t)sizeof(info);
        if (Tlps_Declaration_GetInfo(declaration, &info) != TLPS_STATUS_OK ||
            !buffer_append_format(buffer, "declaration\t/declarations/%zu\t{", index) ||
            !append_size_field(buffer, "index", info.index, &first) ||
            !append_string_field(buffer,
                                 "kind",
                                 (Tlps_TextView){declaration_kind_name(info.kind),
                                                 strlen(declaration_kind_name(info.kind))},
                                 &first) ||
            !append_string_field(buffer, "name", info.name, &first))
        {
            return 0;
        }
        if (info.declared_type != NULL)
        {
            if (!append_type_field(buffer, "declared_type", info.declared_type, &first))
            {
                return 0;
            }
        }
        else if (info.kind != TLPS_DECLARATION_DEFAULT &&
                 (!append_key(buffer, "declared_type", &first) ||
                  !buffer_append_text(buffer, "null")))
        {
            return 0;
        }
        if (info.resolved_type != NULL)
        {
            if (!append_type_field(buffer, "inferred_type", info.resolved_type, &first))
            {
                return 0;
            }
        }
        else if (info.kind != TLPS_DECLARATION_DEFAULT &&
                 (!append_key(buffer, "inferred_type", &first) ||
                  !buffer_append_text(buffer, "null")))
        {
            return 0;
        }
        if (!append_key(buffer, "dependencies", &first) || !buffer_append_char(buffer, '['))
        {
            return 0;
        }
        for (size_t dependency_index = 0u; dependency_index < info.dependency_count;
             ++dependency_index)
        {
            Tlps_TextView dependency = {0};

            if (Tlps_Declaration_DependencyAt(declaration, dependency_index, &dependency) !=
                TLPS_STATUS_OK)
            {
                return 0;
            }
            if (dependency_index != 0u && !buffer_append_char(buffer, ','))
            {
                return 0;
            }
            if (!append_json_string(buffer, dependency))
            {
                return 0;
            }
        }
        if (!buffer_append_char(buffer, ']'))
        {
            return 0;
        }
        if (info.reference.length != 0u && info.kind == TLPS_DECLARATION_CONST &&
            !append_string_field(buffer, "reference", info.reference, &first))
        {
            return 0;
        }
        if (info.kind == TLPS_DECLARATION_CONST && info.value != NULL)
        {
            if (!append_key(buffer, "value_path", &first) ||
                !buffer_append_char(buffer, '"') ||
                !buffer_append_text(buffer, "/values") ||
                !append_path_segment(buffer, info.name) ||
                !buffer_append_char(buffer, '"'))
            {
                return 0;
            }
        }
        if (!buffer_append_text(buffer, "}\n"))
        {
            return 0;
        }
        if (info.kind == TLPS_DECLARATION_CONST && info.value != NULL)
        {
            TextBuffer path = {0};

            if (!buffer_append_text(&path, "/values") ||
                !append_path_segment(&path, info.name) ||
                !append_value_records(buffer, info.value, path.data, 0u))
            {
                buffer_release(&path);
                return 0;
            }
            buffer_release(&path);
        }
    }
    return 1;
}

static int make_semantic_dump(const Tlps_Document *document, TextBuffer *output)
{
    Tlps_TextView default_name = {0};
    Tlps_Bool default_present = TLPS_FALSE;
    const Tlps_Schema *schema = NULL;
    Tlps_Bool first = TLPS_TRUE;

    if (document == NULL || output == NULL || Tlps_Document_Schema(document, &schema) !=
                                                        TLPS_STATUS_OK ||
        Tlps_Document_DefaultName(document, &default_name, &default_present) !=
            TLPS_STATUS_OK ||
        !buffer_append_text(output, "document\t\t{") ||
        !append_string_field(output,
                             "version",
                             (Tlps_TextView){"v0.3.0", 6u},
                             &first) ||
        !append_string_field(output,
                             "root_kind",
                             (Tlps_TextView){"object", 6u},
                             &first) ||
        !append_names_array(output, "constants", document, &first) ||
        !append_key(output, "default", &first))
    {
        return 0;
    }
    if (default_present == TLPS_TRUE)
    {
        if (!append_json_string(output, default_name))
        {
            return 0;
        }
    }
    else if (!buffer_append_text(output, "null"))
    {
        return 0;
    }
    if (!buffer_append_text(output, "}\n") || !append_schema_records(output, schema) ||
        !append_declaration_records(output, document))
    {
        return 0;
    }
    return 1;
}

static Tlps_Status parse_input(const char *path,
                               const Tlps_Limits *limits,
                               Tlps_Context **out_context,
                               Tlps_Document **out_document,
                               Tlps_DiagnosticList **out_diagnostics)
{
    Tlps_FileContents file = {0};
    Tlps_Allocator allocator;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_Status status;

    if (out_context == NULL || out_document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_context = NULL;
    *out_document = NULL;
    if (out_diagnostics != NULL)
    {
        *out_diagnostics = NULL;
    }
    status = tlps_read_file(path, &file);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (Tlps_Allocator_Init(&allocator) != TLPS_STATUS_OK ||
        Tlps_ContextOptions_Init(&context_options) != TLPS_STATUS_OK ||
        Tlps_ParseOptions_Init(&parse_options) != TLPS_STATUS_OK)
    {
        tlps_release_file(&file);
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    context_options.allocator = &allocator;
    if (Tlps_Context_Create(&context_options, out_context) != TLPS_STATUS_OK)
    {
        tlps_release_file(&file);
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    parse_options.limits = limits;
    status = Tlps_Document_ParseMemory(*out_context,
                                       (Tlps_ByteView){(const uint8_t *)file.data,
                                                       file.length},
                                       &parse_options,
                                       out_document,
                                       out_diagnostics);
    tlps_release_file(&file);
    return status;
}

static void release_parse(Tlps_Context **context,
                          Tlps_Document **document,
                          Tlps_DiagnosticList **diagnostics)
{
    if (diagnostics != NULL && *diagnostics != NULL)
    {
        (void)Tlps_DiagnosticList_Release(*diagnostics);
        *diagnostics = NULL;
    }
    if (document != NULL && *document != NULL)
    {
        (void)Tlps_Document_Release(*document);
        *document = NULL;
    }
    if (context != NULL && *context != NULL)
    {
        (void)Tlps_Context_Release(*context);
        *context = NULL;
    }
}

static int semantic_text_matches(const TextBuffer *actual,
                                 const Tlps_FileContents *expected)
{
    if (actual == NULL || expected == NULL ||
        (actual->length != 0u && actual->data == NULL) ||
        (expected->length != 0u && expected->data == NULL))
    {
        return 0;
    }
    if (actual->length == expected->length &&
        (actual->length == 0u || memcmp(actual->data, expected->data, actual->length) == 0))
    {
        return 1;
    }
    return 0;
}

int tlps_spec_compare_values_file(const char *input_path, const char *expected_path)
{
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    Tlps_FileContents expected = {0};
    TextBuffer actual = {0};
    Tlps_Status status;
    int result = 0;

    status = parse_input(input_path, NULL, &context, &document, &diagnostics);
    if (status != TLPS_STATUS_OK || document == NULL || diagnostics != NULL ||
        tlps_read_file(expected_path, &expected) != TLPS_STATUS_OK ||
        !make_semantic_dump(document, &actual) || !semantic_text_matches(&actual, &expected))
    {
        goto cleanup;
    }
    result = 1;

cleanup:
    tlps_release_file(&expected);
    buffer_release(&actual);
    release_parse(&context, &document, &diagnostics);
    return result;
}

static Tlps_DiagnosticCode category_code(const char *category)
{
    if (category == NULL)
    {
        return 0;
    }
    if (strcmp(category, "bom") == 0)
        return TLPS_DIAGNOSTIC_BOM;
    if (strcmp(category, "unknown-escape") == 0)
        return TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE;
    if (strcmp(category, "invalid-numeric-escape") == 0)
        return TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE;
    if (strcmp(category, "non-scalar-escape") == 0)
        return TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE;
    if (strcmp(category, "unescaped-control") == 0)
        return TLPS_DIAGNOSTIC_UNESCAPED_CONTROL;
    if (strcmp(category, "unterminated-string") == 0)
        return TLPS_DIAGNOSTIC_UNTERMINATED_STRING;
    if (strcmp(category, "unterminated-comment") == 0)
        return TLPS_DIAGNOSTIC_UNTERMINATED_COMMENT;
    if (strcmp(category, "invalid-number") == 0)
        return TLPS_DIAGNOSTIC_INVALID_NUMBER;
    if (strcmp(category, "duplicate-declaration") == 0)
        return TLPS_DIAGNOSTIC_DUPLICATE_DECLARATION;
    if (strcmp(category, "duplicate-field") == 0)
        return TLPS_DIAGNOSTIC_DUPLICATE_FIELD;
    if (strcmp(category, "duplicate-key") == 0)
        return TLPS_DIAGNOSTIC_DUPLICATE_KEY;
    if (strcmp(category, "duplicate-union-branch") == 0)
        return TLPS_DIAGNOSTIC_DUPLICATE_UNION_BRANCH;
    if (strcmp(category, "struct-const-conflict") == 0)
        return TLPS_DIAGNOSTIC_STRUCT_CONST_CONFLICT;
    if (strcmp(category, "unknown-type") == 0)
        return TLPS_DIAGNOSTIC_UNKNOWN_TYPE;
    if (strcmp(category, "unknown-struct") == 0)
        return TLPS_DIAGNOSTIC_UNKNOWN_STRUCT;
    if (strcmp(category, "forward-reference") == 0)
        return TLPS_DIAGNOSTIC_UNKNOWN_REFERENCE;
    if (strcmp(category, "default-target") == 0 ||
        strcmp(category, "default-not-final") == 0)
        return TLPS_DIAGNOSTIC_DEFAULT_TARGET;
    if (strcmp(category, "reserved-name") == 0)
        return TLPS_DIAGNOSTIC_RESERVED_NAME;
    if (strcmp(category, "empty-inference") == 0)
        return TLPS_DIAGNOSTIC_EMPTY_INFERENCE;
    if (strcmp(category, "type-arity") == 0)
        return TLPS_DIAGNOSTIC_TYPE_ARITY;
    if (strcmp(category, "type-mismatch") == 0)
        return TLPS_DIAGNOSTIC_TYPE_MISMATCH;
    if (strcmp(category, "numeric-range") == 0)
        return TLPS_DIAGNOSTIC_NUMERIC_RANGE;
    if (strcmp(category, "missing-required-field") == 0)
        return TLPS_DIAGNOSTIC_MISSING_REQUIRED_FIELD;
    if (strcmp(category, "enum-value-mismatch") == 0)
        return TLPS_DIAGNOSTIC_ENUM;
    if (strcmp(category, "ambiguous-type") == 0)
        return TLPS_DIAGNOSTIC_UNION_AMBIGUOUS;
    if (strcmp(category, "discriminator-mismatch") == 0 ||
        strcmp(category, "unknown-discriminator") == 0 ||
        strcmp(category, "invalid-discriminator") == 0)
        return TLPS_DIAGNOSTIC_DISCRIMINATOR;
    if (strcmp(category, "invalid-optional") == 0 ||
        strcmp(category, "invalid-optional-default") == 0)
        return TLPS_DIAGNOSTIC_INVALID_OPTIONAL;
    if (strcmp(category, "unknown-field") == 0)
        return TLPS_DIAGNOSTIC_INVALID_OBJECT_KEY;
    if (strcmp(category, "resource-limit") == 0)
        return TLPS_DIAGNOSTIC_LIMIT;
    return 0;
}

static int related_matches(const Tlps_ExpectedError *expected,
                           const Tlps_Diagnostic *diagnostic,
                           uint32_t related_count)
{
    size_t index;

    if (expected == NULL || expected->has_related == TLPS_FALSE)
    {
        return 1;
    }
    if (diagnostic == NULL || (size_t)related_count != expected->related_count)
    {
        return 0;
    }
    for (index = 0u; index < expected->related_count; ++index)
    {
        Tlps_RelatedSpan related = {0};
        const Tlps_ExpectedRelatedSpan *want = &expected->related[index];

        related.struct_size = (uint32_t)sizeof(related);
        if (Tlps_Diagnostic_GetRelated(diagnostic, index, &related) !=
                TLPS_STATUS_OK ||
            related.span.start.byte_offset != want->offset ||
            related.span.end.byte_offset != want->end_offset ||
            related.span.start.line != want->line ||
            related.span.end.line != want->end_line ||
            related.span.start.column != want->column ||
            related.span.end.column != want->end_column ||
            !text_equal(related.label, want->label))
        {
            return 0;
        }
    }
    return 1;
}

static int error_matches(const Tlps_ExpectedError *expected,
                         const Tlps_Diagnostic *diagnostic,
                         const Tlps_DiagnosticInfo *actual)
{
    Tlps_DiagnosticCode expected_category_code;

    if (expected == NULL || actual == NULL || actual->severity != TLPS_DIAGNOSTIC_ERROR ||
        !expected->has_offset || !expected->has_line || !expected->has_column ||
        actual->primary_span.start.byte_offset != expected->offset ||
        actual->primary_span.start.line != expected->line ||
        actual->primary_span.start.column != expected->column)
    {
        return 0;
    }
    if (expected->has_end_offset == TLPS_TRUE &&
        (actual->primary_span.end.byte_offset != expected->end_offset ||
         actual->primary_span.end.line != expected->end_line ||
         actual->primary_span.end.column != expected->end_column))
    {
        return 0;
    }
    if (expected->path != NULL && !text_equal(actual->path, expected->path))
    {
        return 0;
    }
    if (expected->has_code == TLPS_TRUE && actual->code != expected->code)
    {
        return 0;
    }
    expected_category_code = category_code(expected->category);
    if (expected->has_code == TLPS_FALSE && expected_category_code != 0 &&
        expected_category_code != actual->code &&
        !(expected_category_code == TLPS_DIAGNOSTIC_LIMIT &&
          actual->code >= TLPS_DIAGNOSTIC_LIMIT &&
          actual->code <= TLPS_DIAGNOSTIC_REFERENCE_LIMIT))
    {
        return 0;
    }
    if (expected->has_phase == TLPS_TRUE && actual->phase != expected->phase)
    {
        return 0;
    }
    return related_matches(expected, diagnostic, actual->related_count);
}

int tlps_spec_compare_error_file(const char *input_path, const char *expected_path)
{
    Tlps_ExpectedError expected = {0};
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo actual = {0};
    size_t count = 0u;
    Tlps_Status status;
    int result = 0;

    if (tlps_load_expected_error(expected_path, &expected) != TLPS_STATUS_OK)
    {
        return 0;
    }
    status = parse_input(input_path, NULL, &context, &document, &diagnostics);
    if (status == TLPS_STATUS_OK || status == TLPS_STATUS_INTERNAL_ERROR ||
        status == TLPS_STATUS_OUT_OF_MEMORY || diagnostics == NULL ||
        Tlps_DiagnosticList_Count(diagnostics, &count) != TLPS_STATUS_OK || count == 0u ||
        Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    actual.struct_size = (uint32_t)sizeof(actual);
    if (Tlps_Diagnostic_GetInfo(diagnostic, &actual) != TLPS_STATUS_OK ||
        !error_matches(&expected, diagnostic, &actual))
    {
        goto cleanup;
    }
    result = 1;

cleanup:
    tlps_expected_error_release(&expected);
    release_parse(&context, &document, &diagnostics);
    return result;
}

static int compare_error_file_with_limits(const char *input_path,
                                          const char *expected_path,
                                          const Tlps_Limits *limits);

int tlps_spec_compare_limits_fixture(const Tlps_Fixture *fixture)
{
    Tlps_Limits limits;

    if (fixture == NULL || tlps_load_limits(fixture->limits_path, &limits) != TLPS_STATUS_OK)
    {
        return 0;
    }
    if (fixture->values_path != NULL)
    {
        Tlps_Context *context = NULL;
        Tlps_Document *document = NULL;
        Tlps_DiagnosticList *diagnostics = NULL;
        TextBuffer actual = {0};
        Tlps_FileContents expected = {0};
        Tlps_Status status = parse_input(fixture->input_path,
                                         &limits,
                                         &context,
                                         &document,
                                         &diagnostics);
        int result = status == TLPS_STATUS_OK && document != NULL && diagnostics == NULL &&
                     tlps_read_file(fixture->values_path, &expected) == TLPS_STATUS_OK &&
                     make_semantic_dump(document, &actual) &&
                     semantic_text_matches(&actual, &expected);

        tlps_release_file(&expected);
        buffer_release(&actual);
        release_parse(&context, &document, &diagnostics);
        return result;
    }
    return compare_error_file_with_limits(fixture->input_path,
                                          fixture->error_path,
                                          &limits);
}

static int compare_error_file_with_limits(const char *input_path,
                                          const char *expected_path,
                                          const Tlps_Limits *limits)
{
    Tlps_ExpectedError expected = {0};
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo actual = {0};
    size_t count = 0u;
    Tlps_Status status;
    int result = 0;

    if (tlps_load_expected_error(expected_path, &expected) != TLPS_STATUS_OK)
    {
        return 0;
    }
    status = parse_input(input_path, limits, &context, &document, &diagnostics);
    if (status == TLPS_STATUS_OK || status == TLPS_STATUS_INTERNAL_ERROR ||
        status == TLPS_STATUS_OUT_OF_MEMORY || diagnostics == NULL ||
        Tlps_DiagnosticList_Count(diagnostics, &count) != TLPS_STATUS_OK || count == 0u ||
        Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic) != TLPS_STATUS_OK)
    {
        goto cleanup;
    }
    actual.struct_size = (uint32_t)sizeof(actual);
    if (Tlps_Diagnostic_GetInfo(diagnostic, &actual) == TLPS_STATUS_OK &&
        error_matches(&expected, diagnostic, &actual))
    {
        result = 1;
    }

cleanup:
    tlps_expected_error_release(&expected);
    release_parse(&context, &document, &diagnostics);
    return result;
}

#ifndef TLPS_SPEC_RUNNER_LIBRARY_ONLY
static int run_fixture_set(const Tlps_FixtureSet *set,
                           int (*run_one)(const Tlps_Fixture *fixture),
                           const char *label)
{
    size_t index;
    int result = 1;

    if (set == NULL || run_one == NULL || set->count == 0u)
    {
        return 0;
    }
    if (tlps_fixture_set_report(set, stdout) != TLPS_STATUS_OK)
    {
        return 0;
    }
    for (index = 0u; index < set->count; ++index)
    {
        if (!run_one(&set->items[index]))
        {
            fprintf(stderr, "%s fixture failed: %s\n", label, set->items[index].identity);
            result = 0;
        }
    }
    return result;
}
#endif

int tlps_spec_compare_canonical_fixture(const Tlps_Fixture *fixture)
{
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_Document *reparsed = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    Tlps_EncodeOptions options = {0};
    Tlps_EncodedBuffer *encoded = NULL;
    Tlps_EncodedBuffer *second = NULL;
    Tlps_ByteView output = {0};
    Tlps_ByteView second_output = {0};
    Tlps_FileContents expected_output = {0};
    int result = 0;

    if (tlps_read_file(fixture->output_path, &expected_output) != TLPS_STATUS_OK ||
        !tlps_spec_compare_values_file(fixture->input_path, fixture->values_path) ||
        parse_input(fixture->input_path, NULL, &context, &document, &diagnostics) !=
            TLPS_STATUS_OK ||
        document == NULL || diagnostics != NULL ||
        Tlps_EncodeOptions_Init(&options) != TLPS_STATUS_OK ||
        Tlps_Document_EncodeOwned(document, &options, &encoded) != TLPS_STATUS_OK ||
        Tlps_EncodedBuffer_Data(encoded, &output) != TLPS_STATUS_OK ||
        output.length != expected_output.length ||
        (output.length != 0u && memcmp(output.data, expected_output.data, output.length) != 0) ||
        Tlps_Document_ParseMemory(context,
                                  output,
                                  &(Tlps_ParseOptions){sizeof(Tlps_ParseOptions), 0u, NULL},
                                  &reparsed,
                                  NULL) != TLPS_STATUS_OK ||
        Tlps_Document_EncodeOwned(reparsed, &options, &second) != TLPS_STATUS_OK ||
        Tlps_EncodedBuffer_Data(second, &second_output) != TLPS_STATUS_OK ||
        second_output.length != output.length ||
        (output.length != 0u && memcmp(second_output.data, output.data, output.length) != 0))
    {
        goto cleanup;
    }
    result = 1;

cleanup:
    tlps_release_file(&expected_output);
    if (second != NULL)
    {
        (void)Tlps_EncodedBuffer_Release(second);
    }
    if (encoded != NULL)
    {
        (void)Tlps_EncodedBuffer_Release(encoded);
    }
    release_parse(NULL, &reparsed, NULL);
    release_parse(NULL, &document, &diagnostics);
    release_parse(&context, NULL, NULL);
    return result;
}

#ifndef TLPS_SPEC_RUNNER_LIBRARY_ONLY
int tlps_spec_run_valid(const Tlps_FixtureSet *set)
{
    return run_fixture_set(set, tlps_spec_valid_case, "valid");
}

int tlps_spec_run_invalid(const Tlps_FixtureSet *set)
{
    return run_fixture_set(set, tlps_spec_invalid_case, "invalid");
}

int tlps_spec_run_canonical(const Tlps_FixtureSet *set)
{
    return run_fixture_set(set, tlps_spec_canonical_case, "canonical");
}

int tlps_spec_run_limits(const Tlps_FixtureSet *set)
{
    return run_fixture_set(set, tlps_spec_limits_case, "limits");
}

int main(void)
{
    Tlps_FixtureSet valid = {0};
    Tlps_FixtureSet invalid = {0};
    Tlps_FixtureSet canonical = {0};
    Tlps_FixtureSet limits = {0};
    int result = 1;

    if (tlps_discover_fixtures(TLPS_SPEC_VALID_ROOT,
                               TLPS_SPEC_VALID,
                               &valid) != TLPS_STATUS_OK ||
        tlps_discover_fixtures(TLPS_SPEC_INVALID_ROOT,
                               TLPS_SPEC_INVALID,
                               &invalid) != TLPS_STATUS_OK ||
        tlps_discover_fixtures(TLPS_SPEC_CANONICAL_ROOT,
                               TLPS_SPEC_CANONICAL,
                               &canonical) != TLPS_STATUS_OK ||
        tlps_discover_fixtures(TLPS_SPEC_LIMITS_ROOT,
                               TLPS_SPEC_LIMITS,
                               &limits) != TLPS_STATUS_OK)
    {
        (void)fprintf(stderr,
                      "spec runner: fixture discovery failed; see the case and companion path above\n");
        goto cleanup;
    }
    if (!tlps_spec_run_valid(&valid) || !tlps_spec_run_invalid(&invalid) ||
        !tlps_spec_run_canonical(&canonical) || !tlps_spec_run_limits(&limits))
    {
        goto cleanup;
    }
    result = 0;

cleanup:
    tlps_fixture_set_release(&valid);
    tlps_fixture_set_release(&invalid);
    tlps_fixture_set_release(&canonical);
    tlps_fixture_set_release(&limits);
    return result;
}
#endif
