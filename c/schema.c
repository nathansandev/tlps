#include "resolver/resolver_internal.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static const char *type_kind_name(Tlps_TypeKind kind)
{
    switch (kind)
    {
    case TLPS_TYPE_ANY: return "any";
    case TLPS_TYPE_NULL: return "null";
    case TLPS_TYPE_BOOL: return "bool";
    case TLPS_TYPE_STRING: return "string";
    case TLPS_TYPE_NUMBER: return "number";
    case TLPS_TYPE_INT8: return "int8";
    case TLPS_TYPE_INT16: return "int16";
    case TLPS_TYPE_INT32: return "int32";
    case TLPS_TYPE_INT64: return "int64";
    case TLPS_TYPE_UINT8: return "uint8";
    case TLPS_TYPE_UINT16: return "uint16";
    case TLPS_TYPE_UINT32: return "uint32";
    case TLPS_TYPE_UINT64: return "uint64";
    case TLPS_TYPE_FLOAT32: return "float32";
    case TLPS_TYPE_FLOAT64: return "float64";
    case TLPS_TYPE_ARRAY: return "array";
    case TLPS_TYPE_MAP: return "map";
    case TLPS_TYPE_TUPLE: return "tuple";
    case TLPS_TYPE_OPTIONAL: return "optional";
    case TLPS_TYPE_ALIAS: return "alias";
    case TLPS_TYPE_ENUM: return "enum";
    case TLPS_TYPE_STRUCT: return "struct";
    case TLPS_TYPE_UNION: return "union";
    default: return "unknown";
    }
}

