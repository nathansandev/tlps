#include "resolver/resolver_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_DiagnosticCode string_error_code(Tlps_TextView error)
{
    if (error.data == NULL) return TLPS_DIAGNOSTIC_SYNTAX;
    if (strstr(error.data, "unknown escape") != NULL)
        return TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE;
    if (strstr(error.data, "truncated numeric") != NULL)
        return TLPS_DIAGNOSTIC_TRUNCATED_NUMERIC_ESCAPE;
    if (strstr(error.data, "invalid numeric") != NULL)
        return TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE;
    if (strstr(error.data, "scalar") != NULL)
        return TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE;
    if (strstr(error.data, "control") != NULL)
        return TLPS_DIAGNOSTIC_UNESCAPED_CONTROL;
    if (strstr(error.data, "UTF-8") != NULL)
        return TLPS_DIAGNOSTIC_INVALID_STRING_UTF8;
    if (strstr(error.data, "unterminated") != NULL)
        return TLPS_DIAGNOSTIC_UNTERMINATED_STRING;
    return TLPS_DIAGNOSTIC_SYNTAX;
}

static Tlps_TextView path_index(Tlps_Resolver *resolver,
                                Tlps_TextView path,
                                size_t index)
{
    char digits[3u * sizeof(size_t) + 1u];
    size_t end = sizeof(digits);
    size_t length;

    digits[--end] = '\0';
    do
    {
        digits[--end] = (char)('0' + (index % 10u));
        index /= 10u;
    } while (index != 0u);
    length = sizeof(digits) - end - 1u;
    return tlps_semantic_path_append(resolver,
                                     path,
                                     (Tlps_TextView){digits + end, length});
}

static void adjust_array_mismatch(Tlps_Resolver *resolver,
                                  size_t diagnostic_mark,
                                  const Tlps_AstValue *array,
                                  size_t index)
{
    Tlps_SemanticResult *result = resolver->result;
    Tlps_SemanticDiagnostic *diagnostic;
    const Tlps_AstValue *element;

    if (result->diagnostic_count <= diagnostic_mark ||
        result->diagnostic_count - diagnostic_mark != 1u)
    {
        return;
    }
    diagnostic = &result->diagnostics[result->diagnostic_count - 1u];
    if (diagnostic->code != TLPS_DIAGNOSTIC_TYPE_MISMATCH ||
        index >= array->element_count || array->elements == NULL)
    {
        return;
    }
    element = array->elements[index];
    if (array->element_count == 1u && element != NULL &&
        element->kind <= TLPS_AST_VALUE_NUMBER)
    {
        diagnostic->span = array->span;
        return;
    }
    if (element != NULL && element->kind == TLPS_AST_VALUE_STRING)
    {
        if (diagnostic->span.start.byte_offset != UINT64_MAX)
        {
            ++diagnostic->span.start.byte_offset;
        }
        if (diagnostic->span.start.column != UINT32_MAX)
        {
            ++diagnostic->span.start.column;
        }
    }
}

