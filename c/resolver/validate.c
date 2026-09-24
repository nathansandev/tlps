#include "resolver/resolver_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct UnionCandidate
{
    Tlps_SemanticType *type;
    Tlps_TextView label;
    Tlps_TextView *path;
    size_t path_count;
} UnionCandidate;

static Tlps_Bool type_identity_equal(const Tlps_SemanticType *left,
                                     const Tlps_SemanticType *right)
{
    return left != NULL && right != NULL &&
                   tlps_semantic_text_equal(left->identity, right->identity) ==
                       TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static size_t entry_index(Tlps_SemanticValue *value, Tlps_TextView key)
{
    if (value == NULL) return SIZE_MAX;
    for (size_t index = 0u; index < value->entry_count; ++index)
    {
        if (tlps_semantic_text_equal(value->entries[index]->key, key) == TLPS_TRUE)
            return index;
    }
    return SIZE_MAX;
}

static Tlps_Bool requires_discriminator(Tlps_SemanticType *type)
{
    while (type != NULL && type->kind == TLPS_TYPE_ALIAS)
    {
        if (type->requires_discriminator == TLPS_TRUE) return TLPS_TRUE;
        type = type->underlying;
    }
    return type != NULL && type->kind == TLPS_TYPE_UNION &&
                   type->requires_discriminator == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Status candidate_append(Tlps_Resolver *resolver,
                                    UnionCandidate **items,
                                    size_t *count,
                                    size_t *capacity,
                                    Tlps_SemanticType *type,
                                    Tlps_TextView *path,
                                    size_t path_count)
{
    UnionCandidate *replacement;
    size_t new_capacity;

    if (*count == *capacity)
    {
        new_capacity = *capacity == 0u ? 8u : *capacity * 2u;
        if (new_capacity < *capacity) return TLPS_STATUS_OVERFLOW;
        replacement = (UnionCandidate *)tlps_semantic_alloc(
            resolver, new_capacity * sizeof(*replacement));
        if (replacement == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        if (*count != 0u)
        {
            memcpy(replacement, *items, *count * sizeof(*replacement));
        }
        *items = replacement;
        *capacity = new_capacity;
    }
    (*items)[*count].type = type;
    (*items)[*count].label = type == NULL ? (Tlps_TextView){NULL, 0u}
                                         : type->name;
    (*items)[*count].path = path;
    (*items)[*count].path_count = path_count;
    ++*count;
    return TLPS_STATUS_OK;
}

static Tlps_Status collect_candidates(Tlps_Resolver *resolver,
                                      Tlps_SemanticType *type,
                                      Tlps_TextView *path,
                                      size_t path_count,
                                      UnionCandidate **items,
                                      size_t *count,
                                      size_t *capacity)
{
    Tlps_TextView *next_path = path;
    size_t next_count = path_count;

    if (type == NULL) return TLPS_STATUS_OK;
    if (type->kind == TLPS_TYPE_ALIAS && type->underlying != NULL &&
        type->underlying->kind == TLPS_TYPE_UNION)
    {
        if (type->name.length != 0u)
        {
            next_path = (Tlps_TextView *)tlps_semantic_alloc(
                resolver, (path_count + 1u) * sizeof(*next_path));
            if (next_path == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            if (path_count != 0u)
                memcpy(next_path, path, path_count * sizeof(*next_path));
            next_path[path_count] = type->name;
            next_count = path_count + 1u;
        }
        return collect_candidates(resolver,
                                  type->underlying,
                                  next_path,
                                  next_count,
                                  items,
                                  count,
                                  capacity);
    }
    if (type->kind == TLPS_TYPE_UNION)
    {
        if (type->name.length != 0u)
        {
            next_path = (Tlps_TextView *)tlps_semantic_alloc(
                resolver, (path_count + 1u) * sizeof(*next_path));
            if (next_path == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            if (path_count != 0u)
                memcpy(next_path, path, path_count * sizeof(*next_path));
            next_path[path_count] = type->name;
            next_count = path_count + 1u;
        }
        for (size_t index = 0u; index < type->branch_count; ++index)
        {
            Tlps_Status status = collect_candidates(resolver,
                                                     type->branches[index],
                                                     next_path,
                                                     next_count,
                                                     items,
                                                     count,
                                                     capacity);
            if (status != TLPS_STATUS_OK) return status;
        }
        return TLPS_STATUS_OK;
    }
    /* Leaf candidates include the named leaf label in the union path. */
    if (type->name.length != 0u)
    {
        next_path = (Tlps_TextView *)tlps_semantic_alloc(
            resolver, (path_count + 1u) * sizeof(*next_path));
        if (next_path == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        if (path_count != 0u)
            memcpy(next_path, path, path_count * sizeof(*next_path));
        next_path[path_count] = type->name;
        next_count = path_count + 1u;
    }
    return candidate_append(resolver,
                            items,
                            count,
                            capacity,
                            type,
                            next_path,
                            next_count);
}

static Tlps_Bool scalar_equal(const Tlps_SemanticValue *left,
                              const Tlps_SemanticValue *right,
                              Tlps_Resolver *resolver)
{
    Tlps_Bool equal;

    if (left == NULL || right == NULL || left->category != right->category)
        return TLPS_FALSE;
    switch (left->category)
    {
    case TLPS_VALUE_NULL:
        return TLPS_TRUE;
    case TLPS_VALUE_BOOL:
        return left->boolean == right->boolean ? TLPS_TRUE : TLPS_FALSE;
    case TLPS_VALUE_STRING:
        return tlps_semantic_text_equal(left->string_value,
                                        right->string_value);
    case TLPS_VALUE_NUMBER:
        if (Tlps_Number_EqualWithLimits(left->raw_number,
                                        right->raw_number,
                                        &resolver->limits,
                                        &equal) != TLPS_STATUS_OK)
            return TLPS_FALSE;
        return equal;
    default:
        return TLPS_FALSE;
    }
}

static Tlps_Status type_mismatch(Tlps_Resolver *resolver,
                                 Tlps_SourceSpan span,
                                 Tlps_TextView path)
{
    return tlps_semantic_problem(resolver,
                                 TLPS_DIAGNOSTIC_TYPE_MISMATCH,
                                 TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                                 span,
                                 path,
                                 tlps_semantic_text("value does not match its type"));
}

static Tlps_Status validate_number(Tlps_Resolver *resolver,
                                   Tlps_SemanticValue *value,
                                   Tlps_SemanticType *type,
                                   Tlps_TextView path)
{
    Tlps_Status status;
    Tlps_SemanticType *base = tlps_unwrap_alias(type);
    unsigned bits = 0u;
    int64_t signed_value;
    uint64_t unsigned_value;
    float float32_value;
    double float64_value;

    if (base == NULL || value->category != TLPS_VALUE_NUMBER)
        return type_mismatch(resolver, value->span, path);
    switch (base->kind)
    {
    case TLPS_TYPE_NUMBER:
        status = Tlps_Number_Validate(value->raw_number, &resolver->limits);
        break;
    case TLPS_TYPE_INT8:
    case TLPS_TYPE_INT16:
    case TLPS_TYPE_INT32:
    case TLPS_TYPE_INT64:
        bits = base->kind == TLPS_TYPE_INT8
                   ? 8u
                   : (base->kind == TLPS_TYPE_INT16
                          ? 16u
                          : (base->kind == TLPS_TYPE_INT32 ? 32u : 64u));
        status = Tlps_Number_ToSigned(value->raw_number,
                                      bits,
                                      &resolver->limits,
                                      &signed_value);
        break;
    case TLPS_TYPE_UINT8:
    case TLPS_TYPE_UINT16:
    case TLPS_TYPE_UINT32:
    case TLPS_TYPE_UINT64:
        bits = base->kind == TLPS_TYPE_UINT8
                   ? 8u
                   : (base->kind == TLPS_TYPE_UINT16
                          ? 16u
                          : (base->kind == TLPS_TYPE_UINT32 ? 32u : 64u));
        status = Tlps_Number_ToUnsigned(value->raw_number,
                                        bits,
                                        &resolver->limits,
                                        &unsigned_value);
        break;
    case TLPS_TYPE_FLOAT32:
        status = Tlps_Number_ToFloat32(value->raw_number,
                                       &resolver->limits,
                                       &float32_value);
        break;
    case TLPS_TYPE_FLOAT64:
        status = Tlps_Number_ToFloat64(value->raw_number,
                                       &resolver->limits,
                                       &float64_value);
        break;
    default:
        return type_mismatch(resolver, value->span, path);
    }
    if (status != TLPS_STATUS_OK)
    {
        return tlps_semantic_problem(resolver,
                                     status == TLPS_STATUS_LIMIT_EXCEEDED
                                         ? TLPS_DIAGNOSTIC_LIMIT
                                         : TLPS_DIAGNOSTIC_NUMERIC_RANGE,
                                     TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                                     value->span,
                                     path,
                                     tlps_semantic_text("number cannot be represented by type"));
    }
    return TLPS_STATUS_OK;
}

static void remove_discriminator(Tlps_Resolver *resolver,
                                 Tlps_SemanticValue *value,
                                 size_t index)
{
    size_t entry_count;

    if (value == NULL || index >= value->entry_count) return;
    entry_count = value->entry_count;
    for (size_t cursor = index + 1u; cursor < entry_count; ++cursor)
    {
        value->entries[cursor - 1u] = value->entries[cursor];
    }
    --value->entry_count;
    for (size_t cursor = index + 1u; cursor < value->key_count; ++cursor)
    {
        value->keys[cursor - 1u] = value->keys[cursor];
        value->quoted_keys[cursor - 1u] = value->quoted_keys[cursor];
        value->key_spans[cursor - 1u] = value->key_spans[cursor];
    }
    if (value->key_count != 0u) --value->key_count;
    (void)resolver;
}

static Tlps_Status validate_union(Tlps_Resolver *resolver,
                                  Tlps_SemanticValue *value,
                                  Tlps_SemanticType *expected,
                                  Tlps_TextView path)
{
    UnionCandidate *candidates = NULL;
    size_t candidate_count = 0u;
    size_t candidate_capacity = 0u;
    Tlps_TextView *empty_path = NULL;
    size_t selected_index = SIZE_MAX;
    Tlps_TextView discriminator = {NULL, 0u};
    Tlps_SourceSpan discriminator_span = value->span;
    size_t discriminator_index = SIZE_MAX;
    Tlps_Bool has_discriminator = TLPS_FALSE;
    Tlps_Status status;

    /* Top-level named unions start path collection at each branch so the
     * union's own name is not prefixed onto every candidate path. */
    if (expected != NULL && expected->kind == TLPS_TYPE_UNION)
    {
        for (size_t index = 0u; index < expected->branch_count; ++index)
        {
            status = collect_candidates(resolver,
                                        expected->branches[index],
                                        empty_path,
                                        0u,
                                        &candidates,
                                        &candidate_count,
                                        &candidate_capacity);
            if (status != TLPS_STATUS_OK) return status;
        }
    }
    else
    {
        status = collect_candidates(resolver,
                                    expected,
                                    empty_path,
                                    0u,
                                    &candidates,
                                    &candidate_count,
                                    &candidate_capacity);
        if (status != TLPS_STATUS_OK) return status;
    }
    if (candidate_count == 0u)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_UNION_NO_MATCH,
                                     TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                                     value->span,
                                     path,
                                     tlps_semantic_text("union has no branches"));
    }
    if (requires_discriminator(expected) == TLPS_TRUE &&
        value->category == TLPS_VALUE_OBJECT)
    {
        Tlps_TextView key = tlps_semantic_text("$type");
        discriminator_index = entry_index(value, key);
        if (discriminator_index != SIZE_MAX)
        {
            if (discriminator_index != 0u ||
                value->entries[discriminator_index]->quoted == TLPS_FALSE)
            {
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_DISCRIMINATOR,
                    TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                    value->span,
                    path,
                    tlps_semantic_text(
                        "discriminator must be a quoted first object key"));
            }
            discriminator_span = value->entries[discriminator_index]->key_span;
            {
                Tlps_SemanticValue *disc_value =
                    value->entries[discriminator_index]->value;
                if (disc_value == NULL || disc_value->category != TLPS_VALUE_STRING)
                {
                    return tlps_semantic_problem(
                        resolver,
                        TLPS_DIAGNOSTIC_DISCRIMINATOR,
                        TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                        discriminator_span,
                        path,
                        tlps_semantic_text("discriminator must be a string"));
                }
                discriminator = disc_value->string_value;
                has_discriminator = TLPS_TRUE;
            }
        }
        else if (value->type != NULL)
        {
            for (size_t index = 0u; index < candidate_count; ++index)
            {
                if (type_identity_equal(value->type, candidates[index].type) == TLPS_TRUE)
                {
                    selected_index = index;
                    break;
                }
            }
            if (selected_index == SIZE_MAX)
            {
                return tlps_semantic_problem(
                    resolver,
                    TLPS_DIAGNOSTIC_DISCRIMINATOR,
                    TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                    value->span,
                    path,
                    tlps_semantic_text("discriminator is required"));
            }
        }
        else
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_DISCRIMINATOR,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                value->span,
                path,
                tlps_semantic_text("discriminator is required"));
        }
    }
    if (has_discriminator == TLPS_TRUE)
    {
        for (size_t index = 0u; index < candidate_count; ++index)
        {
            if (tlps_semantic_text_equal(candidates[index].label,
                                         discriminator) == TLPS_TRUE)
            {
                selected_index = index;
                break;
            }
        }
        if (selected_index == SIZE_MAX)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_DISCRIMINATOR,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                value->span,
                path,
                tlps_semantic_text("unknown discriminator label"));
        }
    }
    if (candidate_count > resolver->limits.max_union_work - resolver->union_work)
    {
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_UNION_LIMIT,
                                     TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                                     value->span,
                                     path,
                                     tlps_semantic_text("union work limit exceeded"));
    }
    {
        size_t matches = 0u;
        Tlps_SemanticValue *matched = NULL;
        size_t matched_index = SIZE_MAX;
        Tlps_Status selected_failure = TLPS_STATUS_OK;
        size_t begin = selected_index == SIZE_MAX ? 0u : selected_index;
        size_t end = selected_index == SIZE_MAX ? candidate_count : selected_index + 1u;
        for (size_t index = begin; index < end; ++index)
        {
            size_t diagnostic_mark = resolver->result->diagnostic_count;
            Tlps_SemanticValue *copy = tlps_semantic_value_clone(
                resolver->arena, value);
            if (copy == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
            ++resolver->union_work;
            if (has_discriminator == TLPS_TRUE)
            {
                remove_discriminator(resolver, copy, discriminator_index);
            }
            status = tlps_validate_value(resolver,
                                         copy,
                                         candidates[index].type,
                                         path);
            if (status != TLPS_STATUS_OK)
            {
                selected_failure = status;
                resolver->result->diagnostic_count = diagnostic_mark;
                continue;
            }
            ++matches;
            matched = copy;
            matched_index = index;
        }
        if (matches == 0u)
        {
            if (has_discriminator == TLPS_TRUE)
            {
                return tlps_semantic_problem(
                    resolver,
                    selected_failure == TLPS_STATUS_OK
                        ? TLPS_DIAGNOSTIC_DISCRIMINATOR
                        : TLPS_DIAGNOSTIC_DISCRIMINATOR,
                    TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                    value->span,
                    path,
                    tlps_semantic_text("discriminator does not match value"));
            }
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_UNION_NO_MATCH,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                value->span,
                path,
                tlps_semantic_text("value matches no union branch"));
        }
        if (matches > 1u)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_UNION_AMBIGUOUS,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                value->span,
                path,
                tlps_semantic_text("value matches multiple union branches"));
        }
        *value = *matched;
        value->declared_type = expected;
        value->type = expected;
        value->dynamic_type = candidates[matched_index].type;
        value->union_branch = candidates[matched_index].type->identity;
        value->union_path = candidates[matched_index].path;
        value->union_path_count = candidates[matched_index].path_count;
        if (has_discriminator == TLPS_TRUE)
        {
            value->discriminator = discriminator;
            value->discriminator_span = discriminator_span;
        }
    }
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_infer_value(Tlps_Resolver *resolver,
                             Tlps_SemanticValue *value,
                             Tlps_TextView path)
{
    Tlps_SemanticType *type;

    if (value == NULL || value->type != NULL) return TLPS_STATUS_OK;
    switch (value->category)
    {
    case TLPS_VALUE_NULL:
        type = tlps_semantic_lookup_type(resolver, tlps_semantic_text("null"));
        break;
    case TLPS_VALUE_BOOL:
        type = tlps_semantic_lookup_type(resolver, tlps_semantic_text("bool"));
        break;
    case TLPS_VALUE_STRING:
        type = tlps_semantic_lookup_type(resolver, tlps_semantic_text("string"));
        break;
    case TLPS_VALUE_NUMBER:
        type = tlps_semantic_lookup_type(resolver, tlps_semantic_text("number"));
        break;
    case TLPS_VALUE_ARRAY:
    {
        Tlps_SemanticType **arguments;
        if (value->child_count == 0u)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_EMPTY_INFERENCE,
                TLPS_DIAGNOSTIC_PHASE_INFERENCE,
                value->span,
                path,
                tlps_semantic_text("empty array requires contextual type"));
        }
        for (size_t index = 0u; index < value->child_count; ++index)
        {
            Tlps_Status status = tlps_infer_value(resolver,
                                                  value->children[index],
                                                  value->children[index]->path);
            if (status != TLPS_STATUS_OK) return status;
        }
        arguments = (Tlps_SemanticType **)tlps_semantic_alloc(
            resolver, sizeof(*arguments));
        if (arguments == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        arguments[0] = value->children[0]->type;
        value->type = tlps_semantic_type_new(
            resolver->arena,
            TLPS_TYPE_ARRAY,
            (Tlps_TextView){NULL, 0u},
            (Tlps_TextView){NULL, 0u});
        if (value->type == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        value->type->arguments = arguments;
        value->type->argument_count = 1u;
        for (size_t index = 1u; index < value->child_count; ++index)
        {
            if (value->children[index]->type == NULL ||
                tlps_semantic_text_equal(value->children[index]->type->identity,
                                         arguments[0]->identity) == TLPS_FALSE)
            {
                arguments[0] = tlps_semantic_lookup_type(
                    resolver, tlps_semantic_text("any"));
                value->type->mixed = TLPS_TRUE;
                break;
            }
        }
        value->type->identity = tlps_semantic_composite_identity(
            resolver,
            TLPS_TYPE_ARRAY,
            value->type->arguments,
            value->type->argument_count);
        type = value->type;
        break;
    }
    case TLPS_VALUE_OBJECT:
    {
        Tlps_SemanticType **arguments;
        if (value->struct_name.length != 0u)
        {
            type = tlps_semantic_lookup_type(resolver, value->struct_name);
            break;
        }
        if (value->entry_count == 0u)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_EMPTY_INFERENCE,
                TLPS_DIAGNOSTIC_PHASE_INFERENCE,
                value->span,
                path,
                tlps_semantic_text("empty map requires contextual type"));
        }
        for (size_t index = 0u; index < value->entry_count; ++index)
        {
            Tlps_Status status = tlps_infer_value(
                resolver,
                value->entries[index]->value,
                value->entries[index]->value->path);
            if (status != TLPS_STATUS_OK) return status;
        }
        arguments = (Tlps_SemanticType **)tlps_semantic_alloc(
            resolver, sizeof(*arguments));
        if (arguments == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        arguments[0] = value->entries[0]->value->type;
        value->type = tlps_semantic_type_new(
            resolver->arena,
            TLPS_TYPE_MAP,
            (Tlps_TextView){NULL, 0u},
            (Tlps_TextView){NULL, 0u});
        if (value->type == NULL) return TLPS_STATUS_OUT_OF_MEMORY;
        value->type->arguments = arguments;
        value->type->argument_count = 1u;
        for (size_t index = 1u; index < value->entry_count; ++index)
        {
            if (value->entries[index]->value->type == NULL ||
                tlps_semantic_text_equal(
                    value->entries[index]->value->type->identity,
                    arguments[0]->identity) == TLPS_FALSE)
            {
                arguments[0] = tlps_semantic_lookup_type(
                    resolver, tlps_semantic_text("any"));
                value->type->mixed = TLPS_TRUE;
                break;
            }
        }
        value->type->identity = tlps_semantic_composite_identity(
            resolver,
            TLPS_TYPE_MAP,
            value->type->arguments,
            value->type->argument_count);
        type = value->type;
        break;
    }
    default:
        return tlps_semantic_problem(resolver,
                                     TLPS_DIAGNOSTIC_INFERENCE,
                                     TLPS_DIAGNOSTIC_PHASE_INFERENCE,
                                     value->span,
                                     path,
                                     tlps_semantic_text("value cannot be inferred"));
    }
    value->type = type;
    value->dynamic_type = type;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_validate_value(Tlps_Resolver *resolver,
                                Tlps_SemanticValue *value,
                                Tlps_SemanticType *expected,
                                Tlps_TextView path)
{
    Tlps_SemanticType *base;
    Tlps_Status status;

    if (value == NULL || expected == NULL)
    {
        return TLPS_STATUS_OK;
    }
    ++resolver->validation_work;
    if (resolver->validation_work > resolver->limits.max_validation_work)
    {
        return tlps_semantic_problem(
            resolver,
            TLPS_DIAGNOSTIC_VALIDATION_LIMIT,
            TLPS_DIAGNOSTIC_PHASE_VALIDATION,
            value->span,
            path,
            tlps_semantic_text("validation work limit exceeded"));
    }
    if (expected->kind == TLPS_TYPE_ALIAS)
    {
        status = tlps_validate_value(resolver, value, expected->underlying, path);
        if (status != TLPS_STATUS_OK) return status;
        value->declared_type = expected;
        value->type = expected;
        if (value->dynamic_type == NULL) value->dynamic_type = expected;
        return TLPS_STATUS_OK;
    }
    base = tlps_unwrap_alias(expected);
    if (base == NULL) return type_mismatch(resolver, value->span, path);
    if (base->kind == TLPS_TYPE_ANY)
    {
        if ((value->category == TLPS_VALUE_ARRAY ||
             value->category == TLPS_VALUE_OBJECT) &&
            value->child_count == 0u && value->entry_count == 0u &&
            value->struct_name.length == 0u)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_EMPTY_INFERENCE,
                TLPS_DIAGNOSTIC_PHASE_INFERENCE,
                value->span,
                path,
                tlps_semantic_text("empty collection requires contextual type"));
        }
        if (value->category == TLPS_VALUE_ARRAY)
        {
            for (size_t index = 0u; index < value->child_count; ++index)
            {
                status = tlps_validate_value(resolver,
                                             value->children[index],
                                             base,
                                             value->children[index]->path);
                if (status != TLPS_STATUS_OK) return status;
            }
        }
        if (value->category == TLPS_VALUE_OBJECT)
        {
            for (size_t index = 0u; index < value->entry_count; ++index)
            {
                status = tlps_validate_value(resolver,
                                             value->entries[index]->value,
                                             base,
                                             value->entries[index]->value->path);
                if (status != TLPS_STATUS_OK) return status;
            }
        }
        value->declared_type = expected;
        value->type = expected;
        if (value->dynamic_type == NULL) value->dynamic_type = expected;
        return TLPS_STATUS_OK;
    }
    if (base->kind == TLPS_TYPE_UNION)
    {
        return validate_union(resolver, value, expected, path);
    }
    switch (base->kind)
    {
    case TLPS_TYPE_NULL:
        if (value->category != TLPS_VALUE_NULL)
            return type_mismatch(resolver, value->span, path);
        break;
    case TLPS_TYPE_BOOL:
        if (value->category != TLPS_VALUE_BOOL)
            return type_mismatch(resolver, value->span, path);
        break;
    case TLPS_TYPE_STRING:
        if (value->category != TLPS_VALUE_STRING)
            return type_mismatch(resolver, value->span, path);
        break;
    case TLPS_TYPE_NUMBER:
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
        status = validate_number(resolver, value, expected, path);
        if (status != TLPS_STATUS_OK) return status;
        break;
    case TLPS_TYPE_ARRAY:
        if (value->category != TLPS_VALUE_ARRAY)
            return type_mismatch(resolver, value->span, path);
        if (value->type != NULL && value->type->kind == TLPS_TYPE_ARRAY &&
            value->type->mixed == TLPS_TRUE && base->argument_count == 1u &&
            base->arguments[0]->kind != TLPS_TYPE_ANY)
        {
            return type_mismatch(resolver, value->span, path);
        }
        for (size_t index = 0u; index < value->child_count; ++index)
        {
            status = tlps_validate_value(resolver,
                                         value->children[index],
                                         base->arguments[0],
                                         value->children[index]->path);
            if (status != TLPS_STATUS_OK) return status;
        }
        break;
    case TLPS_TYPE_MAP:
        if (value->category != TLPS_VALUE_OBJECT ||
            value->struct_name.length != 0u)
            return type_mismatch(resolver, value->span, path);
        if (value->type != NULL && value->type->kind == TLPS_TYPE_MAP &&
            value->type->mixed == TLPS_TRUE && base->argument_count == 1u &&
            base->arguments[0]->kind != TLPS_TYPE_ANY)
        {
            return type_mismatch(resolver, value->span, path);
        }
        for (size_t index = 0u; index < value->entry_count; ++index)
        {
            status = tlps_validate_value(resolver,
                                         value->entries[index]->value,
                                         base->arguments[0],
                                         value->entries[index]->value->path);
            if (status != TLPS_STATUS_OK) return status;
        }
        break;
    case TLPS_TYPE_TUPLE:
        if (value->category != TLPS_VALUE_ARRAY ||
            value->child_count != base->argument_count)
            return type_mismatch(resolver, value->span, path);
        for (size_t index = 0u; index < value->child_count; ++index)
        {
            status = tlps_validate_value(resolver,
                                         value->children[index],
                                         base->arguments[index],
                                         value->children[index]->path);
            if (status != TLPS_STATUS_OK) return status;
        }
        break;
    case TLPS_TYPE_OPTIONAL:
        if (base->argument_count != 1u)
            return type_mismatch(resolver, value->span, path);
        return tlps_validate_value(resolver,
                                   value,
                                   base->arguments[0],
                                   path);
    case TLPS_TYPE_STRUCT:
        if (value->category != TLPS_VALUE_OBJECT ||
            tlps_semantic_text_equal(value->struct_name, base->name) == TLPS_FALSE)
            return type_mismatch(resolver, value->span, path);
        for (size_t index = 0u; index < value->entry_count; ++index)
        {
            Tlps_SemanticField *field = tlps_find_field(base->structure,
                                                        value->entries[index]->key);
            if (field == NULL && value->forced == TLPS_FALSE)
                return type_mismatch(resolver,
                                     value->entries[index]->key_span,
                                     path);
            if (field != NULL)
            {
                status = tlps_validate_value(resolver,
                                             value->entries[index]->value,
                                             field->type,
                                             value->entries[index]->value->path);
                if (status != TLPS_STATUS_OK) return status;
                /* Inherited field types without an explicit annotation do not
                 * retain declared_type on nested values. */
                if (field->explicit_type == TLPS_FALSE)
                {
                    value->entries[index]->value->declared_type = NULL;
                }
            }
        }
        break;
    case TLPS_TYPE_ENUM:
        status = tlps_validate_value(resolver, value, base->underlying, path);
        if (status != TLPS_STATUS_OK) return status;
        value->enum_name = base->name;
        value->enum_member = (Tlps_TextView){NULL, 0u};
        for (size_t index = 0u; index < base->enumeration->member_count; ++index)
        {
            if (scalar_equal(value,
                             base->enumeration->members[index]->value,
                             resolver) == TLPS_TRUE)
            {
                value->enum_member = base->enumeration->members[index]->name;
                break;
            }
        }
        if (value->enum_member.length == 0u)
        {
            return tlps_semantic_problem(
                resolver,
                TLPS_DIAGNOSTIC_ENUM,
                TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                value->span,
                path,
                tlps_semantic_text("value is not a declared enum member"));
        }
        break;
    default:
        return type_mismatch(resolver, value->span, path);
    }
    value->declared_type = expected;
    value->type = expected;
    if (value->dynamic_type == NULL) value->dynamic_type = expected;
    return TLPS_STATUS_OK;
}