void *tlps_semantic_alloc(Tlps_Resolver *resolver, size_t size)
{
    void *pointer = NULL;

    if (resolver == NULL || resolver->arena == NULL || size == 0u)
    {
        return NULL;
    }
    if (tlps_arena_alloc(resolver->arena,
                         size,
                         tlps_default_alignment(),
                         &pointer) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    memset(pointer, 0, size);
    return pointer;
}

Tlps_Status tlps_semantic_append_pointer(Tlps_Resolver *resolver,
                                         void ***items,
                                         size_t *count,
                                         size_t *capacity,
                                         void *item)
{
    size_t new_capacity;
    void **replacement;

    if (resolver == NULL || items == NULL || count == NULL || capacity == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (*count == *capacity)
    {
        new_capacity = *capacity == 0u ? 8u : *capacity;
        if (new_capacity > SIZE_MAX / 2u ||
            new_capacity * 2u > SIZE_MAX / sizeof(*replacement))
        {
            return TLPS_STATUS_OVERFLOW;
        }
        new_capacity *= 2u;
        replacement = (void **)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*replacement));
        if (replacement == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (*items != NULL)
        {
            memcpy(replacement, *items, *count * sizeof(*replacement));
        }
        *items = replacement;
        *capacity = new_capacity;
    }
    (*items)[*count] = item;
    ++*count;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_append_view(Tlps_Resolver *resolver,
                                      Tlps_TextView **items,
                                      size_t *count,
                                      Tlps_TextView item)
{
    Tlps_TextView *replacement;
    size_t size;

    if (resolver == NULL || items == NULL || count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (tlps_size_mul(*count + 1u, sizeof(**items), &size) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    replacement = (Tlps_TextView *)tlps_semantic_alloc(resolver, size);
    if (replacement == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (*items != NULL && *count != 0u)
    {
        memcpy(replacement, *items, *count * sizeof(**items));
    }
    replacement[*count] = item;
    *items = replacement;
    ++*count;
    return TLPS_STATUS_OK;
}

Tlps_TextView tlps_semantic_text(const char *value)
{
    Tlps_TextView result;

    result.data = value;
    result.length = value == NULL ? 0u : strlen(value);
    return result;
}

Tlps_TextView tlps_semantic_format(Tlps_Resolver *resolver,
                                   const char *format,
                                   Tlps_TextView argument)
{
    int required;
    char *buffer;
    Tlps_TextView result = {NULL, 0u};

    if (resolver == NULL || format == NULL)
    {
        return result;
    }
    required = snprintf(NULL,
                        0,
                        format,
                        (int)argument.length,
                        argument.data == NULL ? "" : argument.data);
    if (required < 0 || (size_t)required > SIZE_MAX - 1u)
    {
        return result;
    }
    buffer = (char *)tlps_semantic_alloc(resolver, (size_t)required + 1u);
    if (buffer == NULL)
    {
        return result;
    }
    (void)snprintf(buffer,
                   (size_t)required + 1u,
                   format,
                   (int)argument.length,
                   argument.data == NULL ? "" : argument.data);
    result.data = buffer;
    result.length = (size_t)required;
    return result;
}

Tlps_Bool tlps_semantic_text_equal(Tlps_TextView left,
                                   Tlps_TextView right)
{
    return left.length == right.length &&
                   (left.length == 0u ||
                    (left.data != NULL && right.data != NULL &&
                     memcmp(left.data, right.data, left.length) == 0))
               ? TLPS_TRUE
               : TLPS_FALSE;
}

Tlps_TextView tlps_semantic_named_identity(Tlps_Resolver *resolver,
                                           const char *prefix,
                                           Tlps_TextView name)
{
    Tlps_TextView result = {NULL, 0u};
    size_t prefix_length = prefix == NULL ? 0u : strlen(prefix);
    char *buffer;

    if (prefix_length > SIZE_MAX - name.length - 1u)
    {
        return result;
    }
    buffer = (char *)tlps_semantic_alloc(resolver,
                                         prefix_length + name.length + 1u);
    if (buffer == NULL)
    {
        return result;
    }
    if (prefix_length != 0u)
    {
        memcpy(buffer, prefix, prefix_length);
    }
    if (name.length != 0u)
    {
        memcpy(buffer + prefix_length, name.data, name.length);
    }
    buffer[prefix_length + name.length] = '\0';
    result.data = buffer;
    result.length = prefix_length + name.length;
    return result;
}

Tlps_TextView tlps_semantic_composite_identity(Tlps_Resolver *resolver,
                                               Tlps_TypeKind kind,
                                               Tlps_SemanticType **arguments,
                                               size_t argument_count)
{
    const char *name = type_kind_name(kind);
    size_t length = strlen(name) + 2u;
    char *buffer;
    size_t offset;

    for (size_t index = 0u; index < argument_count; ++index)
    {
        if (arguments[index] != NULL)
        {
            if (length > SIZE_MAX - arguments[index]->identity.length - 1u)
            {
                return (Tlps_TextView){NULL, 0u};
            }
            length += arguments[index]->identity.length + 1u;
        }
    }
    buffer = (char *)tlps_semantic_alloc(resolver, length + 1u);
    if (buffer == NULL)
    {
        return (Tlps_TextView){NULL, 0u};
    }
    offset = strlen(name);
    memcpy(buffer, name, offset);
    buffer[offset++] = '<';
    for (size_t index = 0u; index < argument_count; ++index)
    {
        if (index != 0u) buffer[offset++] = ',';
        if (arguments[index] != NULL && arguments[index]->identity.length != 0u)
        {
            memcpy(buffer + offset,
                   arguments[index]->identity.data,
                   arguments[index]->identity.length);
            offset += arguments[index]->identity.length;
        }
    }
    buffer[offset++] = '>';
    buffer[offset] = '\0';
    return (Tlps_TextView){buffer, offset};
}

Tlps_SemanticType *tlps_semantic_type_new(Tlps_Arena *arena,
                                          Tlps_TypeKind kind,
                                          Tlps_TextView name,
                                          Tlps_TextView identity)
{
    Tlps_SemanticType *type;

    if (arena == NULL)
    {
        return NULL;
    }
    if (tlps_arena_alloc(arena,
                         sizeof(*type),
                         tlps_default_alignment(),
                         (void **)&type) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    memset(type, 0, sizeof(*type));
    type->kind = kind;
    type->name = name;
    type->identity = identity;
    type->canonical = identity;
    return type;
}

Tlps_SemanticValue *tlps_semantic_value_new(Tlps_Arena *arena,
                                            Tlps_ValueCategory category)
{
    Tlps_SemanticValue *value;

    if (arena == NULL)
    {
        return NULL;
    }
    if (tlps_arena_alloc(arena,
                         sizeof(*value),
                         tlps_default_alignment(),
                         (void **)&value) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    memset(value, 0, sizeof(*value));
    value->category = category;
    value->state = TLPS_SEMANTIC_EXPLICIT;
    return value;
}

static Tlps_SemanticType *lookup_type_arrays(const Tlps_SemanticResult *result,
                                             Tlps_TextView name)
{
    if (result == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < result->type_count; ++index)
    {
        if (tlps_semantic_text_equal(result->type_names[index], name) == TLPS_TRUE)
        {
            return result->types[index];
        }
    }
    return NULL;
}

static Tlps_SemanticValue *lookup_value_arrays(const Tlps_SemanticResult *result,
                                               Tlps_TextView name)
{
    if (result == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < result->value_count; ++index)
    {
        if (tlps_semantic_text_equal(result->value_names[index], name) == TLPS_TRUE)
        {
            return result->values[index];
        }
    }
    return NULL;
}

const Tlps_SemanticType *tlps_semantic_find_type(
    const Tlps_SemanticResult *result,
    Tlps_TextView name)
{
    return lookup_type_arrays(result, name);
}

const Tlps_SemanticValue *tlps_semantic_find_value(
    const Tlps_SemanticResult *result,
    Tlps_TextView name)
{
    return lookup_value_arrays(result, name);
}

Tlps_SemanticType *tlps_semantic_lookup_type(Tlps_Resolver *resolver,
                                             Tlps_TextView name)
{
    return lookup_type_arrays(resolver == NULL ? NULL : resolver->result, name);
}

Tlps_SemanticValue *tlps_semantic_lookup_value(Tlps_Resolver *resolver,
                                               Tlps_TextView name)
{
    return lookup_value_arrays(resolver == NULL ? NULL : resolver->result, name);
}

Tlps_Status tlps_semantic_add_type(Tlps_Resolver *resolver,
                                   Tlps_TextView name,
                                   Tlps_SemanticType *type)
{
    Tlps_SemanticResult *result;
    size_t new_capacity;
    Tlps_SemanticType **types;
    Tlps_TextView *names;

    if (resolver == NULL || type == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    result = resolver->result;
    if (result->type_count == result->type_capacity)
    {
        new_capacity = result->type_capacity == 0u ? 16u : result->type_capacity;
        if (new_capacity > SIZE_MAX / 2u)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        new_capacity *= 2u;
        types = (Tlps_SemanticType **)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*types));
        names = (Tlps_TextView *)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*names));
        if (types == NULL || names == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (result->type_count != 0u)
        {
            memcpy(types,
                   result->types,
                   result->type_count * sizeof(*types));
            memcpy(names,
                   result->type_names,
                   result->type_count * sizeof(*names));
        }
        result->types = types;
        result->type_names = names;
        result->type_capacity = new_capacity;
    }
    result->types[result->type_count] = type;
    result->type_names[result->type_count] = name;
    ++result->type_count;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_add_value(Tlps_Resolver *resolver,
                                    Tlps_TextView name,
                                    Tlps_SemanticValue *value)
{
    Tlps_SemanticResult *result;
    size_t new_capacity;
    Tlps_SemanticValue **values;
    Tlps_TextView *names;

    if (resolver == NULL || value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    result = resolver->result;
    if (result->value_count == result->value_capacity)
    {
        new_capacity = result->value_capacity == 0u ? 16u : result->value_capacity;
        if (new_capacity > SIZE_MAX / 2u)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        new_capacity *= 2u;
        values = (Tlps_SemanticValue **)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*values));
        names = (Tlps_TextView *)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*names));
        if (values == NULL || names == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (result->value_count != 0u)
        {
            memcpy(values,
                   result->values,
                   result->value_count * sizeof(*values));
            memcpy(names,
                   result->value_names,
                   result->value_count * sizeof(*names));
        }
        result->values = values;
        result->value_names = names;
        result->value_capacity = new_capacity;
    }
    result->values[result->value_count] = value;
    result->value_names[result->value_count] = name;
    ++result->value_count;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_add_name(Tlps_Resolver *resolver,
                                   Tlps_TextView name)
{
    Tlps_SemanticResult *result;
    size_t new_capacity;
    Tlps_TextView *names;

    if (resolver == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    result = resolver->result;
    if (result->name_count == result->name_capacity)
    {
        new_capacity = result->name_capacity == 0u ? 16u : result->name_capacity;
        if (new_capacity > SIZE_MAX / 2u)
        {
            return TLPS_STATUS_OVERFLOW;
        }
        new_capacity *= 2u;
        names = (Tlps_TextView *)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*names));
        if (names == NULL)
        {
            return TLPS_STATUS_OUT_OF_MEMORY;
        }
        if (result->name_count != 0u)
        {
            memcpy(names,
                   result->names,
                   result->name_count * sizeof(*names));
        }
        result->names = names;
        result->name_capacity = new_capacity;
    }
    result->names[result->name_count] = name;
    ++result->name_count;
    return TLPS_STATUS_OK;
}

static const Tlps_Document *schema_document(const Tlps_SemanticResult *result)
{
    if (result == NULL || result->document == NULL ||
        !tlps_document_valid(result->document))
    {
        return NULL;
    }
    return result->document;
}

Tlps_Status Tlps_Schema_TypeCount(const Tlps_Schema *schema, size_t *out_count)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);

    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (result == NULL || schema_document(result) == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_count = result->type_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Schema_TypeAt(const Tlps_Schema *schema,
                               size_t index,
                               const Tlps_Type **out_type)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);

    if (out_type == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_type = NULL;
    if (result == NULL || schema_document(result) == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= result->type_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_type = tlps_type_public(result->types[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Schema_TypesBegin(const Tlps_Schema *schema,
                                   Tlps_Iterator **out_iterator)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);
    const Tlps_Document *document;

    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    document = schema_document(result);
    if (document == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_TYPES,
                                result,
                                document,
                                result->type_count,
                                out_iterator);
}

Tlps_Status Tlps_Schema_FindType(const Tlps_Schema *schema,
                                 Tlps_TextView name,
                                 const Tlps_Type **out_type)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);
    const Tlps_SemanticType *type;

    if (out_type == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_type = NULL;
    if (result == NULL || schema_document(result) == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    type = tlps_semantic_find_type(result, name);
    if (type == NULL)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_type = tlps_type_public((Tlps_SemanticType *)type);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Schema_DeclarationCount(const Tlps_Schema *schema,
                                         size_t *out_count)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);

    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (result == NULL || schema_document(result) == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_count = result->declaration_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Schema_DeclarationAt(const Tlps_Schema *schema,
                                      size_t index,
                                      const Tlps_Declaration **out_declaration)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);

    if (out_declaration == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_declaration = NULL;
    if (result == NULL || schema_document(result) == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= result->declaration_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_declaration = tlps_declaration_public(result->declarations[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Schema_DeclarationsBegin(const Tlps_Schema *schema,
                                          Tlps_Iterator **out_iterator)
{
    const Tlps_SemanticResult *result = tlps_schema_semantic(schema);
    const Tlps_Document *document;

    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    document = schema_document(result);
    if (document == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_DECLARATIONS,
                                result,
                                document,
                                result->declaration_count,
                                out_iterator);
}

Tlps_Status Tlps_Declaration_GetInfo(const Tlps_Declaration *declaration,
                                     Tlps_DeclarationInfo *out_info)
{
    const Tlps_SemanticDeclaration *semantic =
        tlps_declaration_semantic(declaration);
    Tlps_DeclarationInfo info;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (semantic == NULL)
    {
        Tlps_Status status = tlps_prepare_record(out_info, sizeof(*out_info));
        return status == TLPS_STATUS_OK ? TLPS_STATUS_INVALID_HANDLE : status;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.kind = semantic->kind;
    info.index = semantic->index;
    info.name = semantic->name;
    info.span = semantic->span;
    info.declared_type = tlps_type_public(semantic->declared_type);
    info.resolved_type = tlps_type_public(semantic->inferred_type != NULL
                                              ? semantic->inferred_type
                                              : semantic->declared_type);
    info.value = tlps_value_public(semantic->value);
    if (semantic->value != NULL && semantic->value->reference.length != 0u)
    {
        info.reference = semantic->value->reference;
    }
    info.dependency_count = semantic->dependency_count;
    return tlps_copy_info(out_info, sizeof(*out_info), &info, sizeof(info));
}

Tlps_Status Tlps_Declaration_DependencyAt(const Tlps_Declaration *declaration,
                                          size_t index,
                                          Tlps_TextView *out_name)
{
    const Tlps_SemanticDeclaration *semantic =
        tlps_declaration_semantic(declaration);

    if (out_name == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_name->data = NULL;
    out_name->length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= semantic->dependency_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_name = semantic->dependencies[index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_GetInfo(const Tlps_Type *type, Tlps_TypeInfo *out_info)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);
    Tlps_TypeInfo info;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (semantic == NULL)
    {
        Tlps_Status status = tlps_prepare_record(out_info, sizeof(*out_info));
        return status == TLPS_STATUS_OK ? TLPS_STATUS_INVALID_HANDLE : status;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.kind = semantic->kind;
    info.flags = semantic->flags;
    if (semantic->mixed == TLPS_TRUE)
    {
        info.flags |= TLPS_TYPE_FLAG_MIXED;
    }
    if (semantic->name.length != 0u)
    {
        info.flags |= TLPS_TYPE_FLAG_NAMED;
    }
    if (semantic->requires_discriminator == TLPS_TRUE)
    {
        info.flags |= TLPS_TYPE_FLAG_DISCRIMINATED;
    }
    info.name = semantic->name;
    info.identity = semantic->identity;
    info.canonical = semantic->canonical.length != 0u ? semantic->canonical
                                                     : semantic->identity;
    info.underlying = tlps_type_public(semantic->underlying != NULL
                                           ? semantic->underlying
                                           : semantic->alias);
    info.argument_count = semantic->argument_count;
    info.branch_count = semantic->branch_count;
    info.requires_discriminator = semantic->requires_discriminator;
    if (semantic->requires_discriminator == TLPS_TRUE)
    {
        info.discriminator_key = tlps_semantic_text("$type");
    }
    return tlps_copy_info(out_info, sizeof(*out_info), &info, sizeof(info));
}

Tlps_Status Tlps_Type_ArgumentAt(const Tlps_Type *type,
                                 size_t index,
                                 const Tlps_Type **out_argument)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);

    if (out_argument == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_argument = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= semantic->argument_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_argument = tlps_type_public(semantic->arguments[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_BranchAt(const Tlps_Type *type,
                               size_t index,
                               const Tlps_Type **out_branch)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);

    if (out_branch == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_branch = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= semantic->branch_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_branch = tlps_type_public(semantic->branches[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_FieldCount(const Tlps_Type *type, size_t *out_count)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);

    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_STRUCT || semantic->structure == NULL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_count = semantic->structure->field_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_FieldAt(const Tlps_Type *type,
                              size_t index,
                              const Tlps_Field **out_field)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);

    if (out_field == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_field = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_STRUCT || semantic->structure == NULL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (index >= semantic->structure->field_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_field = tlps_field_public(semantic->structure->fields[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_FieldsBegin(const Tlps_Type *type,
                                  Tlps_Iterator **out_iterator)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);
    const Tlps_Document *document;
    size_t count;

    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_STRUCT || semantic->structure == NULL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    document = tlps_type_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    count = semantic->structure->field_count;
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_FIELDS,
                                semantic,
                                document,
                                count,
                                out_iterator);
}

Tlps_Status Tlps_Field_GetInfo(const Tlps_Field *field, Tlps_FieldInfo *out_info)
{
    const Tlps_SemanticField *semantic = tlps_field_semantic(field);
    Tlps_FieldInfo info;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (semantic == NULL)
    {
        Tlps_Status status = tlps_prepare_record(out_info, sizeof(*out_info));
        return status == TLPS_STATUS_OK ? TLPS_STATUS_INVALID_HANDLE : status;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.name = semantic->name;
    info.type = tlps_type_public(semantic->type);
    info.required = semantic->required;
    info.optional = semantic->optional;
    info.has_default = semantic->has_default;
    info.default_value = tlps_value_public(semantic->default_value);
    if (semantic->required == TLPS_TRUE)
    {
        info.flags |= TLPS_FIELD_FLAG_REQUIRED;
    }
    if (semantic->optional == TLPS_TRUE)
    {
        info.flags |= TLPS_FIELD_FLAG_OPTIONAL;
    }
    if (semantic->has_default == TLPS_TRUE)
    {
        info.flags |= TLPS_FIELD_FLAG_DEFAULT;
    }
    return tlps_copy_info(out_info, sizeof(*out_info), &info, sizeof(info));
}

Tlps_Status Tlps_Type_EnumMemberCount(const Tlps_Type *type, size_t *out_count)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);

    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_ENUM || semantic->enumeration == NULL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_count = semantic->enumeration->member_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_EnumMemberAt(const Tlps_Type *type,
                                   size_t index,
                                   const Tlps_EnumMember **out_member)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);

    if (out_member == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_member = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_ENUM || semantic->enumeration == NULL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (index >= semantic->enumeration->member_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_member =
        tlps_enum_member_public(semantic->enumeration->members[index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Type_EnumMembersBegin(const Tlps_Type *type,
                                       Tlps_Iterator **out_iterator)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);
    const Tlps_Document *document;
    size_t count;

    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_ENUM || semantic->enumeration == NULL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    document = tlps_type_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    count = semantic->enumeration->member_count;
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_ENUM_MEMBERS,
                                semantic,
                                document,
                                count,
                                out_iterator);
}

Tlps_Status Tlps_EnumMember_GetInfo(const Tlps_EnumMember *member,
                                    Tlps_EnumMemberInfo *out_info)
{
    const Tlps_SemanticEnumMember *semantic = tlps_enum_member_semantic(member);
    Tlps_EnumMemberInfo info;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (semantic == NULL)
    {
        Tlps_Status status = tlps_prepare_record(out_info, sizeof(*out_info));
        return status == TLPS_STATUS_OK ? TLPS_STATUS_INVALID_HANDLE : status;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.name = semantic->name;
    info.value = tlps_value_public(semantic->value);
    return tlps_copy_info(out_info, sizeof(*out_info), &info, sizeof(info));
}

Tlps_Status Tlps_Type_GetUnionInfo(const Tlps_Type *type, Tlps_UnionInfo *out_info)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);
    Tlps_UnionInfo info;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (semantic == NULL)
    {
        Tlps_Status status = tlps_prepare_record(out_info, sizeof(*out_info));
        return status == TLPS_STATUS_OK ? TLPS_STATUS_INVALID_HANDLE : status;
    }
    if (semantic->kind != TLPS_TYPE_UNION)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.branch_count = semantic->branch_count;
    if (semantic->requires_discriminator == TLPS_TRUE)
    {
        info.flags |= TLPS_UNION_FLAG_DISCRIMINATOR_REQUIRED;
        info.discriminator_key = tlps_semantic_text("$type");
    }
    return tlps_copy_info(out_info, sizeof(*out_info), &info, sizeof(info));
}

Tlps_Status Tlps_Type_UnionBranchesBegin(const Tlps_Type *type,
                                         Tlps_Iterator **out_iterator)
{
    const Tlps_SemanticType *semantic = tlps_type_semantic(type);
    const Tlps_Document *document;

    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->kind != TLPS_TYPE_UNION)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    document = tlps_type_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_UNION_BRANCHES,
                                semantic,
                                document,
                                semantic->branch_count,
                                out_iterator);
}
