#include "resolver/resolver_internal.h"

#include <stddef.h>
#include <string.h>

typedef enum Tlps_ViewKind
{
    TLPS_VIEW_VALUE = 1,
    TLPS_VIEW_TYPE,
    TLPS_VIEW_DECLARATION,
    TLPS_VIEW_FIELD,
    TLPS_VIEW_ENUM_MEMBER,
    TLPS_VIEW_SCHEMA
} Tlps_ViewKind;

typedef struct Tlps_ViewRegistryEntry
{
    const void *pointer;
    const Tlps_Document *document;
    Tlps_ViewKind kind;
    struct Tlps_ViewRegistryEntry *next;
} Tlps_ViewRegistryEntry;

static Tlps_ViewRegistryEntry *view_registry;

static Tlps_ViewRegistryEntry *find_view_locked(const void *pointer,
                                                Tlps_ViewKind kind)
{
    Tlps_ViewRegistryEntry *entry = view_registry;

    while (entry != NULL)
    {
        if (entry->pointer == pointer && entry->kind == kind)
        {
            return entry;
        }
        entry = entry->next;
    }
    return NULL;
}

static Tlps_Status register_view(Tlps_Document *document,
                                 const void *pointer,
                                 Tlps_ViewKind kind)
{
    Tlps_ViewRegistryEntry *entry;
    Tlps_Status status;

    if (pointer == NULL)
    {
        return TLPS_STATUS_OK;
    }
    tlps_registry_lock();
    if (find_view_locked(pointer, kind) != NULL)
    {
        tlps_registry_unlock();
        return TLPS_STATUS_OK;
    }
    tlps_registry_unlock();
    if (document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = tlps_arena_alloc(&document->arena,
                              sizeof(*entry),
                              tlps_default_alignment(),
                              (void **)&entry);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    tlps_registry_lock();
    if (find_view_locked(pointer, kind) == NULL)
    {
        entry->pointer = pointer;
        entry->document = document;
        entry->kind = kind;
        entry->next = view_registry;
        view_registry = entry;
    }
    tlps_registry_unlock();
    return TLPS_STATUS_OK;
}

static Tlps_Bool view_valid(const void *pointer, Tlps_ViewKind kind)
{
    Tlps_Bool valid;

    if (pointer == NULL)
    {
        return TLPS_FALSE;
    }
    tlps_registry_lock();
    valid = find_view_locked(pointer, kind) != NULL ? TLPS_TRUE : TLPS_FALSE;
    tlps_registry_unlock();
    return valid;
}

static Tlps_Status bind_type_document(Tlps_SemanticType *type,
                                      Tlps_Document *document);
static Tlps_Status bind_value_document(Tlps_SemanticValue *value,
                                       Tlps_Document *document);
static Tlps_Status bind_field_document(Tlps_SemanticField *field,
                                       Tlps_Document *document);
static Tlps_Status bind_enum_member_document(Tlps_SemanticEnumMember *member,
                                             Tlps_Document *document);
static Tlps_Status bind_declaration_document(
    Tlps_SemanticDeclaration *declaration,
    Tlps_Document *document);

static void *arena_alloc_zero(Tlps_Arena *arena, size_t size)
{
    void *pointer = NULL;

    if (arena == NULL || size == 0u ||
        tlps_arena_alloc(arena,
                         size,
                         tlps_default_alignment(),
                         &pointer) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    memset(pointer, 0, size);
    return pointer;
}

static Tlps_SemanticValue *clone_value(Tlps_Arena *arena,
                                       const Tlps_SemanticValue *source);

static Tlps_SemanticEntry *clone_entry(Tlps_Arena *arena,
                                       const Tlps_SemanticEntry *source)
{
    Tlps_SemanticEntry *result;

    if (source == NULL)
    {
        return NULL;
    }
    result = (Tlps_SemanticEntry *)arena_alloc_zero(arena, sizeof(*result));
    if (result == NULL)
    {
        return NULL;
    }
    *result = *source;
    result->value = clone_value(arena, source->value);
    return result;
}

static Tlps_SemanticValue *clone_value(Tlps_Arena *arena,
                                       const Tlps_SemanticValue *source)
{
    Tlps_SemanticValue *result;

    if (source == NULL)
    {
        return NULL;
    }
    result = (Tlps_SemanticValue *)arena_alloc_zero(arena, sizeof(*result));
    if (result == NULL)
    {
        return NULL;
    }
    *result = *source;
    result->children = NULL;
    result->entries = NULL;
    result->keys = NULL;
    result->quoted_keys = NULL;
    result->key_spans = NULL;
    result->union_path = NULL;
    result->absent_fields = NULL;
    result->supplied_fields = NULL;
    result->default_entries = NULL;
    if (source->child_count != 0u)
    {
        result->children = (Tlps_SemanticValue **)arena_alloc_zero(
            arena, source->child_count * sizeof(*result->children));
        if (result->children == NULL)
        {
            return NULL;
        }
        for (size_t index = 0u; index < source->child_count; ++index)
        {
            result->children[index] = clone_value(arena, source->children[index]);
        }
    }
    if (source->entry_count != 0u)
    {
        result->entries = (Tlps_SemanticEntry **)arena_alloc_zero(
            arena, source->entry_count * sizeof(*result->entries));
        if (result->entries == NULL)
        {
            return NULL;
        }
        for (size_t index = 0u; index < source->entry_count; ++index)
        {
            result->entries[index] = clone_entry(arena, source->entries[index]);
        }
    }
    if (source->key_count != 0u)
    {
        result->keys = (Tlps_TextView *)arena_alloc_zero(
            arena, source->key_count * sizeof(*result->keys));
        result->quoted_keys = (Tlps_Bool *)arena_alloc_zero(
            arena, source->key_count * sizeof(*result->quoted_keys));
        result->key_spans = (Tlps_SourceSpan *)arena_alloc_zero(
            arena, source->key_count * sizeof(*result->key_spans));
        if (result->keys == NULL || result->quoted_keys == NULL ||
            result->key_spans == NULL)
        {
            return NULL;
        }
        memcpy(result->keys,
               source->keys,
               source->key_count * sizeof(*result->keys));
        memcpy(result->quoted_keys,
               source->quoted_keys,
               source->key_count * sizeof(*result->quoted_keys));
        memcpy(result->key_spans,
               source->key_spans,
               source->key_count * sizeof(*result->key_spans));
    }
    if (source->union_path_count != 0u)
    {
        result->union_path = (Tlps_TextView *)arena_alloc_zero(
            arena, source->union_path_count * sizeof(*result->union_path));
        if (result->union_path == NULL)
        {
            return NULL;
        }
        memcpy(result->union_path,
               source->union_path,
               source->union_path_count * sizeof(*result->union_path));
    }
    if (source->absent_field_count != 0u)
    {
        result->absent_fields = (Tlps_TextView *)arena_alloc_zero(
            arena, source->absent_field_count * sizeof(*result->absent_fields));
        if (result->absent_fields == NULL)
        {
            return NULL;
        }
        memcpy(result->absent_fields,
               source->absent_fields,
               source->absent_field_count * sizeof(*result->absent_fields));
    }
    if (source->supplied_field_count != 0u)
    {
        result->supplied_fields = (Tlps_TextView *)arena_alloc_zero(
            arena,
            source->supplied_field_count * sizeof(*result->supplied_fields));
        if (result->supplied_fields == NULL)
        {
            return NULL;
        }
        memcpy(result->supplied_fields,
               source->supplied_fields,
               source->supplied_field_count * sizeof(*result->supplied_fields));
    }
    if (source->default_entry_count != 0u)
    {
        result->default_entries = (Tlps_SemanticEntry **)arena_alloc_zero(
            arena,
            source->default_entry_count * sizeof(*result->default_entries));
        if (result->default_entries == NULL)
        {
            return NULL;
        }
        for (size_t index = 0u; index < source->default_entry_count; ++index)
        {
            result->default_entries[index] =
                clone_entry(arena, source->default_entries[index]);
        }
    }
    return result;
}

Tlps_SemanticValue *tlps_semantic_value_clone(Tlps_Arena *arena,
                                              const Tlps_SemanticValue *source)
{
    return clone_value(arena, source);
}

Tlps_Status tlps_prepare_record(void *record, size_t complete_size)
{
    uint32_t requested_size;
    size_t clear_size;

    if (record == NULL || complete_size < sizeof(uint32_t))
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    requested_size = *(const uint32_t *)record;
    clear_size = requested_size == 0u ? complete_size : (size_t)requested_size;
    if (clear_size > complete_size)
    {
        clear_size = complete_size;
    }
    memset(record, 0, clear_size);
    if (requested_size != 0u && requested_size < sizeof(uint32_t))
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (clear_size >= sizeof(uint32_t))
    {
        *(uint32_t *)record = (uint32_t)complete_size;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_copy_info(void *out_info,
                           size_t out_size,
                           const void *source,
                           size_t source_size)
{
    uint32_t requested_size;
    size_t copy_size;
    Tlps_Status status;

    if (out_info == NULL || source == NULL || out_size < sizeof(uint32_t) ||
        source_size < sizeof(uint32_t))
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    requested_size = *(const uint32_t *)out_info;
    status = tlps_prepare_record(out_info, out_size);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    copy_size = requested_size == 0u ? out_size : (size_t)requested_size;
    if (copy_size > out_size)
    {
        copy_size = out_size;
    }
    if (copy_size > source_size)
    {
        copy_size = source_size;
    }
    memcpy(out_info, source, copy_size);
    *(uint32_t *)out_info = (uint32_t)out_size;
    return TLPS_STATUS_OK;
}

const Tlps_SemanticValue *tlps_value_semantic(const Tlps_Value *value)
{
    return view_valid(value, TLPS_VIEW_VALUE) == TLPS_TRUE
               ? (const Tlps_SemanticValue *)value
               : NULL;
}

const Tlps_SemanticType *tlps_type_semantic(const Tlps_Type *type)
{
    return view_valid(type, TLPS_VIEW_TYPE) == TLPS_TRUE
               ? (const Tlps_SemanticType *)type
               : NULL;
}

const Tlps_SemanticDeclaration *tlps_declaration_semantic(
    const Tlps_Declaration *declaration)
{
    return view_valid(declaration, TLPS_VIEW_DECLARATION) == TLPS_TRUE
               ? (const Tlps_SemanticDeclaration *)declaration
               : NULL;
}

const Tlps_SemanticField *tlps_field_semantic(const Tlps_Field *field)
{
    return view_valid(field, TLPS_VIEW_FIELD) == TLPS_TRUE
               ? (const Tlps_SemanticField *)field
               : NULL;
}

const Tlps_SemanticEnumMember *tlps_enum_member_semantic(
    const Tlps_EnumMember *member)
{
    return view_valid(member, TLPS_VIEW_ENUM_MEMBER) == TLPS_TRUE
               ? (const Tlps_SemanticEnumMember *)member
               : NULL;
}

const Tlps_SemanticResult *tlps_schema_semantic(const Tlps_Schema *schema)
{
    return view_valid(schema, TLPS_VIEW_SCHEMA) == TLPS_TRUE
               ? (const Tlps_SemanticResult *)schema
               : NULL;
}

Tlps_Value *tlps_value_public(Tlps_SemanticValue *value)
{
    return (Tlps_Value *)value;
}

Tlps_Type *tlps_type_public(Tlps_SemanticType *type)
{
    return (Tlps_Type *)type;
}

Tlps_Declaration *tlps_declaration_public(Tlps_SemanticDeclaration *declaration)
{
    return (Tlps_Declaration *)declaration;
}

Tlps_Field *tlps_field_public(Tlps_SemanticField *field)
{
    return (Tlps_Field *)field;
}

Tlps_EnumMember *tlps_enum_member_public(Tlps_SemanticEnumMember *member)
{
    return (Tlps_EnumMember *)member;
}

Tlps_Schema *tlps_schema_public(Tlps_SemanticResult *result)
{
    return (Tlps_Schema *)result;
}

const Tlps_Document *tlps_value_document(const Tlps_SemanticValue *value)
{
    if (view_valid(value, TLPS_VIEW_VALUE) == TLPS_FALSE)
    {
        return NULL;
    }
    if (value->document != NULL && tlps_document_valid(value->document))
    {
        return value->document;
    }
    return NULL;
}

static Tlps_Status bind_value_document(Tlps_SemanticValue *value,
                                       Tlps_Document *document)
{
    Tlps_Status status;

    if (value == NULL || document == NULL)
    {
        return TLPS_STATUS_OK;
    }
    if (value->document == document)
    {
        return TLPS_STATUS_OK;
    }
    if (value->document != NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    value->document = document;
    status = register_view(document, value, TLPS_VIEW_VALUE);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(value->type, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(value->declared_type, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(value->dynamic_type, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    for (size_t index = 0u; index < value->child_count; ++index)
    {
        status = bind_value_document(value->children[index], document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    for (size_t index = 0u; index < value->entry_count; ++index)
    {
        if (value->entries[index] != NULL)
        {
            status = bind_value_document(value->entries[index]->value, document);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    for (size_t index = 0u; index < value->default_entry_count; ++index)
    {
        if (value->default_entries[index] != NULL)
        {
            status = bind_value_document(value->default_entries[index]->value,
                                         document);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    return bind_value_document(value->reference_target, document);
}

static Tlps_Status bind_field_document(Tlps_SemanticField *field,
                                       Tlps_Document *document)
{
    Tlps_Status status;

    if (field == NULL || document == NULL)
    {
        return TLPS_STATUS_OK;
    }
    status = register_view(document, field, TLPS_VIEW_FIELD);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(field->type, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    return bind_value_document(field->default_value, document);
}

static Tlps_Status bind_enum_member_document(Tlps_SemanticEnumMember *member,
                                             Tlps_Document *document)
{
    Tlps_Status status;

    if (member == NULL || document == NULL)
    {
        return TLPS_STATUS_OK;
    }
    status = register_view(document, member, TLPS_VIEW_ENUM_MEMBER);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    return bind_value_document(member->value, document);
}

static Tlps_Status bind_type_document(Tlps_SemanticType *type,
                                      Tlps_Document *document)
{
    Tlps_Status status;

    if (type == NULL || document == NULL)
    {
        return TLPS_STATUS_OK;
    }
    if (type->document == document)
    {
        return TLPS_STATUS_OK;
    }
    if (type->document != NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    type->document = document;
    status = register_view(document, type, TLPS_VIEW_TYPE);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(type->underlying, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(type->alias, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    for (size_t index = 0u; index < type->argument_count; ++index)
    {
        status = bind_type_document(type->arguments[index], document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    for (size_t index = 0u; index < type->branch_count; ++index)
    {
        status = bind_type_document(type->branches[index], document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    if (type->structure != NULL)
    {
        for (size_t index = 0u; index < type->structure->field_count; ++index)
        {
            status = bind_field_document(type->structure->fields[index], document);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    if (type->enumeration != NULL)
    {
        status = bind_type_document(type->enumeration->underlying, document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        for (size_t index = 0u;
             index < type->enumeration->member_count;
             ++index)
        {
            status = bind_enum_member_document(
                type->enumeration->members[index], document);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status bind_declaration_document(
    Tlps_SemanticDeclaration *declaration,
    Tlps_Document *document)
{
    Tlps_Status status;

    if (declaration == NULL || document == NULL)
    {
        return TLPS_STATUS_OK;
    }
    status = register_view(document, declaration, TLPS_VIEW_DECLARATION);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(declaration->declared_type, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(declaration->inferred_type, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_type_document(declaration->alias, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = bind_value_document(declaration->value, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (declaration->structure != NULL)
    {
        for (size_t index = 0u;
             index < declaration->structure->field_count;
             ++index)
        {
            status = bind_field_document(
                declaration->structure->fields[index], document);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    if (declaration->enumeration != NULL)
    {
        status = bind_type_document(declaration->enumeration->underlying,
                                    document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        for (size_t index = 0u;
             index < declaration->enumeration->member_count;
             ++index)
        {
            status = bind_enum_member_document(
                declaration->enumeration->members[index], document);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_semantic_bind_document(Tlps_SemanticResult *result,
                                        Tlps_Document *document)
{
    Tlps_Status status;

    if (result == NULL || document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    result->document = document;
    status = register_view(document, result, TLPS_VIEW_SCHEMA);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    for (size_t index = 0u; index < result->type_count; ++index)
    {
        status = bind_type_document(result->types[index], document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    for (size_t index = 0u; index < result->declaration_count; ++index)
    {
        status = bind_declaration_document(result->declarations[index], document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    for (size_t index = 0u; index < result->value_count; ++index)
    {
        status = bind_value_document(result->values[index], document);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
    }
    status = bind_value_document(result->default_value, document);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    return bind_value_document(result->root, document);
}

void tlps_semantic_unbind_document(Tlps_Document *document)
{
    Tlps_ViewRegistryEntry **cursor = &view_registry;

    tlps_registry_lock();
    while (*cursor != NULL)
    {
        if ((*cursor)->document == document)
        {
            *cursor = (*cursor)->next;
        }
        else
        {
            cursor = &(*cursor)->next;
        }
    }
    tlps_registry_unlock();
}

const Tlps_Document *tlps_type_document(const Tlps_SemanticType *type)
{
    if (view_valid(type, TLPS_VIEW_TYPE) == TLPS_FALSE ||
        type->document == NULL ||
        !tlps_document_valid(type->document))
    {
        return NULL;
    }
    return type->document;
}

static Tlps_ValueFlags value_flags(const Tlps_SemanticValue *value)
{
    Tlps_ValueFlags flags = 0u;

    if (value == NULL)
    {
        return flags;
    }
    if (value->category == TLPS_VALUE_NULL)
    {
        flags |= TLPS_VALUE_FLAG_NULL;
    }
    if (value->state == TLPS_SEMANTIC_DEFAULT)
    {
        flags |= TLPS_VALUE_FLAG_DEFAULTED;
    }
    if (value->forced == TLPS_TRUE || value->state == TLPS_SEMANTIC_FORCED)
    {
        flags |= TLPS_VALUE_FLAG_FORCED;
    }
    if (value->extra == TLPS_TRUE || value->state == TLPS_SEMANTIC_EXTRA)
    {
        flags |= TLPS_VALUE_FLAG_EXTRA;
    }
    if (value->reference.length != 0u)
    {
        flags |= TLPS_VALUE_FLAG_ALIAS;
    }
    if (value->enum_name.length != 0u || value->enum_member.length != 0u)
    {
        flags |= TLPS_VALUE_FLAG_ENUM;
    }
    if (value->union_branch.length != 0u || value->union_path_count != 0u)
    {
        flags |= TLPS_VALUE_FLAG_UNION;
    }
    if (value->discriminator.length != 0u)
    {
        flags |= TLPS_VALUE_FLAG_DISCRIMINATED | TLPS_VALUE_FLAG_UNION;
    }
    return flags;
}

static Tlps_SemanticEntry *find_entry(const Tlps_SemanticValue *value,
                                      Tlps_TextView name)
{
    if (value == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < value->entry_count; ++index)
    {
        Tlps_SemanticEntry *entry = value->entries[index];
        if (entry != NULL &&
            tlps_semantic_text_equal(entry->key, name) == TLPS_TRUE)
        {
            return entry;
        }
    }
    return NULL;
}

static Tlps_Bool field_is_absent(const Tlps_SemanticValue *value,
                                 Tlps_TextView name)
{
    if (value == NULL)
    {
        return TLPS_FALSE;
    }
    for (size_t index = 0u; index < value->absent_field_count; ++index)
    {
        if (tlps_semantic_text_equal(value->absent_fields[index], name) ==
            TLPS_TRUE)
        {
            return TLPS_TRUE;
        }
    }
    return TLPS_FALSE;
}

Tlps_Status Tlps_Value_GetInfo(const Tlps_Value *value, Tlps_ValueInfo *out_info)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    Tlps_ValueInfo info;
    static const char discriminator_key[] = "$type";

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
    info.category = semantic->category;
    info.flags = value_flags(semantic);
    info.span = semantic->span;
    info.declared_type = tlps_type_public(semantic->declared_type);
    info.resolved_type = tlps_type_public(semantic->type);
    info.dynamic_type = tlps_type_public(semantic->dynamic_type);
    info.number_lexeme = semantic->raw_number;
    info.enum_name = semantic->enum_name;
    info.enum_member = semantic->enum_member;
    info.struct_name = semantic->struct_name;
    info.union_branch = semantic->union_branch;
    info.union_path_count = semantic->union_path_count;
    info.union_discriminator = semantic->discriminator;
    if (semantic->discriminator.length != 0u)
    {
        info.union_discriminator_key.data = discriminator_key;
        info.union_discriminator_key.length = sizeof(discriminator_key) - 1u;
        info.union_discriminator_span = semantic->discriminator_span;
    }
    info.reference = semantic->reference;
    info.origin = semantic->origin;
    return tlps_copy_info(out_info, sizeof(*out_info), &info, sizeof(info));
}

Tlps_Status Tlps_Value_GetBool(const Tlps_Value *value, Tlps_Bool *out_value)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = TLPS_FALSE;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_BOOL)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_value = semantic->boolean;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_GetString(const Tlps_Value *value, Tlps_TextView *out_value)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_value->data = NULL;
    out_value->length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_STRING)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_value = semantic->string_value;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_GetNumber(const Tlps_Value *value, Tlps_TextView *out_lexeme)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_lexeme == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_lexeme->data = NULL;
    out_lexeme->length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_NUMBER)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_lexeme = semantic->raw_number;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_IsFieldAbsent(const Tlps_Value *value,
                                     Tlps_TextView name,
                                     Tlps_Bool *out_absent)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_absent == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_absent = TLPS_FALSE;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_absent = field_is_absent(semantic, name);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_AbsentFieldCount(const Tlps_Value *value, size_t *out_count)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    *out_count = semantic->absent_field_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_AbsentFieldAt(const Tlps_Value *value,
                                     size_t index,
                                     Tlps_TextView *out_name)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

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
    if (semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (index >= semantic->absent_field_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_name = semantic->absent_fields[index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_Length(const Tlps_Value *value, size_t *out_length)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_length == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category == TLPS_VALUE_ARRAY)
    {
        *out_length = semantic->child_count;
        return TLPS_STATUS_OK;
    }
    if (semantic->category == TLPS_VALUE_OBJECT)
    {
        *out_length = semantic->entry_count;
        return TLPS_STATUS_OK;
    }
    return TLPS_STATUS_TYPE_MISMATCH;
}

Tlps_Status Tlps_Value_At(const Tlps_Value *value,
                          size_t index,
                          const Tlps_Value **out_child)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_child == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_child = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category == TLPS_VALUE_ARRAY)
    {
        if (index >= semantic->child_count)
        {
            return TLPS_STATUS_NOT_FOUND;
        }
        *out_child = tlps_value_public(semantic->children[index]);
        return TLPS_STATUS_OK;
    }
    if (semantic->category == TLPS_VALUE_OBJECT)
    {
        if (index >= semantic->entry_count || semantic->entries[index] == NULL)
        {
            return TLPS_STATUS_NOT_FOUND;
        }
        *out_child = tlps_value_public(semantic->entries[index]->value);
        return TLPS_STATUS_OK;
    }
    return TLPS_STATUS_TYPE_MISMATCH;
}

Tlps_Status Tlps_Value_Field(const Tlps_Value *value,
                             Tlps_TextView name,
                             const Tlps_Value **out_child)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    Tlps_SemanticEntry *entry;

    if (out_child == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_child = NULL;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (field_is_absent(semantic, name) == TLPS_TRUE)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    entry = find_entry(semantic, name);
    if (entry == NULL || entry->value == NULL)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_child = tlps_value_public(entry->value);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_FieldPresent(const Tlps_Value *value,
                                    Tlps_TextView name,
                                    Tlps_Bool *out_present)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_present == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_present = TLPS_FALSE;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (field_is_absent(semantic, name) == TLPS_TRUE)
    {
        *out_present = TLPS_FALSE;
        return TLPS_STATUS_OK;
    }
    *out_present = find_entry(semantic, name) != NULL ? TLPS_TRUE : TLPS_FALSE;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_KeyAt(const Tlps_Value *value,
                             size_t index,
                             Tlps_TextView *out_key)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_key == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_key->data = NULL;
    out_key->length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (index >= semantic->key_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_key = semantic->keys[index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_CopyNumber(const Tlps_Value *value,
                                  Tlps_OwnedBuffer *out_number)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    const Tlps_Document *document;
    Tlps_Status status;

    if (out_number == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_number->data = NULL;
    out_number->length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (semantic->category != TLPS_VALUE_NUMBER)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    document = tlps_value_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    status = tlps_owned_alloc(&document->allocator,
                              semantic->raw_number.length,
                              out_number);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (semantic->raw_number.length != 0u)
    {
        memcpy(out_number->data,
               semantic->raw_number.data,
               semantic->raw_number.length);
    }
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_UnionPathAt(const Tlps_Value *value,
                                   size_t index,
                                   Tlps_TextView *out_branch)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);

    if (out_branch == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_branch->data = NULL;
    out_branch->length = 0u;
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= semantic->union_path_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_branch = semantic->union_path[index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Value_ChildrenBegin(const Tlps_Value *value,
                                     Tlps_Iterator **out_iterator)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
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
    if (semantic->category != TLPS_VALUE_ARRAY &&
        semantic->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    document = tlps_value_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    count = semantic->category == TLPS_VALUE_ARRAY ? semantic->child_count
                                                   : semantic->entry_count;
    return tlps_iterator_create(&document->allocator,
                                TLPS_ITERATOR_VALUE_CHILDREN,
                                semantic,
                                document,
                                count,
                                out_iterator);
}
