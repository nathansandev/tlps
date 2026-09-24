#include "internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_EncodedBuffer *encoded_registry;

static void register_encoded(Tlps_EncodedBuffer *buffer)
{
    tlps_registry_lock();
    buffer->registry_next = encoded_registry;
    encoded_registry = buffer;
    tlps_registry_unlock();
}

static void unregister_encoded(Tlps_EncodedBuffer *buffer)
{
    Tlps_EncodedBuffer **cursor = &encoded_registry;

    tlps_registry_lock();
    while (*cursor != NULL && *cursor != buffer)
    {
        cursor = &(*cursor)->registry_next;
    }
    if (*cursor == buffer)
    {
        *cursor = buffer->registry_next;
    }
    tlps_registry_unlock();
}

static Tlps_Bool encoded_valid(const Tlps_EncodedBuffer *buffer)
{
    Tlps_EncodedBuffer *current;
    Tlps_Bool valid = TLPS_FALSE;

    tlps_registry_lock();
    current = encoded_registry;
    while (current != NULL)
    {
        if (current == buffer)
        {
            valid = current->magic == TLPS_ENCODED_BUFFER_MAGIC ? TLPS_TRUE
                                                               : TLPS_FALSE;
            break;
        }
        current = current->registry_next;
    }
    tlps_registry_unlock();
    return valid;
}

typedef struct EncodeWriter
{
    uint8_t *data;
    size_t capacity;
    size_t length;
    uint64_t max_output;
    Tlps_Status status;
    const Tlps_Limits *limits;
    const Tlps_Document *document;
} EncodeWriter;

static void writer_fail(EncodeWriter *writer, Tlps_Status status)
{
    if (writer != NULL && writer->status == TLPS_STATUS_OK)
    {
        writer->status = status;
    }
}

static void writer_append_bytes(EncodeWriter *writer,
                                const void *bytes,
                                size_t length)
{
    size_t new_length;

    if (writer == NULL || writer->status != TLPS_STATUS_OK)
    {
        return;
    }
    if (length == 0u)
    {
        return;
    }
    if (bytes == NULL)
    {
        writer_fail(writer, TLPS_STATUS_INTERNAL_ERROR);
        return;
    }
    if (writer->max_output != 0u &&
        ((uint64_t)writer->length > writer->max_output ||
         (uint64_t)length > writer->max_output - (uint64_t)writer->length))
    {
        writer_fail(writer, TLPS_STATUS_LIMIT_EXCEEDED);
        return;
    }
    if (tlps_size_add(writer->length, length, &new_length) != TLPS_STATUS_OK)
    {
        writer_fail(writer, TLPS_STATUS_OVERFLOW);
        return;
    }
    if (writer->data != NULL)
    {
        if (new_length > writer->capacity)
        {
            writer_fail(writer, TLPS_STATUS_BUFFER_TOO_SMALL);
            return;
        }
        memcpy(writer->data + writer->length, bytes, length);
    }
    writer->length = new_length;
}

static void writer_append_cstr(EncodeWriter *writer, const char *text)
{
    if (text == NULL)
    {
        return;
    }
    writer_append_bytes(writer, text, strlen(text));
}

static void writer_append_view(EncodeWriter *writer, Tlps_TextView text)
{
    if (text.length == 0u)
    {
        return;
    }
    writer_append_bytes(writer, text.data, text.length);
}

static void writer_append_byte(EncodeWriter *writer, uint8_t value)
{
    writer_append_bytes(writer, &value, 1u);
}

