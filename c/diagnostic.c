#include "internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_DiagnosticList *diagnostic_list_registry;
static Tlps_Iterator *iterator_registry;

static void register_diagnostic_list(Tlps_DiagnosticList *list)
{
    tlps_registry_lock();
    list->registry_next = diagnostic_list_registry;
    diagnostic_list_registry = list;
    tlps_registry_unlock();
}

static void unregister_diagnostic_list(Tlps_DiagnosticList *list)
{
    Tlps_DiagnosticList **cursor = &diagnostic_list_registry;

    tlps_registry_lock();
    while (*cursor != NULL && *cursor != list)
    {
        cursor = &(*cursor)->registry_next;
    }
    if (*cursor == list)
    {
        *cursor = list->registry_next;
    }
    tlps_registry_unlock();
}

static void register_iterator(Tlps_Iterator *iterator)
{
    tlps_registry_lock();
    iterator->registry_next = iterator_registry;
    iterator_registry = iterator;
    tlps_registry_unlock();
}

static void unregister_iterator(Tlps_Iterator *iterator)
{
    Tlps_Iterator **cursor = &iterator_registry;

    tlps_registry_lock();
    while (*cursor != NULL && *cursor != iterator)
    {
        cursor = &(*cursor)->registry_next;
    }
    if (*cursor == iterator)
    {
        *cursor = iterator->registry_next;
    }
    tlps_registry_unlock();
}

static size_t bounded_utf8_length(Tlps_TextView text, size_t limit)
{
    size_t index = 0u;

    if (text.data == NULL)
    {
        return 0u;
    }
    while (index < text.length && index < limit)
    {
        unsigned char first = (unsigned char)text.data[index];
        size_t width;
        size_t continuation;

        if (first < 0x80u)
        {
            width = 1u;
        }
        else if (first >= 0xc2u && first <= 0xdfu)
        {
            width = 2u;
        }
        else if (first >= 0xe0u && first <= 0xefu)
        {
            width = 3u;
        }
        else if (first >= 0xf0u && first <= 0xf4u)
        {
            width = 4u;
        }
        else
        {
            width = 1u;
        }
        if (width > limit - index || width > text.length - index)
        {
            break;
        }
        for (continuation = 1u; continuation < width; ++continuation)
        {
            unsigned char value = (unsigned char)text.data[index + continuation];
            if ((value & 0xc0u) != 0x80u)
            {
                return index + 1u;
            }
        }
        index += width;
    }
    return index;
}