static Tlps_Status rebase_value_paths(Tlps_Resolver *resolver,
                                      Tlps_SemanticValue *value,
                                      Tlps_TextView path)
{
    if (value == NULL) return TLPS_STATUS_OK;
    value->path = path;
    for (size_t index = 0u; index < value->child_count; ++index)
    {
        Tlps_TextView child_path = path_index(resolver, path, index);
        Tlps_Status status;

        if (child_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        status = rebase_value_paths(resolver, value->children[index], child_path);
        if (status != TLPS_STATUS_OK) return status;
    }
    for (size_t index = 0u; index < value->entry_count; ++index)
    {
        Tlps_SemanticEntry *entry = value->entries[index];
        Tlps_TextView child_path;
        Tlps_Status status;

        if (entry == NULL) continue;
        child_path = tlps_semantic_path_append(resolver, path, entry->key);
        if (child_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        status = rebase_value_paths(resolver, entry->value, child_path);
        if (status != TLPS_STATUS_OK) return status;
    }
    return TLPS_STATUS_OK;
}

static Tlps_SemanticType *base_type(Tlps_SemanticType *type)
{
    return tlps_unwrap_alias(type);
}

static Tlps_SemanticType *array_element(Tlps_SemanticType *type,
                                        size_t index)
{
    Tlps_SemanticType *base = base_type(type);

    if (base == NULL) return NULL;
    if (base->kind == TLPS_TYPE_ARRAY && base->argument_count == 1u)
        return base->arguments[0];
    if (base->kind == TLPS_TYPE_TUPLE && index < base->argument_count)
        return base->arguments[index];
    return NULL;
}

static Tlps_SemanticType *map_element(Tlps_SemanticType *type)
{
    Tlps_SemanticType *base = base_type(type);

    if (base != NULL && base->kind == TLPS_TYPE_MAP && base->argument_count == 1u)
        return base->arguments[0];
    return NULL;
}

static Tlps_Status append_key(Tlps_Resolver *resolver,
                              Tlps_SemanticValue *value,
                              Tlps_TextView key,
                              Tlps_Bool quoted,
                              Tlps_SourceSpan span)
{
    size_t count = value->key_count + 1u;
    Tlps_TextView *keys = (Tlps_TextView *)tlps_semantic_alloc(
        resolver, count * sizeof(*keys));
    Tlps_Bool *quoted_keys = (Tlps_Bool *)tlps_semantic_alloc(
        resolver, count * sizeof(*quoted_keys));
    Tlps_SourceSpan *spans = (Tlps_SourceSpan *)tlps_semantic_alloc(
        resolver, count * sizeof(*spans));

    if (keys == NULL || quoted_keys == NULL || spans == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    if (value->key_count != 0u)
    {
        memcpy(keys, value->keys, value->key_count * sizeof(*keys));
        memcpy(quoted_keys,
               value->quoted_keys,
               value->key_count * sizeof(*quoted_keys));
        memcpy(spans, value->key_spans, value->key_count * sizeof(*spans));
    }
    keys[value->key_count] = key;
    quoted_keys[value->key_count] = quoted;
    spans[value->key_count] = span;
    value->keys = keys;
    value->quoted_keys = quoted_keys;
    value->key_spans = spans;
    value->key_count = count;
    return TLPS_STATUS_OK;
}

static Tlps_Status append_entry(Tlps_Resolver *resolver,
                                Tlps_SemanticValue *value,
                                Tlps_SemanticEntry *entry)
{
    size_t capacity = value->entry_count;
    if (capacity == 0u) capacity = 8u;
    if (value->entry_count == capacity) capacity *= 2u;
    else capacity = value->entry_count + 1u;
    {
        Tlps_SemanticEntry **entries = (Tlps_SemanticEntry **)tlps_semantic_alloc(
            resolver, capacity * sizeof(*entries));
        if (entries == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        if (value->entry_count != 0u)
        {
            memcpy(entries,
                   value->entries,
                   value->entry_count * sizeof(*entries));
        }
        entries[value->entry_count] = entry;
        value->entries = entries;
        ++value->entry_count;
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status append_view(Tlps_Resolver *resolver,
                               Tlps_TextView **items,
                               size_t *count,
                               Tlps_TextView item)
{
    return tlps_semantic_append_view(resolver, items, count, item);
}

static Tlps_Status append_dependency(Tlps_Resolver *resolver,
                                     Tlps_SemanticDeclaration *declaration,
                                     Tlps_TextView name)
{
    for (size_t index = 0u; index < declaration->dependency_count; ++index)
    {
        if (tlps_semantic_text_equal(declaration->dependencies[index], name) ==
            TLPS_TRUE)
        {
            return TLPS_STATUS_OK;
        }
    }
    return tlps_semantic_append_view(resolver,
                                    &declaration->dependencies,
                                    &declaration->dependency_count,
                                    name);
}

static Tlps_Status resolve_entries(Tlps_Resolver *resolver,
                                   Tlps_SemanticValue *out,
                                   const Tlps_AstEntry *const *entries,
                                   size_t entry_count,
                                   Tlps_SemanticType *expected,
                                   Tlps_TextView path)
{
    Tlps_SemanticType *element_type = map_element(expected);
    int64_t key_bytes = 0;

    if (entry_count > resolver->limits.max_map_entries)
    {
        Tlps_SourceSpan span = out->span;
        size_t overflow_index = (size_t)resolver->limits.max_map_entries;

        if (overflow_index < entry_count && entries[overflow_index] != NULL)
        {
            const Tlps_AstEntry *overflow = entries[overflow_index];

            if (overflow->value != NULL &&
                overflow->value->span.end.byte_offset >
                    overflow->value->span.start.byte_offset)
            {
                span = overflow->value->span;
            }
            else if (overflow->span.end.byte_offset >
                     overflow->span.start.byte_offset)
            {
                span = overflow->span;
            }
        }
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            span,
            path,
            tlps_semantic_text("maximum object entry count exceeded"));
    }
    if (entry_count > resolver->limits.max_total_map_entries -
                          resolver->total_map_entries)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            out->span,
            path,
            tlps_semantic_text("total map entry limit exceeded"));
    }
    for (size_t index = 0u; index < entry_count; ++index)
    {
        const Tlps_AstEntry *source = entries[index];

        if (source == NULL || source->error.data != NULL ||
            source->kind == TLPS_AST_ENTRY_ERROR)
        {
            return tlps_semantic_problem(resolver,
                                         TLPS_DIAGNOSTIC_SYNTAX,
                                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                         source == NULL ? out->span : source->span,
                                          path,
                                          tlps_semantic_text("malformed object entry"));
        }
        if (source->key.length > resolver->limits.max_string_bytes)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                source->key_span,
                path,
                tlps_semantic_text("object key length exceeds configured limit"));
        }
        if (key_bytes > INT64_MAX - (int64_t)source->key.length ||
            key_bytes + (int64_t)source->key.length >
                (int64_t)resolver->limits.max_key_bytes)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                source->key_span,
                path,
                tlps_semantic_text("object key byte limit exceeded"));
        }
        key_bytes += (int64_t)source->key.length;
    }
    resolver->total_map_entries += entry_count;
    for (size_t index = 0u; index < entry_count; ++index)
    {
        const Tlps_AstEntry *source = entries[index];
        Tlps_TextView child_path;
        Tlps_SemanticValue *child = NULL;
        Tlps_SemanticEntry *entry;
        Tlps_Status status;

        child_path = tlps_semantic_path_append(resolver, path, source->key);
        if (child_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        for (size_t prior = 0u; prior < out->key_count; ++prior)
        {
            if (tlps_semantic_text_equal(out->keys[prior], source->key) == TLPS_TRUE)
            {
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_DUPLICATE_KEY,
                    TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                    source->key_span,
                    child_path,
                    tlps_semantic_text("duplicate object key"));
            }
        }
        status = tlps_resolve_value(resolver,
                                    source->value,
                                    element_type,
                                    child_path,
                                    &child);
        if (status != TLPS_STATUS_OK) return status;
        entry = (Tlps_SemanticEntry *)tlps_semantic_alloc(resolver, sizeof(*entry));
        if (entry == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        entry->key = source->key;
        entry->raw_key = source->key_raw;
        entry->cooked_key = source->key_cooked;
        entry->quoted = source->key_quoted;
        entry->span = source->span;
        entry->key_span = source->key_span;
        entry->value = child;
        entry->state = TLPS_SEMANTIC_EXPLICIT;
        status = append_entry(resolver, out, entry);
        if (status != TLPS_STATUS_OK) return status;
        status = append_key(resolver,
                            out,
                            source->key,
                            source->key_quoted,
                            source->key_span);
        if (status != TLPS_STATUS_OK) return status;
    }
    return TLPS_STATUS_OK;
}

