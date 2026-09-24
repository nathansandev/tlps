#include "internal.h"
#include "lexer/source.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_Bool continuation_byte(uint8_t value)
{
    return (value & UINT8_C(0xc0)) == UINT8_C(0x80) ? TLPS_TRUE : TLPS_FALSE;
}

Tlps_Status Tlps_Source_DecodeUtf8(Tlps_ByteView input,
                                   size_t offset,
                                   uint32_t *out_scalar,
                                   size_t *out_width)
{
    uint8_t first;
    uint32_t scalar;
    size_t width;
    size_t index;

    if (out_scalar == NULL || out_width == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_scalar = 0u;
    *out_width = 0u;
    if (input.length != 0u && input.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (offset >= input.length)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    first = input.data[offset];
    if (first <= UINT8_C(0x7f))
    {
        *out_scalar = first;
        *out_width = 1u;
        return TLPS_STATUS_OK;
    }
    if (first >= UINT8_C(0xc2) && first <= UINT8_C(0xdf))
    {
        width = 2u;
        scalar = (uint32_t)(first & UINT8_C(0x1f));
    }
    else if (first >= UINT8_C(0xe0) && first <= UINT8_C(0xef))
    {
        width = 3u;
        scalar = (uint32_t)(first & UINT8_C(0x0f));
    }
    else if (first >= UINT8_C(0xf0) && first <= UINT8_C(0xf4))
    {
        width = 4u;
        scalar = (uint32_t)(first & UINT8_C(0x07));
    }
    else
    {
        *out_width = 1u;
        return TLPS_STATUS_INVALID_INPUT;
    }
    if (width > input.length - offset)
    {
        *out_width = 1u;
        return TLPS_STATUS_INVALID_INPUT;
    }
    for (index = 1u; index < width; ++index)
    {
        if (!continuation_byte(input.data[offset + index]))
        {
            *out_width = 1u;
            return TLPS_STATUS_INVALID_INPUT;
        }
    }
    if ((first == UINT8_C(0xe0) && input.data[offset + 1u] < UINT8_C(0xa0)) ||
        (first == UINT8_C(0xed) && input.data[offset + 1u] >= UINT8_C(0xa0)) ||
        (first == UINT8_C(0xf0) && input.data[offset + 1u] < UINT8_C(0x90)) ||
        (first == UINT8_C(0xf4) && input.data[offset + 1u] >= UINT8_C(0x90)))
    {
        *out_width = 1u;
        return TLPS_STATUS_INVALID_INPUT;
    }
    for (index = 1u; index < width; ++index)
    {
        scalar = (scalar << 6u) |
                 (uint32_t)(input.data[offset + index] & UINT8_C(0x3f));
    }
    if (scalar > UINT32_C(0x10ffff) ||
        (scalar >= UINT32_C(0xd800) && scalar <= UINT32_C(0xdfff)))
    {
        *out_width = 1u;
        return TLPS_STATUS_INVALID_INPUT;
    }
    *out_scalar = scalar;
    *out_width = width;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Source_ValidateUtf8(Tlps_ByteView input,
                                     size_t *out_invalid_offset)
{
    size_t offset = 0u;
    uint32_t scalar;
    size_t width;
    Tlps_Status status;

    if (out_invalid_offset == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_invalid_offset = 0u;
    if (input.length != 0u && input.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    while (offset < input.length)
    {
        status = Tlps_Source_DecodeUtf8(input, offset, &scalar, &width);
        if (status != TLPS_STATUS_OK)
        {
            *out_invalid_offset = offset;
            return TLPS_STATUS_INVALID_INPUT;
        }
        offset += width;
    }
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Source_Advance(Tlps_ByteView input,
                                size_t *inout_offset,
                                Tlps_SourcePosition *inout_position)
{
    uint32_t scalar;
    size_t width;
    Tlps_Status status;

    if (inout_offset == NULL || inout_position == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (input.length != 0u && input.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (*inout_offset >= input.length)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    status = Tlps_Source_DecodeUtf8(input,
                                    *inout_offset,
                                    &scalar,
                                    &width);
    if (status != TLPS_STATUS_OK)
    {
        width = 1u;
    }
    if (scalar == UINT32_C(0x0a) && width == 1u)
    {
        ++inout_position->line;
        inout_position->column = 1u;
    }
    else
    {
        ++inout_position->column;
    }
    *inout_offset += width;
    inout_position->byte_offset = (uint64_t)*inout_offset;
    return status;
}

Tlps_Status Tlps_Source_PositionAt(Tlps_ByteView input,
                                   size_t offset,
                                   Tlps_SourcePosition *out_position)
{
    size_t current = 0u;
    Tlps_SourcePosition position = {0u, 1u, 1u};

    if (out_position == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_position = position;
    if (offset > input.length || (input.length != 0u && input.data == NULL))
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    while (current < offset)
    {
        Tlps_Status status;
        uint32_t scalar;
        size_t width;

        status = Tlps_Source_DecodeUtf8(input, current, &scalar, &width);
        if (status == TLPS_STATUS_OK && width > offset - current)
        {
            position.byte_offset = (uint64_t)offset;
            break;
        }
        status = Tlps_Source_Advance(input, &current, &position);

        if (status == TLPS_STATUS_NOT_FOUND)
        {
            return TLPS_STATUS_INTERNAL_ERROR;
        }
        if (current > offset)
        {
            current = offset;
            position.byte_offset = (uint64_t)offset;
        }
    }
    *out_position = position;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Source_Init(Tlps_Source *source,
                             const Tlps_Allocator *allocator,
                             const Tlps_Limits *limits,
                             Tlps_ByteView input)
{
    Tlps_Status status;

    if (source == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(source, 0, sizeof(*source));
    if (input.length != 0u && input.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = tlps_allocator_copy(allocator, &source->allocator);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = tlps_limits_normalize(limits, &source->limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if ((uintmax_t)input.length > (uintmax_t)source->limits.max_input_bytes)
    {
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    status = tlps_owned_alloc(&source->allocator,
                              input.length,
                              &source->storage);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (input.length != 0u)
    {
        memcpy(source->storage.data, input.data, input.length);
    }
    return TLPS_STATUS_OK;
}

void Tlps_Source_Destroy(Tlps_Source *source)
{
    if (source == NULL)
    {
        return;
    }
    (void)tlps_owned_release(&source->allocator, &source->storage);
    memset(source, 0, sizeof(*source));
}

Tlps_ByteView Tlps_Source_View(const Tlps_Source *source)
{
    Tlps_ByteView view = {NULL, 0u};

    if (source == NULL)
    {
        return view;
    }
    view.data = source->storage.data;
    view.length = source->storage.length;
    return view;
}