static Tlps_Status copy_bounded_text(const Tlps_Allocator *allocator,
                                     Tlps_Limits limits,
                                     Tlps_TextView source,
                                     char **out_text,
                                     size_t *out_size)
{
    size_t limit = TLPS_DIAGNOSTIC_TEXT_LIMIT;
    size_t length;
    size_t allocation_size;
    char *copy;

    if (out_text == NULL || out_size == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_text = NULL;
    *out_size = 0u;
    if (source.length != 0u && source.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (limits.max_string_bytes < limit)
    {
        limit = (size_t)limits.max_string_bytes;
    }
    length = bounded_utf8_length(source, limit);
    if (length == 0u)
    {
        return TLPS_STATUS_OK;
    }
    if (tlps_size_add(length, 1u, &allocation_size) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    copy = (char *)tlps_alloc_raw(allocator,
                                  allocation_size,
                                  tlps_default_alignment());
    if (copy == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memcpy(copy, source.data, length);
    copy[length] = '\0';
    *out_text = copy;
    *out_size = allocation_size;
    return TLPS_STATUS_OK;
}

static void release_record(Tlps_DiagnosticList *list,
                           Tlps_Diagnostic *diagnostic)
{
    size_t index;

    if (diagnostic == NULL)
    {
        return;
    }
    tlps_dealloc_raw(&list->allocator,
                     diagnostic->message,
                     diagnostic->message_size,
                     tlps_default_alignment());
    tlps_dealloc_raw(&list->allocator,
                     diagnostic->path,
                     diagnostic->path_size,
                     tlps_default_alignment());
    tlps_dealloc_raw(&list->allocator,
                     diagnostic->origin,
                     diagnostic->origin_size,
                     tlps_default_alignment());
    for (index = 0u; index < diagnostic->info.related_count; ++index)
    {
        if (diagnostic->related[index].label.data != NULL)
        {
            tlps_dealloc_raw(&list->allocator,
                             (void *)diagnostic->related[index].label.data,
                             diagnostic->related[index].label.length + 1u,
                             tlps_default_alignment());
        }
    }
    tlps_dealloc_raw(&list->allocator,
                     diagnostic->related,
                     diagnostic->related_capacity * sizeof(*diagnostic->related),
                     tlps_default_alignment());
    memset(diagnostic, 0, sizeof(*diagnostic));
}

static Tlps_Status ensure_capacity(Tlps_DiagnosticList *list)
{
    size_t new_capacity;
    size_t old_size;
    size_t new_size;
    Tlps_Diagnostic *records;

    if (list->count < list->capacity)
    {
        return TLPS_STATUS_OK;
    }
    if (list->capacity == 0u)
    {
        new_capacity = 4u;
    }
    else if (list->capacity > SIZE_MAX / 2u)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    else
    {
        new_capacity = list->capacity * 2u;
    }
    if (tlps_size_mul(list->capacity,
                      sizeof(*list->records),
                      &old_size) != TLPS_STATUS_OK ||
        tlps_size_mul(new_capacity,
                      sizeof(*list->records),
                      &new_size) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    if (list->records == NULL)
    {
        records = (Tlps_Diagnostic *)tlps_alloc_raw(&list->allocator,
                                                   new_size,
                                                   tlps_default_alignment());
    }
    else
    {
        records = (Tlps_Diagnostic *)tlps_realloc_raw(&list->allocator,
                                                      list->records,
                                                      old_size,
                                                      new_size,
                                                      tlps_default_alignment());
    }
    if (records == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(records + list->capacity,
           0,
           (new_capacity - list->capacity) * sizeof(*records));
    list->records = records;
    list->capacity = new_capacity;
    return TLPS_STATUS_OK;
}

static Tlps_Status append_record(Tlps_DiagnosticList *list,
                                 Tlps_DiagnosticCode code,
                                 Tlps_DiagnosticSeverity severity,
                                 Tlps_DiagnosticPhase phase,
                                 Tlps_SourceSpan span,
                                 Tlps_TextView message,
                                 Tlps_TextView path,
                                 Tlps_TextView origin,
                                 Tlps_Diagnostic **out_diagnostic)
{
    Tlps_Diagnostic *diagnostic;
    Tlps_Status status;

    status = ensure_capacity(list);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    diagnostic = &list->records[list->count];
    memset(diagnostic, 0, sizeof(*diagnostic));
    diagnostic->magic = TLPS_DIAGNOSTIC_MAGIC;
    diagnostic->owner = list;
    status = copy_bounded_text(&list->allocator,
                               list->limits,
                               message,
                               &diagnostic->message,
                               &diagnostic->message_size);
    if (status != TLPS_STATUS_OK)
    {
        release_record(list, diagnostic);
        return status;
    }
    status = copy_bounded_text(&list->allocator,
                               list->limits,
                               path,
                               &diagnostic->path,
                               &diagnostic->path_size);
    if (status != TLPS_STATUS_OK)
    {
        release_record(list, diagnostic);
        return status;
    }
    status = copy_bounded_text(&list->allocator,
                               list->limits,
                               origin,
                               &diagnostic->origin,
                               &diagnostic->origin_size);
    if (status != TLPS_STATUS_OK)
    {
        release_record(list, diagnostic);
        return status;
    }
    diagnostic->info.struct_size = (uint32_t)sizeof(diagnostic->info);
    diagnostic->info.code = code;
    diagnostic->info.severity = severity;
    diagnostic->info.phase = phase;
    diagnostic->info.related_count = 0u;
    diagnostic->info.primary_span = span;
    diagnostic->info.message.data = diagnostic->message;
    diagnostic->info.message.length = diagnostic->message == NULL
                                          ? 0u
                                          : diagnostic->message_size - 1u;
    diagnostic->info.path.data = diagnostic->path;
    diagnostic->info.path.length = diagnostic->path == NULL
                                       ? 0u
                                       : diagnostic->path_size - 1u;
    diagnostic->info.origin.data = diagnostic->origin;
    diagnostic->info.origin.length = diagnostic->origin == NULL
                                         ? 0u
                                         : diagnostic->origin_size - 1u;
    ++list->count;
    if (out_diagnostic != NULL)
    {
        *out_diagnostic = diagnostic;
    }
    return TLPS_STATUS_OK;
}

Tlps_Bool tlps_diagnostic_list_valid(const Tlps_DiagnosticList *list)
{
    Tlps_DiagnosticList *current;
    Tlps_Bool valid = TLPS_FALSE;

    tlps_registry_lock();
    current = diagnostic_list_registry;
    while (current != NULL)
    {
        if (current == list)
        {
            valid = current->magic == TLPS_DIAGNOSTIC_LIST_MAGIC ? TLPS_TRUE
                                                                  : TLPS_FALSE;
            break;
        }
        current = current->registry_next;
    }
    tlps_registry_unlock();
    return valid;
}

Tlps_Bool tlps_diagnostic_valid(const Tlps_Diagnostic *diagnostic)
{
    Tlps_DiagnosticList *list;
    Tlps_Bool valid = TLPS_FALSE;
    size_t index;

    tlps_registry_lock();
    list = diagnostic_list_registry;
    while (list != NULL)
    {
        for (index = 0u; index < list->count; ++index)
        {
            if (&list->records[index] == diagnostic)
            {
                valid = list->records[index].magic == TLPS_DIAGNOSTIC_MAGIC
                            ? TLPS_TRUE
                            : TLPS_FALSE;
                tlps_registry_unlock();
                return valid;
            }
        }
        list = list->registry_next;
    }
    tlps_registry_unlock();
    return valid;
}

Tlps_Status tlps_diagnostic_list_create(const Tlps_Allocator *allocator,
                                        const Tlps_Limits *limits,
                                        Tlps_DiagnosticList **out_list)
{
    Tlps_Allocator copied_allocator;
    Tlps_Limits copied_limits;
    Tlps_DiagnosticList *list;
    Tlps_Status status;

    if (out_list == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_list = NULL;
    status = tlps_allocator_copy(allocator, &copied_allocator);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = tlps_limits_normalize(limits, &copied_limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    list = (Tlps_DiagnosticList *)tlps_alloc_raw(&copied_allocator,
                                                 sizeof(*list),
                                                 tlps_default_alignment());
    if (list == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(list, 0, sizeof(*list));
    list->magic = TLPS_DIAGNOSTIC_LIST_MAGIC;
    list->allocator = copied_allocator;
    list->limits = copied_limits;
    register_diagnostic_list(list);
    *out_list = list;
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_diagnostic_add(Tlps_DiagnosticList *list,
                                Tlps_DiagnosticCode code,
                                Tlps_DiagnosticSeverity severity,
                                Tlps_DiagnosticPhase phase,
                                Tlps_SourceSpan span,
                                Tlps_TextView message,
                                Tlps_TextView path,
                                Tlps_TextView origin,
                                Tlps_Diagnostic **out_diagnostic)
{
    Tlps_Status status;
    Tlps_TextView truncated_message;
    Tlps_TextView truncated_origin;

    if (out_diagnostic != NULL)
    {
        *out_diagnostic = NULL;
    }
    if (!tlps_diagnostic_list_valid(list))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (list->truncated == TLPS_TRUE)
    {
        return TLPS_STATUS_OK;
    }
    if (list->count >= list->limits.max_diagnostics)
    {
        truncated_message.data = "diagnostic limit reached; further diagnostics suppressed";
        truncated_message.length = strlen(truncated_message.data);
        truncated_origin.data = "diagnostic-limit";
        truncated_origin.length = strlen(truncated_origin.data);
        status = append_record(list,
                               TLPS_DIAGNOSTIC_TRUNCATED,
                               TLPS_DIAGNOSTIC_ERROR,
                               TLPS_DIAGNOSTIC_PHASE_VALIDATION,
                               span,
                               truncated_message,
                               (Tlps_TextView){NULL, 0u},
                               truncated_origin,
                               NULL);
        if (status != TLPS_STATUS_OK)
        {
            return status;
        }
        list->truncated = TLPS_TRUE;
        return TLPS_STATUS_OK;
    }
    return append_record(list,
                         code,
                         severity,
                         phase,
                         span,
                         message,
                         path,
                         origin,
                         out_diagnostic);
}

Tlps_Status tlps_diagnostic_add_related(Tlps_Diagnostic *diagnostic,
                                        Tlps_SourceSpan span,
                                        Tlps_TextView label)
{
    Tlps_DiagnosticList *list;
    size_t count;
    size_t new_capacity;
    size_t old_size;
    size_t new_size;
    Tlps_RelatedSpan *related;
    Tlps_TextView copied_label;
    char *label_copy;
    size_t label_size;
    Tlps_Status status;

    if (!tlps_diagnostic_valid(diagnostic))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    list = diagnostic->owner;
    count = diagnostic->info.related_count;
    if (count >= list->limits.max_related_spans)
    {
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    if (count == SIZE_MAX || count >= UINT32_MAX)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    if (diagnostic->related_capacity == 0u)
    {
        new_capacity = 4u;
    }
    else if (diagnostic->related_capacity > SIZE_MAX / 2u)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    else
    {
        new_capacity = diagnostic->related_capacity * 2u;
    }
    if (new_capacity <= count)
    {
        new_capacity = count + 1u;
    }
    if (tlps_size_mul(diagnostic->related_capacity,
                      sizeof(*diagnostic->related),
                      &old_size) != TLPS_STATUS_OK ||
        tlps_size_mul(new_capacity,
                      sizeof(*diagnostic->related),
                      &new_size) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    if (diagnostic->related == NULL)
    {
        related = (Tlps_RelatedSpan *)tlps_alloc_raw(&list->allocator,
                                                     new_size,
                                                     tlps_default_alignment());
    }
    else
    {
        related = (Tlps_RelatedSpan *)tlps_realloc_raw(&list->allocator,
                                                       diagnostic->related,
                                                       old_size,
                                                       new_size,
                                                       tlps_default_alignment());
    }
    if (related == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    diagnostic->related = related;
    diagnostic->related_capacity = new_capacity;
    copied_label = label;
    status = copy_bounded_text(&list->allocator,
                               list->limits,
                               copied_label,
                               &label_copy,
                               &label_size);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    diagnostic->related[count].struct_size =
        (uint32_t)sizeof(diagnostic->related[count]);
    diagnostic->related[count].span = span;
    diagnostic->related[count].label.data = label_copy;
    diagnostic->related[count].label.length =
        label_copy == NULL ? 0u : label_size - 1u;
    ++diagnostic->info.related_count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_DiagnosticList_Count(const Tlps_DiagnosticList *list,
                                      size_t *out_count)
{
    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (!tlps_diagnostic_list_valid(list))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_count = list->count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_DiagnosticList_At(const Tlps_DiagnosticList *list,
                                   size_t index,
                                   const Tlps_Diagnostic **out_diagnostic)
{
    if (out_diagnostic == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_diagnostic = NULL;
    if (!tlps_diagnostic_list_valid(list))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= list->count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_diagnostic = &list->records[index];
    return TLPS_STATUS_OK;
}

Tlps_Status tlps_iterator_create(const Tlps_Allocator *allocator,
                                 Tlps_IteratorKind kind,
                                 const void *owner,
                                 const Tlps_Document *document,
                                 size_t count,
                                 Tlps_Iterator **out_iterator)
{
    Tlps_Iterator *iterator;
    Tlps_Allocator copied;

    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (allocator == NULL || owner == NULL ||
        tlps_allocator_copy(allocator, &copied) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    iterator = (Tlps_Iterator *)tlps_alloc_raw(&copied,
                                               sizeof(*iterator),
                                               tlps_default_alignment());
    if (iterator == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(iterator, 0, sizeof(*iterator));
    iterator->magic = TLPS_ITERATOR_MAGIC;
    iterator->kind = kind;
    iterator->index = SIZE_MAX;
    iterator->count = count;
    iterator->owner = owner;
    iterator->document = document;
    iterator->allocator = copied;
    register_iterator(iterator);
    *out_iterator = iterator;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_DiagnosticList_Begin(const Tlps_DiagnosticList *list,
                                      Tlps_Iterator **out_iterator)
{
    if (out_iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    if (!tlps_diagnostic_list_valid(list))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return tlps_iterator_create(&list->allocator,
                                TLPS_ITERATOR_DIAGNOSTICS,
                                list,
                                NULL,
                                list->count,
                                out_iterator);
}

Tlps_Status Tlps_Diagnostic_GetInfo(const Tlps_Diagnostic *diagnostic,
                                    Tlps_DiagnosticInfo *out_info)
{
    uint32_t requested_size;
    size_t copy_size;
    Tlps_Status status;

    if (out_info == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    requested_size = out_info->struct_size;
    status = tlps_prepare_record(out_info, sizeof(*out_info));
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    copy_size = requested_size == 0u ? sizeof(*out_info) : requested_size;
    if (copy_size > sizeof(*out_info))
    {
        copy_size = sizeof(*out_info);
    }
    if (!tlps_diagnostic_valid(diagnostic))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    memcpy(out_info, &diagnostic->info, copy_size);
    out_info->struct_size = (uint32_t)sizeof(*out_info);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Diagnostic_GetRelated(const Tlps_Diagnostic *diagnostic,
                                       size_t index,
                                       Tlps_RelatedSpan *out_related)
{
    uint32_t requested_size;
    size_t copy_size;
    Tlps_Status status;

    if (out_related == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    requested_size = out_related->struct_size;
    status = tlps_prepare_record(out_related, sizeof(*out_related));
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    copy_size = requested_size == 0u ? sizeof(*out_related) : requested_size;
    if (copy_size > sizeof(*out_related))
    {
        copy_size = sizeof(*out_related);
    }
    if (!tlps_diagnostic_valid(diagnostic))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= diagnostic->info.related_count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    memcpy(out_related, &diagnostic->related[index], copy_size);
    out_related->struct_size = (uint32_t)sizeof(*out_related);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_DiagnosticList_Release(Tlps_DiagnosticList *list)
{
    size_t index;
    Tlps_Allocator allocator;

    if (list == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (!tlps_diagnostic_list_valid(list))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    allocator = list->allocator;
    unregister_diagnostic_list(list);
    for (index = 0u; index < list->count; ++index)
    {
        release_record(list, &list->records[index]);
    }
    tlps_dealloc_raw(&allocator,
                     list->records,
                     list->capacity * sizeof(*list->records),
                     tlps_default_alignment());
    list->magic = 0u;
    tlps_dealloc_raw(&allocator,
                     list,
                     sizeof(*list),
                     tlps_default_alignment());
    return TLPS_STATUS_OK;
}

Tlps_Bool tlps_iterator_valid(const Tlps_Iterator *iterator)
{
    Tlps_Iterator *current;
    Tlps_Bool valid = TLPS_FALSE;

    tlps_registry_lock();
    current = iterator_registry;
    while (current != NULL)
    {
        if (current == iterator)
        {
            valid = current->magic == TLPS_ITERATOR_MAGIC ? TLPS_TRUE : TLPS_FALSE;
            break;
        }
        current = current->registry_next;
    }
    tlps_registry_unlock();
    return valid;
}

static Tlps_Bool iterator_owner_alive(const Tlps_Iterator *iterator)
{
    if (iterator == NULL)
    {
        return TLPS_FALSE;
    }
    if (iterator->kind == TLPS_ITERATOR_DIAGNOSTICS)
    {
        return tlps_diagnostic_list_valid(
            (const Tlps_DiagnosticList *)iterator->owner);
    }
    if (iterator->document != NULL)
    {
        return tlps_document_valid(iterator->document);
    }
    return iterator->owner != NULL ? TLPS_TRUE : TLPS_FALSE;
}

Tlps_Status Tlps_Iterator_Next(Tlps_Iterator *iterator)
{
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->kind == TLPS_ITERATOR_DIAGNOSTICS)
    {
        const Tlps_DiagnosticList *list =
            (const Tlps_DiagnosticList *)iterator->owner;
        iterator->count = list->count;
    }
    if (iterator->index == SIZE_MAX)
    {
        iterator->index = 0u;
    }
    else if (iterator->index < iterator->count)
    {
        ++iterator->index;
    }
    if (iterator->index >= iterator->count)
    {
        iterator->index = iterator->count;
        return TLPS_STATUS_ITERATOR_END;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Iterator_GetKind(const Tlps_Iterator *iterator,
                                  Tlps_IteratorKind *out_kind)
{
    if (out_kind == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_kind = 0;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    *out_kind = iterator->kind;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Iterator_GetName(const Tlps_Iterator *iterator,
                                  Tlps_TextView *out_name)
{
    if (out_name == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_name->data = NULL;
    out_name->length = 0u;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    if (iterator->kind == TLPS_ITERATOR_DOCUMENT_NAMES)
    {
        const Tlps_Document *document = (const Tlps_Document *)iterator->owner;
        *out_name = document->semantic->names[iterator->index];
        return TLPS_STATUS_OK;
    }
    if (iterator->kind == TLPS_ITERATOR_VALUE_CHILDREN)
    {
        const Tlps_SemanticValue *value =
            (const Tlps_SemanticValue *)iterator->owner;
        if (value->category != TLPS_VALUE_OBJECT ||
            iterator->index >= value->key_count)
        {
            return TLPS_STATUS_TYPE_MISMATCH;
        }
        *out_name = value->keys[iterator->index];
        return TLPS_STATUS_OK;
    }
    if (iterator->kind == TLPS_ITERATOR_FIELDS)
    {
        const Tlps_SemanticType *type = (const Tlps_SemanticType *)iterator->owner;
        *out_name = type->structure->fields[iterator->index]->name;
        return TLPS_STATUS_OK;
    }
    if (iterator->kind == TLPS_ITERATOR_ENUM_MEMBERS)
    {
        const Tlps_SemanticType *type = (const Tlps_SemanticType *)iterator->owner;
        *out_name = type->enumeration->members[iterator->index]->name;
        return TLPS_STATUS_OK;
    }
    if (iterator->kind == TLPS_ITERATOR_DECLARATIONS)
    {
        const Tlps_SemanticResult *result =
            (const Tlps_SemanticResult *)iterator->owner;
        *out_name = result->declarations[iterator->index]->name;
        return TLPS_STATUS_OK;
    }
    if (iterator->kind == TLPS_ITERATOR_TYPES)
    {
        const Tlps_SemanticResult *result =
            (const Tlps_SemanticResult *)iterator->owner;
        *out_name = result->type_names[iterator->index];
        return TLPS_STATUS_OK;
    }
    return TLPS_STATUS_TYPE_MISMATCH;
}

Tlps_Status Tlps_Iterator_GetValue(const Tlps_Iterator *iterator,
                                   const Tlps_Value **out_value)
{
    if (out_value == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_value = NULL;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    if (iterator->kind != TLPS_ITERATOR_VALUE_CHILDREN)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    {
        const Tlps_SemanticValue *value =
            (const Tlps_SemanticValue *)iterator->owner;
        if (value->category == TLPS_VALUE_ARRAY)
        {
            *out_value = tlps_value_public(value->children[iterator->index]);
            return TLPS_STATUS_OK;
        }
        if (value->category == TLPS_VALUE_OBJECT)
        {
            *out_value =
                tlps_value_public(value->entries[iterator->index]->value);
            return TLPS_STATUS_OK;
        }
    }
    return TLPS_STATUS_TYPE_MISMATCH;
}

Tlps_Status Tlps_Iterator_GetEntry(const Tlps_Iterator *iterator,
                                   Tlps_ValueEntry *out_entry)
{
    Tlps_ValueEntry entry;
    const Tlps_SemanticValue *value;

    if (out_entry == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (!tlps_iterator_valid(iterator))
    {
        Tlps_Status status = tlps_prepare_record(out_entry, sizeof(*out_entry));
        return status == TLPS_STATUS_OK ? TLPS_STATUS_INVALID_HANDLE : status;
    }
    if (iterator->kind != TLPS_ITERATOR_VALUE_CHILDREN)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    value = (const Tlps_SemanticValue *)iterator->owner;
    if (value->category != TLPS_VALUE_OBJECT)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    memset(&entry, 0, sizeof(entry));
    entry.struct_size = (uint32_t)sizeof(entry);
    entry.key = value->keys[iterator->index];
    entry.value = tlps_value_public(value->entries[iterator->index]->value);
    return tlps_copy_info(out_entry, sizeof(*out_entry), &entry, sizeof(entry));
}

Tlps_Status Tlps_Iterator_GetType(const Tlps_Iterator *iterator,
                                  const Tlps_Type **out_type)
{
    if (out_type == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_type = NULL;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    if (iterator->kind == TLPS_ITERATOR_TYPES)
    {
        const Tlps_SemanticResult *result =
            (const Tlps_SemanticResult *)iterator->owner;
        *out_type = tlps_type_public(result->types[iterator->index]);
        return TLPS_STATUS_OK;
    }
    if (iterator->kind == TLPS_ITERATOR_UNION_BRANCHES)
    {
        const Tlps_SemanticType *type = (const Tlps_SemanticType *)iterator->owner;
        *out_type = tlps_type_public(type->branches[iterator->index]);
        return TLPS_STATUS_OK;
    }
    return TLPS_STATUS_TYPE_MISMATCH;
}

Tlps_Status Tlps_Iterator_GetDeclaration(const Tlps_Iterator *iterator,
                                         const Tlps_Declaration **out_declaration)
{
    const Tlps_SemanticResult *result;

    if (out_declaration == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_declaration = NULL;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator->kind != TLPS_ITERATOR_DECLARATIONS)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    result = (const Tlps_SemanticResult *)iterator->owner;
    *out_declaration = tlps_declaration_public(result->declarations[iterator->index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Iterator_GetField(const Tlps_Iterator *iterator,
                                   const Tlps_Field **out_field)
{
    const Tlps_SemanticType *type;

    if (out_field == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_field = NULL;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator->kind != TLPS_ITERATOR_FIELDS)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    type = (const Tlps_SemanticType *)iterator->owner;
    *out_field = tlps_field_public(type->structure->fields[iterator->index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Iterator_GetEnumMember(const Tlps_Iterator *iterator,
                                        const Tlps_EnumMember **out_member)
{
    const Tlps_SemanticType *type;

    if (out_member == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_member = NULL;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator->kind != TLPS_ITERATOR_ENUM_MEMBERS)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    if (iterator_owner_alive(iterator) == TLPS_FALSE)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= iterator->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    type = (const Tlps_SemanticType *)iterator->owner;
    *out_member =
        tlps_enum_member_public(type->enumeration->members[iterator->index]);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Iterator_GetDiagnostic(const Tlps_Iterator *iterator,
                                        const Tlps_Diagnostic **out_diagnostic)
{
    const Tlps_DiagnosticList *list;

    if (out_diagnostic == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_diagnostic = NULL;
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (iterator->kind != TLPS_ITERATOR_DIAGNOSTICS)
    {
        return TLPS_STATUS_TYPE_MISMATCH;
    }
    list = (const Tlps_DiagnosticList *)iterator->owner;
    if (!tlps_diagnostic_list_valid(list))
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    if (iterator->index >= list->count)
    {
        return TLPS_STATUS_ITERATOR_END;
    }
    *out_diagnostic = &list->records[iterator->index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Iterator_Release(Tlps_Iterator *iterator)
{
    Tlps_Allocator allocator;

    if (iterator == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (!tlps_iterator_valid(iterator))
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    allocator = iterator->allocator;
    unregister_iterator(iterator);
    iterator->magic = 0u;
    tlps_dealloc_raw(&allocator,
                     iterator,
                     sizeof(*iterator),
                     tlps_default_alignment());
    return TLPS_STATUS_OK;
}