static Tlps_Status resolve_struct_value(Tlps_Resolver *resolver,
                                        const Tlps_AstValue *node,
                                        Tlps_SemanticType *expected,
                                        Tlps_TextView path,
                                        Tlps_SemanticValue **out_value)
{
    Tlps_SemanticType *type = tlps_semantic_lookup_type(resolver,
                                                        node->struct_name);
    Tlps_SemanticStruct *structure;
    Tlps_SemanticValue *value;
    Tlps_Status status;

    if (type == NULL || type->kind != TLPS_TYPE_STRUCT)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_UNKNOWN_STRUCT,
            TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
            node->struct_name_span,
            path,
            tlps_semantic_text("unknown struct type"));
    }
    structure = type->structure;
    value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_OBJECT);
    if (value == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
    value->span = node->span;
    value->struct_name = node->struct_name;
    value->forced = node->forced;
    value->state = node->forced == TLPS_TRUE ? TLPS_SEMANTIC_FORCED
                                             : TLPS_SEMANTIC_EXPLICIT;
    value->path = path;
    value->type = type;
    value->dynamic_type = type;
        for (size_t index = 0u; index < structure->field_count; ++index)
        {
            Tlps_SemanticField *field = structure->fields[index];
            if (field->default_value == NULL) continue;
            {
                Tlps_SemanticValue *copy = tlps_semantic_value_clone(
                    resolver->arena, field->default_value);
                Tlps_SemanticEntry *entry;
                if (copy == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
                if (expected == NULL && field->type != NULL)
                {
                    Tlps_TextView default_path = tlps_semantic_path_append(
                        resolver, path, field->name);
                    if (default_path.data == NULL)
                        return TLPS_STATUS_OUT_OF_MEMORY;
                    status = tlps_validate_value(
                        resolver,
                        copy,
                        field->type,
                        default_path);
                if (status != TLPS_STATUS_OK) return status;
            }
            copy->state = TLPS_SEMANTIC_DEFAULT;
            if (field->explicit_type == TLPS_FALSE)
            {
                copy->declared_type = NULL;
            }
            entry = (Tlps_SemanticEntry *)tlps_semantic_alloc(resolver,
                                                              sizeof(*entry));
            if (entry == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            entry->key = field->name;
            entry->key_span = field->name_span;
            entry->span = field->span;
            entry->value = copy;
            entry->state = TLPS_SEMANTIC_DEFAULT;
            status = append_entry(resolver, value, entry);
            if (status != TLPS_STATUS_OK) return status;
            status = append_key(resolver,
                                value,
                                field->name,
                                TLPS_FALSE,
                                field->name_span);
            if (status != TLPS_STATUS_OK) return status;
        }
    }
    for (size_t index = 0u; index < node->entry_count; ++index)
    {
        const Tlps_AstEntry *source = node->entries[index];
        Tlps_SemanticField *field;
        Tlps_SemanticValue *child = NULL;
        Tlps_TextView child_path;
        size_t entry_index = SIZE_MAX;

        if (source == NULL || source->error.data != NULL ||
            source->kind == TLPS_AST_ENTRY_ERROR)
        {
            return tlps_semantic_problem(resolver,
                                         TLPS_DIAGNOSTIC_SYNTAX,
                                         TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                source == NULL ? node->span : source->span,
                path,
                tlps_semantic_text("malformed struct entry"));
        }
        child_path = tlps_semantic_path_append(resolver, path, source->key);
        if (child_path.data == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        for (size_t prior = 0u; prior < index; ++prior)
        {
            if (tlps_semantic_text_equal(node->entries[prior]->key,
                                         source->key) == TLPS_TRUE)
            {
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_DUPLICATE_FIELD,
                    TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                    source->key_span,
                    child_path,
                    tlps_semantic_text("duplicate struct field"));
            }
        }
        field = tlps_find_field(structure, source->key);
        if (field == NULL && node->forced == TLPS_FALSE)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_INVALID_OBJECT_KEY,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                source->key_span,
                child_path,
                tlps_semantic_text("unknown struct field"));
        }
        status = tlps_resolve_value(resolver,
                                    source->value,
                                    field == NULL ? NULL : field->type,
                                    child_path,
                                    &child);
        if (status != TLPS_STATUS_OK) return status;
        if (field == NULL)
        {
            child->extra = TLPS_TRUE;
            child->state = TLPS_SEMANTIC_EXTRA;
            status = tlps_infer_value(resolver, child, child_path);
            if (status != TLPS_STATUS_OK) return status;
        }
        else
        {
            child->state = TLPS_SEMANTIC_EXPLICIT;
            if (field->explicit_type == TLPS_FALSE)
            {
                child->declared_type = NULL;
            }
            for (size_t prior = 0u; prior < value->entry_count; ++prior)
            {
                if (tlps_semantic_text_equal(value->entries[prior]->key,
                                             source->key) == TLPS_TRUE)
                {
                    entry_index = prior;
                    break;
                }
            }
        }
        if (entry_index != SIZE_MAX)
        {
            value->entries[entry_index]->value = child;
            value->entries[entry_index]->state = TLPS_SEMANTIC_EXPLICIT;
        }
        else
        {
            Tlps_SemanticEntry *entry = (Tlps_SemanticEntry *)tlps_semantic_alloc(
                resolver, sizeof(*entry));
            if (entry == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            entry->key = source->key;
            entry->raw_key = source->key_raw;
            entry->cooked_key = source->key_cooked;
            entry->quoted = source->key_quoted;
            entry->span = source->span;
            entry->key_span = source->key_span;
            entry->value = child;
            entry->state = TLPS_SEMANTIC_EXPLICIT;
            status = append_entry(resolver, value, entry);
            if (status != TLPS_STATUS_OK) return status;
            status = append_key(resolver,
                                value,
                                source->key,
                                source->key_quoted,
                                source->key_span);
            if (status != TLPS_STATUS_OK) return status;
        }
        status = append_view(resolver,
                             &value->supplied_fields,
                             &value->supplied_field_count,
                             source->key);
        if (status != TLPS_STATUS_OK) return status;
    }
    for (size_t index = 0u; index < structure->field_count; ++index)
    {
        Tlps_SemanticField *field = structure->fields[index];
        Tlps_Bool supplied = TLPS_FALSE;
        for (size_t supplied_index = 0u;
             supplied_index < value->supplied_field_count;
             ++supplied_index)
        {
            if (tlps_semantic_text_equal(value->supplied_fields[supplied_index],
                                         field->name) == TLPS_TRUE)
            {
                supplied = TLPS_TRUE;
                break;
            }
        }
        if (field->required == TLPS_TRUE && supplied == TLPS_FALSE)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_MISSING_REQUIRED_FIELD,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                node->span,
                path,
                tlps_semantic_text("missing required struct field"));
        }
        if (field->optional == TLPS_TRUE && supplied == TLPS_FALSE &&
            field->has_default == TLPS_FALSE)
        {
            status = append_view(resolver,
                                 &value->absent_fields,
                                 &value->absent_field_count,
                                 field->name);
            if (status != TLPS_STATUS_OK) return status;
        }
    }
    if (expected != NULL)
    {
        status = tlps_validate_value(resolver, value, expected, path);
        if (status != TLPS_STATUS_OK) return status;
    }
    *out_value = value;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_resolve_value(Tlps_Resolver *resolver,
                               const Tlps_AstValue *node,
                               Tlps_SemanticType *expected,
                               Tlps_TextView path,
                               Tlps_SemanticValue **out_value)
{
    Tlps_SemanticValue *value = NULL;
    Tlps_Status status = TLPS_STATUS_OK;

    if (out_value == NULL) return TLPS_STATUS_INVALID_ARGUMENT;
    *out_value = NULL;
    if (node == NULL)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     (Tlps_SourceSpan){{0u, 1u, 1u}, {0u, 1u, 1u}},
                                     path,
                                     tlps_semantic_text("missing value"));
    }
    if (node->kind == TLPS_AST_VALUE_ERROR || node->error.data != NULL)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_SYNTAX,
                                     TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                     node->span,
                                     path,
                                     node->error.data == NULL
                                         ? tlps_semantic_text("malformed value")
                                         : node->error);
    }
    ++resolver->value_nodes;
    if (resolver->value_nodes > resolver->limits.max_value_nodes)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_LIMIT,
                                     TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                                     node->span,
                                     path,
                                     tlps_semantic_text("value node limit exceeded"));
    }
    ++resolver->value_depth;
    if (resolver->value_depth > resolver->limits.max_depth)
    {
        --resolver->value_depth;
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_LIMIT,
                                     TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                                     node->span,
                                     path,
                                     tlps_semantic_text("maximum value depth exceeded"));
    }
    if (node->kind == TLPS_AST_VALUE_REF)
    {
        Tlps_SemanticValue *target = tlps_semantic_lookup_value(resolver,
                                                                node->name);
        if (target == NULL)
        {
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_UNKNOWN_REFERENCE,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                node->name_span,
                path,
                tlps_semantic_text("reference must name an earlier const"));
            goto done;
        }
        ++resolver->reference_work;
        if (resolver->reference_work > resolver->limits.max_const_reference_work)
        {
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_REFERENCE_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                node->name_span,
                path,
                tlps_semantic_text("constant reference work limit exceeded"));
            goto done;
        }
        value = tlps_semantic_value_clone(resolver->arena, target);
        if (value == NULL)
        {
            status = TLPS_STATUS_OUT_OF_MEMORY;
            goto done;
        }
        status = rebase_value_paths(resolver, value, path);
        if (status != TLPS_STATUS_OK) goto done;
        value->span = node->span;
        /* Preserve the ultimate named constant; nested clones keep the first. */
        if (value->reference.length == 0u)
        {
            value->reference = node->name;
        }
        if (value->reference_target == NULL)
        {
            value->reference_target = target;
        }
        /* Nested reference clones do not inherit declaration-site origin. */
        value->origin = (Tlps_TextView){NULL, 0u};
        if (resolver->current != NULL)
        {
            status = append_dependency(resolver, resolver->current, node->name);
            if (status != TLPS_STATUS_OK) goto done;
        }
        if (expected != NULL)
            status = tlps_validate_value(resolver, value, expected, path);
        goto done;
    }
    switch (node->kind)
    {
    case TLPS_AST_VALUE_NULL:
        value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_NULL);
        break;
    case TLPS_AST_VALUE_BOOL:
        value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_BOOL);
        if (value != NULL) value->boolean = node->boolean;
        break;
    case TLPS_AST_VALUE_STRING:
        if (node->cook_error.data != NULL)
        {
            status = tlps_semantic_problem(resolver,
                                           string_error_code(node->cook_error),
                                           TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                           node->cook_error_span,
                                           path,
                                           node->cook_error);
            goto done;
        }
        if (node->cooked.length > resolver->limits.max_string_bytes)
        {
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                node->span,
                path,
                tlps_semantic_text("string length exceeds configured limit"));
            goto done;
        }
        value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_STRING);
        if (value != NULL)
        {
            value->string_value = node->cooked;
            value->raw_string = node->raw;
        }
        break;
    case TLPS_AST_VALUE_NUMBER:
        status = Tlps_Number_Validate(node->raw, &resolver->limits);
        if (status == TLPS_STATUS_LIMIT_EXCEEDED)
        {
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                node->span,
                path,
                tlps_semantic_text("number digit or exponent limit exceeded"));
            goto done;
        }
        if (status != TLPS_STATUS_OK)
        {
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_INVALID_NUMBER,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                node->span,
                path,
                tlps_semantic_text("invalid number literal"));
            goto done;
        }
        value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_NUMBER);
        if (value != NULL) value->raw_number = node->raw;
        break;
    case TLPS_AST_VALUE_ARRAY:
        if (node->element_count > resolver->limits.max_array_entries)
        {
            Tlps_SourceSpan span = node->span;
            size_t overflow_index = (size_t)resolver->limits.max_array_entries;

            if (overflow_index < node->element_count &&
                node->elements != NULL &&
                node->elements[overflow_index] != NULL &&
                node->elements[overflow_index]->span.end.byte_offset >
                    node->elements[overflow_index]->span.start.byte_offset)
            {
                span = node->elements[overflow_index]->span;
            }
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                span,
                path,
                tlps_semantic_text("array entry limit exceeded"));
            goto done;
        }
        if (node->element_count > resolver->limits.max_total_array_entries -
                                  resolver->total_array_entries)
        {
            status = tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_LIMIT,
                TLPS_DIAGNOSTIC_PHASE_RESOLUTION,
                node->span,
                path,
                tlps_semantic_text("total array entry limit exceeded"));
            goto done;
        }
        resolver->total_array_entries += node->element_count;
        value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_ARRAY);
        if (value == NULL)
        {
            status = TLPS_STATUS_OUT_OF_MEMORY;
            goto done;
        }
        value->span = node->span;
        value->path = path;
        value->child_count = node->element_count;
        if (node->element_count != 0u)
        {
            value->children = (Tlps_SemanticValue **)tlps_semantic_alloc(
                resolver, node->element_count * sizeof(*value->children));
            if (value->children == NULL)
            {
                status = TLPS_STATUS_OUT_OF_MEMORY;
                goto done;
            }
        }
        for (size_t index = 0u; index < node->element_count; ++index)
        {
            Tlps_TextView child_path = path_index(resolver, path, index);
            size_t diagnostic_mark = resolver->result->diagnostic_count;

            if (child_path.data == NULL)
            {
                status = TLPS_STATUS_OUT_OF_MEMORY;
                goto done;
            }
            status = tlps_resolve_value(resolver,
                                        node->elements[index],
                                        array_element(expected, index),
                                        child_path,
                                        &value->children[index]);
            if (status != TLPS_STATUS_OK)
            {
                adjust_array_mismatch(resolver,
                                      diagnostic_mark,
                                      node,
                                      index);
                goto done;
            }
        }
        break;
    case TLPS_AST_VALUE_OBJECT:
        value = tlps_semantic_value_new(resolver->arena, TLPS_VALUE_OBJECT);
        if (value == NULL)
        {
            status = TLPS_STATUS_OUT_OF_MEMORY;
            goto done;
        }
        value->span = node->span;
        value->path = path;
        status = resolve_entries(resolver,
                                 value,
                                 (const Tlps_AstEntry *const *)node->entries,
                                 node->entry_count,
                                 expected,
                                 path);
        if (status != TLPS_STATUS_OK) goto done;
        break;
    case TLPS_AST_VALUE_STRUCT:
        status = resolve_struct_value(resolver,
                                      node,
                                      expected,
                                      path,
                                      &value);
        if (status != TLPS_STATUS_OK) goto done;
        break;
    default:
        status = tlps_semantic_problem(resolver,
                                       TLPS_DIAGNOSTIC_SYNTAX,
                                       TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                                       node->span,
                                       path,
                                       tlps_semantic_text("unsupported value kind"));
        goto done;
    }
    if (value == NULL)
    {
        status = TLPS_STATUS_OUT_OF_MEMORY;
        goto done;
    }
    value->span = node->span;
    value->path = path;
    if (expected == NULL)
        status = tlps_infer_value(resolver, value, path);
    else
        status = tlps_validate_value(resolver, value, expected, path);
done:
    --resolver->value_depth;
    if (status == TLPS_STATUS_OK)
    {
        *out_value = value;
    }
    return status;
}