static Tlps_Bool is_ident_start(unsigned char value)
{
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
                   value == '_'
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool is_ident_continue(unsigned char value)
{
    return is_ident_start(value) == TLPS_TRUE ||
                   (value >= '0' && value <= '9')
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool is_identifier(Tlps_TextView text)
{
    if (text.length == 0u || text.data == NULL)
    {
        return TLPS_FALSE;
    }
    if (is_ident_start((unsigned char)text.data[0]) == TLPS_FALSE)
    {
        return TLPS_FALSE;
    }
    for (size_t index = 1u; index < text.length; ++index)
    {
        if (is_ident_continue((unsigned char)text.data[index]) == TLPS_FALSE)
        {
            return TLPS_FALSE;
        }
    }
    return TLPS_TRUE;
}

static Tlps_Bool is_reserved_word(Tlps_TextView text)
{
    static const char *const words[] = {
        "const", "struct", "type", "enum", "default", "true", "false", "null"};

    for (size_t index = 0u; index < sizeof(words) / sizeof(words[0]); ++index)
    {
        Tlps_TextView word = {words[index], strlen(words[index])};
        if (text.length == word.length &&
            memcmp(text.data, word.data, word.length) == 0)
        {
            return TLPS_TRUE;
        }
    }
    return TLPS_FALSE;
}

static void append_quoted_string(EncodeWriter *writer,
                                 Tlps_TextView text,
                                 Tlps_Bool escape_controls_as_hex)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t index = 0u;

    writer_append_byte(writer, (uint8_t)'"');
    while (index < text.length)
    {
        unsigned char value = (unsigned char)text.data[index];
        if (value == '"')
        {
            writer_append_cstr(writer, "\\\"");
            ++index;
        }
        else if (value == '\\')
        {
            writer_append_cstr(writer, "\\\\");
            ++index;
        }
        else if (value == '\b')
        {
            writer_append_cstr(writer, "\\b");
            ++index;
        }
        else if (value == '\f')
        {
            writer_append_cstr(writer, "\\f");
            ++index;
        }
        else if (value == '\n')
        {
            writer_append_cstr(writer, "\\n");
            ++index;
        }
        else if (value == '\r')
        {
            writer_append_cstr(writer, "\\r");
            ++index;
        }
        else if (value == '\t')
        {
            writer_append_cstr(writer, "\\t");
            ++index;
        }
        else if (value < 0x20u)
        {
            char escape[7];
            escape[0] = '\\';
            if (escape_controls_as_hex == TLPS_TRUE)
            {
                escape[1] = 'x';
                escape[2] = hex[(value >> 4) & 0x0fu];
                escape[3] = hex[value & 0x0fu];
                escape[4] = '\0';
            }
            else
            {
                escape[1] = 'u';
                escape[2] = '0';
                escape[3] = '0';
                escape[4] = hex[(value >> 4) & 0x0fu];
                escape[5] = hex[value & 0x0fu];
                escape[6] = '\0';
            }
            writer_append_cstr(writer, escape);
            ++index;
        }
        else if (value < 0x80u)
        {
            writer_append_byte(writer, value);
            ++index;
        }
        else
        {
             /* Preserve validated UTF-8 bytes without re-encoding. */
            size_t width = 1u;
            if ((value & 0xE0u) == 0xC0u)
            {
                width = 2u;
            }
            else if ((value & 0xF0u) == 0xE0u)
            {
                width = 3u;
            }
            else if ((value & 0xF8u) == 0xF0u)
            {
                width = 4u;
            }
            if (width > text.length - index)
            {
                writer_fail(writer, TLPS_STATUS_INVALID_INPUT);
                return;
            }
            writer_append_bytes(writer, text.data + index, width);
            index += width;
        }
    }
    writer_append_byte(writer, (uint8_t)'"');
}

static void append_object_key(EncodeWriter *writer, Tlps_TextView key)
{
    if (is_identifier(key) == TLPS_TRUE && is_reserved_word(key) == TLPS_FALSE)
    {
        writer_append_view(writer, key);
        return;
    }
    append_quoted_string(writer, key, TLPS_TRUE);
}

static void append_type(EncodeWriter *writer, const Tlps_SemanticType *type);
static void append_value(EncodeWriter *writer, const Tlps_SemanticValue *value);

static Tlps_TypeKind numeric_kind(const Tlps_SemanticType *type)
{
    while (type != NULL && type->kind == TLPS_TYPE_ALIAS)
    {
        type = type->underlying != NULL ? type->underlying : type->alias;
    }
    return type == NULL ? (Tlps_TypeKind)0 : type->kind;
}

static const char *type_kind_name_fallback(Tlps_TypeKind kind)
{
    switch (kind)
    {
    case TLPS_TYPE_ANY:
        return "any";
    case TLPS_TYPE_NULL:
        return "null";
    case TLPS_TYPE_BOOL:
        return "bool";
    case TLPS_TYPE_STRING:
        return "string";
    case TLPS_TYPE_NUMBER:
        return "number";
    case TLPS_TYPE_INT8:
        return "int8";
    case TLPS_TYPE_INT16:
        return "int16";
    case TLPS_TYPE_INT32:
        return "int32";
    case TLPS_TYPE_INT64:
        return "int64";
    case TLPS_TYPE_UINT8:
        return "uint8";
    case TLPS_TYPE_UINT16:
        return "uint16";
    case TLPS_TYPE_UINT32:
        return "uint32";
    case TLPS_TYPE_UINT64:
        return "uint64";
    case TLPS_TYPE_FLOAT32:
        return "float32";
    case TLPS_TYPE_FLOAT64:
        return "float64";
    default:
        return "any";
    }
}

static void append_type(EncodeWriter *writer, const Tlps_SemanticType *type)
{
    if (writer == NULL || writer->status != TLPS_STATUS_OK)
    {
        return;
    }
    if (type == NULL)
    {
        return;
    }
    if (type->kind == TLPS_TYPE_ALIAS || type->kind == TLPS_TYPE_ENUM ||
        type->kind == TLPS_TYPE_STRUCT ||
        (type->kind == TLPS_TYPE_UNION && type->name.length != 0u))
    {
        writer_append_view(writer, type->name);
        return;
    }
    if (type->kind == TLPS_TYPE_UNION)
    {
        for (size_t index = 0u; index < type->branch_count; ++index)
        {
            if (index != 0u)
            {
                writer_append_cstr(writer, " | ");
            }
            append_type(writer, type->branches[index]);
        }
        return;
    }
    if (type->argument_count == 0u)
    {
        if (type->identity.length != 0u)
        {
            writer_append_view(writer, type->identity);
        }
        else if (type->name.length != 0u)
        {
            writer_append_view(writer, type->name);
        }
        else
        {
            writer_append_cstr(writer, type_kind_name_fallback(type->kind));
        }
        return;
    }
    {
        const char *name = NULL;
        switch (type->kind)
        {
        case TLPS_TYPE_ARRAY:
            name = "array";
            break;
        case TLPS_TYPE_MAP:
            name = "map";
            break;
        case TLPS_TYPE_TUPLE:
            name = "tuple";
            break;
        case TLPS_TYPE_OPTIONAL:
            name = "optional";
            break;
        default:
            name = NULL;
            break;
        }
        if (name != NULL)
        {
            writer_append_cstr(writer, name);
        }
        else if (type->name.length != 0u)
        {
            writer_append_view(writer, type->name);
        }
        writer_append_byte(writer, (uint8_t)'<');
        for (size_t index = 0u; index < type->argument_count; ++index)
        {
            if (index != 0u)
            {
                writer_append_cstr(writer, ", ");
            }
            append_type(writer, type->arguments[index]);
        }
        writer_append_byte(writer, (uint8_t)'>');
    }
}

static void append_value(EncodeWriter *writer, const Tlps_SemanticValue *value)
{
    Tlps_TypeKind kind;

    if (writer == NULL || writer->status != TLPS_STATUS_OK)
    {
        return;
    }
    if (value == NULL)
    {
        writer_append_cstr(writer, "null");
        return;
    }
    if (value->reference.length != 0u)
    {
        writer_append_view(writer, value->reference);
        return;
    }
    switch (value->category)
    {
    case TLPS_VALUE_NULL:
        writer_append_cstr(writer, "null");
        break;
    case TLPS_VALUE_BOOL:
        writer_append_cstr(writer, value->boolean == TLPS_TRUE ? "true" : "false");
        break;
    case TLPS_VALUE_STRING:
        append_quoted_string(writer, value->string_value, TLPS_FALSE);
        break;
    case TLPS_VALUE_NUMBER:
        kind = numeric_kind(value->type);
        if (kind == TLPS_TYPE_FLOAT32 || kind == TLPS_TYPE_FLOAT64)
        {
            Tlps_Bool equal = TLPS_FALSE;
            Tlps_TextView zero = tlps_semantic_text("0");
            if (Tlps_Number_EqualWithLimits(value->raw_number,
                                            zero,
                                            writer->limits,
                                            &equal) == TLPS_STATUS_OK &&
                equal == TLPS_TRUE)
            {
                writer_append_cstr(writer, "0");
                break;
            }
        }
        writer_append_view(writer, value->raw_number);
        break;
    case TLPS_VALUE_ARRAY:
        writer_append_byte(writer, (uint8_t)'[');
        for (size_t index = 0u; index < value->child_count; ++index)
        {
            if (index != 0u)
            {
                writer_append_cstr(writer, ", ");
            }
            append_value(writer, value->children[index]);
        }
        writer_append_byte(writer, (uint8_t)']');
        break;
    case TLPS_VALUE_OBJECT:
        if (value->struct_name.length != 0u)
        {
            writer_append_view(writer, value->struct_name);
            if (value->forced == TLPS_TRUE)
            {
                writer_append_byte(writer, (uint8_t)'!');
            }
            writer_append_byte(writer, (uint8_t)'{');
            for (size_t index = 0u; index < value->entry_count; ++index)
            {
                Tlps_SemanticEntry *entry = value->entries[index];
                if (index != 0u)
                {
                    writer_append_cstr(writer, ", ");
                }
                append_object_key(writer, entry->key);
                writer_append_cstr(writer, " = ");
                append_value(writer, entry->value);
            }
            writer_append_byte(writer, (uint8_t)'}');
            break;
        }
        writer_append_byte(writer, (uint8_t)'{');
        if (value->discriminator.length != 0u)
        {
            append_quoted_string(writer,
                                 tlps_semantic_text("$type"),
                                 TLPS_FALSE);
            writer_append_cstr(writer, ": ");
            append_quoted_string(writer, value->discriminator, TLPS_FALSE);
        }
        for (size_t index = 0u; index < value->entry_count; ++index)
        {
            Tlps_SemanticEntry *entry = value->entries[index];
            if (index != 0u || value->discriminator.length != 0u)
            {
                writer_append_cstr(writer, ", ");
            }
            append_object_key(writer, entry->key);
            writer_append_cstr(writer, ": ");
            append_value(writer, entry->value);
        }
        writer_append_byte(writer, (uint8_t)'}');
        break;
    default:
        writer_fail(writer, TLPS_STATUS_INTERNAL_ERROR);
        break;
    }
}

static void append_struct_decl(EncodeWriter *writer,
                               const Tlps_SemanticDeclaration *declaration)
{
    Tlps_SemanticStruct *structure = declaration->structure;

    writer_append_cstr(writer, "struct ");
    writer_append_view(writer, declaration->name);
    writer_append_cstr(writer, " {\n");
    if (structure != NULL)
    {
        for (size_t index = 0u; index < structure->field_count; ++index)
        {
            Tlps_SemanticField *field = structure->fields[index];
            writer_append_cstr(writer, "    ");
            writer_append_view(writer, field->name);
            if (field->type != NULL)
            {
                writer_append_cstr(writer, ": ");
                append_type(writer, field->type);
            }
            if (field->default_value != NULL)
            {
                writer_append_cstr(writer, " = ");
                append_value(writer, field->default_value);
            }
            writer_append_cstr(writer, ";\n");
        }
    }
    writer_append_cstr(writer, "};\n");
}

static void append_enum_decl(EncodeWriter *writer,
                             const Tlps_SemanticDeclaration *declaration)
{
    Tlps_SemanticEnum *enumeration = declaration->enumeration;

    writer_append_cstr(writer, "enum ");
    writer_append_view(writer, declaration->name);
    writer_append_cstr(writer, ": ");
    if (enumeration != NULL && enumeration->underlying != NULL)
    {
        append_type(writer, enumeration->underlying);
    }
    writer_append_cstr(writer, " {\n");
    if (enumeration != NULL)
    {
        for (size_t index = 0u; index < enumeration->member_count; ++index)
        {
            Tlps_SemanticEnumMember *member = enumeration->members[index];
            writer_append_cstr(writer, "    ");
            writer_append_view(writer, member->name);
            writer_append_cstr(writer, " = ");
            append_value(writer, member->value);
            writer_append_cstr(writer, ";\n");
        }
    }
    writer_append_cstr(writer, "};\n");
}

static void append_declaration(EncodeWriter *writer,
                               const Tlps_SemanticDeclaration *declaration)
{
    if (declaration == NULL)
    {
        return;
    }
    switch (declaration->kind)
    {
    case TLPS_DECLARATION_CONST:
        writer_append_cstr(writer, "const ");
        writer_append_view(writer, declaration->name);
        if (declaration->declared_type != NULL)
        {
            writer_append_cstr(writer, ": ");
            append_type(writer, declaration->declared_type);
        }
        writer_append_cstr(writer, " = ");
        if (declaration->value != NULL &&
            declaration->value->reference.length != 0u &&
            declaration->dependency_count == 1u)
        {
            writer_append_view(writer, declaration->value->reference);
        }
        else
        {
            append_value(writer, declaration->value);
        }
        writer_append_cstr(writer, ";\n");
        break;
    case TLPS_DECLARATION_TYPE:
        writer_append_cstr(writer, "type ");
        writer_append_view(writer, declaration->name);
        writer_append_cstr(writer, " = ");
        append_type(writer, declaration->declared_type != NULL
                                ? declaration->declared_type
                                : declaration->alias);
        writer_append_cstr(writer, ";\n");
        break;
    case TLPS_DECLARATION_STRUCT:
        append_struct_decl(writer, declaration);
        break;
    case TLPS_DECLARATION_ENUM:
        append_enum_decl(writer, declaration);
        break;
    case TLPS_DECLARATION_DEFAULT:
        writer_append_cstr(writer, "default ");
        writer_append_view(writer, declaration->name);
        writer_append_cstr(writer, ";\n");
        break;
    default:
        writer_fail(writer, TLPS_STATUS_INTERNAL_ERROR);
        break;
    }
}

static Tlps_Status read_encode_options(const Tlps_EncodeOptions *options,
                                       const Tlps_Limits *document_limits,
                                       Tlps_EncodeOptions *out_options)
{
    Tlps_EncodeOptions defaults;

    memset(&defaults, 0, sizeof(defaults));
    defaults.struct_size = (uint32_t)sizeof(defaults);
    defaults.flags = TLPS_ENCODE_FLAG_INCLUDE_SCHEMA |
                     TLPS_ENCODE_FLAG_INCLUDE_DEFAULT;
    defaults.max_output_bytes =
        document_limits == NULL ? 0u : document_limits->max_output_bytes;
    if (out_options == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_options = defaults;
    if (options == NULL)
    {
        return TLPS_STATUS_OK;
    }
    if (options->struct_size != 0u &&
        options->struct_size < sizeof(uint32_t) * 2u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    {
        size_t copy = options->struct_size == 0u
                          ? sizeof(*options)
                          : (size_t)options->struct_size;
        if (copy > sizeof(*options))
        {
            copy = sizeof(*options);
        }
        memcpy(out_options, options, copy);
        out_options->struct_size = (uint32_t)sizeof(*out_options);
        if (out_options->max_output_bytes == 0u && document_limits != NULL)
        {
            out_options->max_output_bytes = document_limits->max_output_bytes;
        }
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status encode_document_into(const Tlps_Document *document,
                                        const Tlps_EncodeOptions *options,
                                        uint8_t *destination,
                                        size_t capacity,
                                        size_t *out_required)
{
    EncodeWriter writer;
    Tlps_EncodeOptions effective;
    Tlps_Status status;
    const Tlps_SemanticResult *semantic;

    if (out_required != NULL)
    {
        *out_required = 0u;
    }
    if (!tlps_document_valid(document) || document->semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (capacity != 0u && destination == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = read_encode_options(options, &document->limits, &effective);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    semantic = document->semantic;
    memset(&writer, 0, sizeof(writer));
    writer.limits = &document->limits;
    writer.document = document;
    writer.max_output = effective.max_output_bytes;
    /* Dry run for required size. */
    for (size_t index = 0u; index < semantic->declaration_count; ++index)
    {
        const Tlps_SemanticDeclaration *declaration =
            semantic->declarations[index];
        if ((effective.flags & TLPS_ENCODE_FLAG_INCLUDE_SCHEMA) == 0u &&
            declaration->kind != TLPS_DECLARATION_CONST &&
            declaration->kind != TLPS_DECLARATION_DEFAULT)
        {
            continue;
        }
        if ((effective.flags & TLPS_ENCODE_FLAG_INCLUDE_DEFAULT) == 0u &&
            declaration->kind == TLPS_DECLARATION_DEFAULT)
        {
            continue;
        }
        append_declaration(&writer, declaration);
        if (writer.status != TLPS_STATUS_OK)
        {
            return writer.status;
        }
    }
    if (out_required != NULL)
    {
        *out_required = writer.length;
    }
    if (destination == NULL || capacity < writer.length)
    {
        return destination == NULL && capacity == 0u
                   ? TLPS_STATUS_OK
                   : TLPS_STATUS_BUFFER_TOO_SMALL;
    }
    writer.data = destination;
    writer.capacity = capacity;
    writer.length = 0u;
    writer.status = TLPS_STATUS_OK;
    for (size_t index = 0u; index < semantic->declaration_count; ++index)
    {
        const Tlps_SemanticDeclaration *declaration =
            semantic->declarations[index];
        if ((effective.flags & TLPS_ENCODE_FLAG_INCLUDE_SCHEMA) == 0u &&
            declaration->kind != TLPS_DECLARATION_CONST &&
            declaration->kind != TLPS_DECLARATION_DEFAULT)
        {
            continue;
        }
        if ((effective.flags & TLPS_ENCODE_FLAG_INCLUDE_DEFAULT) == 0u &&
            declaration->kind == TLPS_DECLARATION_DEFAULT)
        {
            continue;
        }
        append_declaration(&writer, declaration);
        if (writer.status != TLPS_STATUS_OK)
        {
            return writer.status;
        }
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status encode_value_into(const Tlps_Value *value,
                                     const Tlps_EncodeOptions *options,
                                     uint8_t *destination,
                                     size_t capacity,
                                     size_t *out_required)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    const Tlps_Document *document;
    EncodeWriter writer;
    Tlps_EncodeOptions effective;
    Tlps_Status status;

    if (out_required != NULL)
    {
        *out_required = 0u;
    }
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    document = tlps_value_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (capacity != 0u && destination == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = read_encode_options(options, &document->limits, &effective);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    memset(&writer, 0, sizeof(writer));
    writer.limits = &document->limits;
    writer.document = document;
    writer.max_output = effective.max_output_bytes;
    append_value(&writer, semantic);
    if (writer.status != TLPS_STATUS_OK)
    {
        return writer.status;
    }
    if (out_required != NULL)
    {
        *out_required = writer.length;
    }
    if (destination == NULL || capacity < writer.length)
    {
        return destination == NULL && capacity == 0u
                   ? TLPS_STATUS_OK
                   : TLPS_STATUS_BUFFER_TOO_SMALL;
    }
    writer.data = destination;
    writer.capacity = capacity;
    writer.length = 0u;
    writer.status = TLPS_STATUS_OK;
    append_value(&writer, semantic);
    return writer.status;
}

Tlps_Status Tlps_EncodeOptions_Init(Tlps_EncodeOptions *options)
{
    if (options == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = (uint32_t)sizeof(*options);
    options->flags =
        TLPS_ENCODE_FLAG_INCLUDE_SCHEMA | TLPS_ENCODE_FLAG_INCLUDE_DEFAULT;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_EncodeCanonical(const Tlps_Document *document,
                                          const Tlps_EncodeOptions *options,
                                          uint8_t *destination,
                                          size_t capacity,
                                          size_t *out_required)
{
    return encode_document_into(document,
                                options,
                                destination,
                                capacity,
                                out_required);
}

Tlps_Status Tlps_Value_EncodeCanonical(const Tlps_Value *value,
                                       const Tlps_EncodeOptions *options,
                                       uint8_t *destination,
                                       size_t capacity,
                                       size_t *out_required)
{
    return encode_value_into(value, options, destination, capacity, out_required);
}

static Tlps_Status make_encoded_buffer(const Tlps_Allocator *allocator,
                                       const uint8_t *data,
                                       size_t length,
                                       Tlps_EncodedBuffer **out_buffer)
{
    Tlps_EncodedBuffer *buffer;
    Tlps_OwnedBuffer payload;
    Tlps_Status status;

    if (out_buffer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_buffer = NULL;
    status = tlps_owned_alloc(allocator, length, &payload);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (length != 0u)
    {
        memcpy(payload.data, data, length);
    }
    buffer = (Tlps_EncodedBuffer *)tlps_alloc_raw(allocator,
                                                  sizeof(*buffer),
                                                  tlps_default_alignment());
    if (buffer == NULL)
    {
        (void)tlps_owned_release(allocator, &payload);
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(buffer, 0, sizeof(*buffer));
    buffer->magic = TLPS_ENCODED_BUFFER_MAGIC;
    buffer->allocator = *allocator;
    buffer->payload = payload;
    register_encoded(buffer);
    *out_buffer = buffer;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Document_EncodeOwned(const Tlps_Document *document,
                                      const Tlps_EncodeOptions *options,
                                      Tlps_EncodedBuffer **out_buffer)
{
    size_t required = 0u;
    Tlps_Status status;
    uint8_t *temporary = NULL;

    if (out_buffer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_buffer = NULL;
    if (!tlps_document_valid(document))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    status = encode_document_into(document, options, NULL, 0u, &required);
    if (status != TLPS_STATUS_OK && status != TLPS_STATUS_BUFFER_TOO_SMALL)
    {
        return status;
    }
    if (required == 0u)
    {
        return make_encoded_buffer(&document->allocator, NULL, 0u, out_buffer);
    }
    temporary = (uint8_t *)tlps_alloc_raw(&document->allocator,
                                          required,
                                          tlps_default_alignment());
    if (temporary == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    status = encode_document_into(document, options, temporary, required, &required);
    if (status != TLPS_STATUS_OK)
    {
        tlps_dealloc_raw(&document->allocator,
                         temporary,
                         required,
                         tlps_default_alignment());
        return status;
    }
    status = make_encoded_buffer(&document->allocator,
                                 temporary,
                                 required,
                                 out_buffer);
    tlps_dealloc_raw(&document->allocator,
                     temporary,
                     required,
                     tlps_default_alignment());
    return status;
}

Tlps_Status Tlps_Value_EncodeOwned(const Tlps_Value *value,
                                   const Tlps_EncodeOptions *options,
                                   Tlps_EncodedBuffer **out_buffer)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    const Tlps_Document *document;
    size_t required = 0u;
    Tlps_Status status;
    uint8_t *temporary = NULL;

    if (out_buffer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_buffer = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    document = tlps_value_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    status = encode_value_into(value, options, NULL, 0u, &required);
    if (status != TLPS_STATUS_OK && status != TLPS_STATUS_BUFFER_TOO_SMALL)
    {
        return status;
    }
    if (required == 0u)
    {
        return make_encoded_buffer(&document->allocator, NULL, 0u, out_buffer);
    }
    temporary = (uint8_t *)tlps_alloc_raw(&document->allocator,
                                          required,
                                          tlps_default_alignment());
    if (temporary == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    status = encode_value_into(value, options, temporary, required, &required);
    if (status != TLPS_STATUS_OK)
    {
        tlps_dealloc_raw(&document->allocator,
                         temporary,
                         required,
                         tlps_default_alignment());
        return status;
    }
    status = make_encoded_buffer(&document->allocator,
                                 temporary,
                                 required,
                                 out_buffer);
    tlps_dealloc_raw(&document->allocator,
                     temporary,
                     required,
                     tlps_default_alignment());
    return status;
}

Tlps_Status Tlps_EncodedBuffer_Data(const Tlps_EncodedBuffer *buffer,
                                    Tlps_ByteView *out_data)
{
    if (out_data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_data->data = NULL;
    out_data->length = 0u;
    if (!encoded_valid(buffer))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    out_data->data = buffer->payload.data;
    out_data->length = buffer->payload.length;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_EncodedBuffer_Release(Tlps_EncodedBuffer *buffer)
{
    Tlps_Allocator allocator;

    if (buffer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (!encoded_valid(buffer))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    allocator = buffer->allocator;
    unregister_encoded(buffer);
    (void)tlps_owned_release(&allocator, &buffer->payload);
    buffer->magic = 0u;
    tlps_dealloc_raw(&allocator,
                     buffer,
                     sizeof(*buffer),
                     tlps_default_alignment());
    return TLPS_STATUS_OK;
}
