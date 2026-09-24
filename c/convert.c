#include "internal/convert.h"

#include "internal.h"

#include <stddef.h>
#include <string.h>

typedef struct ConvertFrame
{
    void *node;
    struct ConvertFrame *parent;
} ConvertFrame;

typedef struct ConvertState
{
    const Tlps_ConvertCallbacks *callbacks;
    const Tlps_Document *document;
    Tlps_Limits limits;
    size_t nodes;
    size_t depth;
    ConvertFrame *open;
    void *root;
} ConvertState;

static size_t visible_size(uint32_t struct_size, size_t complete_size)
{
    size_t value = struct_size == 0u ? complete_size : (size_t)struct_size;
    return value < complete_size ? value : complete_size;
}

static void abort_open(ConvertState *state)
{
    while (state != NULL && state->open != NULL)
    {
        ConvertFrame *frame = state->open;
        state->open = frame->parent;
        if (state->callbacks != NULL && state->callbacks->abort != NULL)
        {
            state->callbacks->abort(state->callbacks->user_data, frame->node);
        }
        if (state->document != NULL)
        {
            tlps_dealloc_raw(&state->document->allocator,
                             frame,
                             sizeof(*frame),
                             tlps_default_alignment());
        }
    }
}

static Tlps_Status push_frame(ConvertState *state, void *node)
{
    ConvertFrame *frame;

    if (state == NULL || state->document == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    frame = (ConvertFrame *)tlps_alloc_raw(&state->document->allocator,
                                           sizeof(*frame),
                                           tlps_default_alignment());
    if (frame == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    frame->node = node;
    frame->parent = state->open;
    state->open = frame;
    if (state->root == NULL)
    {
        state->root = node;
    }
    return TLPS_STATUS_OK;
}

static void pop_frame_success(ConvertState *state)
{
    ConvertFrame *frame;

    if (state == NULL || state->open == NULL)
    {
        return;
    }
    frame = state->open;
    state->open = frame->parent;
    tlps_dealloc_raw(&state->document->allocator,
                     frame,
                     sizeof(*frame),
                     tlps_default_alignment());
}

static Tlps_Status convert_value(ConvertState *state,
                                 const Tlps_Value *value,
                                 void *provided_node);

static Tlps_Status begin_node(ConvertState *state,
                              const Tlps_Value *value,
                              void *provided_node,
                              void **out_node)
{
    Tlps_ValueInfo info;
    Tlps_Status status;

    if (out_node == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_node = NULL;
    if (state->nodes >= state->limits.max_conversion_nodes)
    {
        if (provided_node != NULL && state->callbacks->abort != NULL)
        {
            state->callbacks->abort(state->callbacks->user_data, provided_node);
        }
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    if ((uint64_t)state->depth > state->limits.max_depth)
    {
        if (provided_node != NULL && state->callbacks->abort != NULL)
        {
            state->callbacks->abort(state->callbacks->user_data, provided_node);
        }
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    status = Tlps_Value_GetInfo(value, &info);
    if (status != TLPS_STATUS_OK)
    {
        if (provided_node != NULL && state->callbacks->abort != NULL)
        {
            state->callbacks->abort(state->callbacks->user_data, provided_node);
        }
        return status;
    }
    if (provided_node != NULL)
    {
        *out_node = provided_node;
        status = push_frame(state, provided_node);
        if (status != TLPS_STATUS_OK)
        {
            if (state->callbacks->abort != NULL)
            {
                state->callbacks->abort(state->callbacks->user_data, provided_node);
            }
            *out_node = NULL;
            return status;
        }
        ++state->nodes;
        return TLPS_STATUS_OK;
    }
    if (state->callbacks->begin == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = state->callbacks->begin(state->callbacks->user_data,
                                     value,
                                     &info,
                                     out_node);
    if (status != TLPS_STATUS_OK)
    {
        if (*out_node != NULL && state->callbacks->abort != NULL)
        {
            state->callbacks->abort(state->callbacks->user_data, *out_node);
            *out_node = NULL;
        }
        return status;
    }
    if (*out_node == NULL)
    {
        return TLPS_STATUS_CALLBACK_ERROR;
    }
    status = push_frame(state, *out_node);
    if (status != TLPS_STATUS_OK)
    {
        if (state->callbacks->abort != NULL)
        {
            state->callbacks->abort(state->callbacks->user_data, *out_node);
        }
        *out_node = NULL;
        return status;
    }
    ++state->nodes;
    return TLPS_STATUS_OK;
}

static Tlps_Status commit_node(ConvertState *state, void *node)
{
    Tlps_Status status = TLPS_STATUS_OK;

    if (state->callbacks->commit != NULL)
    {
        status = state->callbacks->commit(state->callbacks->user_data, node);
    }
    if (status == TLPS_STATUS_OK)
    {
        pop_frame_success(state);
    }
    return status;
}

static Tlps_Status convert_value(ConvertState *state,
                                 const Tlps_Value *value,
                                 void *provided_node)
{
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    void *node = NULL;
    Tlps_Status status;

    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    ++state->depth;
    status = begin_node(state, value, provided_node, &node);
    if (status != TLPS_STATUS_OK)
    {
        --state->depth;
        return status;
    }
    switch (semantic->category)
    {
    case TLPS_VALUE_NULL:
        if (state->callbacks->assign_null == NULL)
        {
            status = TLPS_STATUS_UNSUPPORTED;
            break;
        }
        status = state->callbacks->assign_null(state->callbacks->user_data, node);
        break;
    case TLPS_VALUE_BOOL:
        if (state->callbacks->assign_bool == NULL)
        {
            status = TLPS_STATUS_UNSUPPORTED;
            break;
        }
        status = state->callbacks->assign_bool(state->callbacks->user_data,
                                               node,
                                               semantic->boolean);
        break;
    case TLPS_VALUE_STRING:
        if (state->callbacks->assign_string == NULL)
        {
            status = TLPS_STATUS_UNSUPPORTED;
            break;
        }
        status = state->callbacks->assign_string(state->callbacks->user_data,
                                                 node,
                                                 semantic->string_value);
        break;
    case TLPS_VALUE_NUMBER:
        if (state->callbacks->assign_number == NULL)
        {
            status = TLPS_STATUS_UNSUPPORTED;
            break;
        }
        status = state->callbacks->assign_number(state->callbacks->user_data,
                                                 node,
                                                 semantic->raw_number);
        break;
    case TLPS_VALUE_ARRAY:
        if (state->callbacks->begin_array == NULL ||
            state->callbacks->enter_index == NULL)
        {
            status = TLPS_STATUS_UNSUPPORTED;
            break;
        }
        status = state->callbacks->begin_array(state->callbacks->user_data,
                                               node,
                                               semantic->child_count);
        for (size_t index = 0u;
             status == TLPS_STATUS_OK && index < semantic->child_count;
             ++index)
        {
            void *child = NULL;
            status = state->callbacks->enter_index(state->callbacks->user_data,
                                                   node,
                                                   index,
                                                   &child);
            if (status != TLPS_STATUS_OK)
            {
                if (child != NULL && state->callbacks->abort != NULL)
                {
                    state->callbacks->abort(state->callbacks->user_data, child);
                }
                break;
            }
            status = convert_value(
                state, tlps_value_public(semantic->children[index]), child);
        }
        break;
    case TLPS_VALUE_OBJECT:
        if (state->callbacks->begin_object == NULL ||
            state->callbacks->enter_key == NULL)
        {
            status = TLPS_STATUS_UNSUPPORTED;
            break;
        }
        status = state->callbacks->begin_object(state->callbacks->user_data,
                                                node,
                                                semantic->entry_count);
        for (size_t index = 0u;
             status == TLPS_STATUS_OK && index < semantic->entry_count;
             ++index)
        {
            void *child = NULL;
            Tlps_SemanticEntry *entry = semantic->entries[index];
            status = state->callbacks->enter_key(state->callbacks->user_data,
                                                  node,
                                                  entry->key,
                                                  &child);
            if (status != TLPS_STATUS_OK)
            {
                if (child != NULL && state->callbacks->abort != NULL)
                {
                    state->callbacks->abort(state->callbacks->user_data, child);
                }
                break;
            }
            status = convert_value(state, tlps_value_public(entry->value), child);
        }
        break;
    default:
        status = TLPS_STATUS_TYPE_MISMATCH;
        break;
    }
    if (status == TLPS_STATUS_OK)
    {
        status = commit_node(state, node);
    }
    --state->depth;
    return status;
}

Tlps_Status Tlps_ConvertOptions_Init(Tlps_ConvertOptions *options)
{
    if (options == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = (uint32_t)sizeof(*options);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Convert_Value(const Tlps_Value *value,
                               const Tlps_ConvertCallbacks *callbacks,
                               const Tlps_ConvertOptions *options,
                               void **out_root)
{
    ConvertState state;
    Tlps_ConvertCallbacks effective_callbacks;
    Tlps_Status status;
    const Tlps_SemanticValue *semantic = tlps_value_semantic(value);
    const Tlps_Document *document;
    size_t provided;

    if (out_root != NULL)
    {
        *out_root = NULL;
    }
    if (value == NULL || callbacks == NULL || out_root == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (callbacks->struct_size != 0u &&
        callbacks->struct_size < sizeof(uint32_t) * 2u)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    provided = visible_size(callbacks->struct_size, sizeof(*callbacks));
    if (provided <
        offsetof(Tlps_ConvertCallbacks, begin) + sizeof(callbacks->begin))
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(&effective_callbacks, 0, sizeof(effective_callbacks));
    memcpy(&effective_callbacks, callbacks, provided);
    effective_callbacks.struct_size = (uint32_t)sizeof(effective_callbacks);
    if (semantic == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    document = tlps_value_document(semantic);
    if (document == NULL)
    {
        return TLPS_STATUS_STALE_VIEW;
    }
    memset(&state, 0, sizeof(state));
    state.callbacks = &effective_callbacks;
    state.document = document;
    state.limits = document->limits;
    if (options != NULL)
    {
        if (options->struct_size != 0u &&
            options->struct_size < sizeof(uint32_t) * 2u)
        {
            return TLPS_STATUS_INVALID_ARGUMENT;
        }
        provided = visible_size(options->struct_size, sizeof(*options));
        if (provided >= offsetof(Tlps_ConvertOptions, limits) +
                            sizeof(options->limits) &&
            options->limits != NULL)
        {
            status = tlps_limits_normalize(options->limits, &state.limits);
            if (status != TLPS_STATUS_OK)
            {
                return status;
            }
        }
    }
    status = convert_value(&state, value, NULL);
    if (status != TLPS_STATUS_OK)
    {
        abort_open(&state);
        *out_root = NULL;
        return status;
    }
    *out_root = state.root;
    return TLPS_STATUS_OK;
}
