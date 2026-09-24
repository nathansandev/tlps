#include "internal.h"

#include <stddef.h>
#include <string.h>

static const uint64_t supported_capabilities =
    TLPS_CAPABILITY_DOCUMENT | TLPS_CAPABILITY_SCHEMA |
    TLPS_CAPABILITY_VALUE_INSPECTION | TLPS_CAPABILITY_DIAGNOSTICS |
    TLPS_CAPABILITY_LIMITS | TLPS_CAPABILITY_CALLBACK_INPUT |
    TLPS_CAPABILITY_CANONICAL_ENCODING | TLPS_CAPABILITY_DISCRIMINATED_UNIONS |
    TLPS_CAPABILITY_EXACT_NUMBERS;

static Tlps_Status prepare_output(void *output,
                                  size_t output_size,
                                  size_t required_size,
                                  uint32_t *out_requested_size)
{
    uint32_t requested_size;
    size_t clear_size;

    if (output == NULL || out_requested_size == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    requested_size = *(uint32_t *)output;
    clear_size = requested_size == 0u ? output_size : (size_t)requested_size;
    if (clear_size > output_size)
    {
        clear_size = output_size;
    }
    memset(output, 0, clear_size);
    if (clear_size >= sizeof(uint32_t))
    {
        *(uint32_t *)output = (uint32_t)output_size;
    }
    *out_requested_size = requested_size;
    if (requested_size != 0u && requested_size < required_size)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    return TLPS_STATUS_OK;
}

static void fill_capabilities(Tlps_Capabilities *capabilities)
{
    capabilities->struct_size = (uint32_t)sizeof(*capabilities);
    capabilities->reserved = 0u;
    capabilities->bits = supported_capabilities;
}

static void fill_info(Tlps_AbiInfo *info)
{
    info->struct_size = (uint32_t)sizeof(*info);
    info->reserved = 0u;
    tlps_version_fill_abi(&info->abi_version);
    tlps_version_fill_language_contract(&info->language_contract);
    tlps_version_fill_public_baseline(&info->public_baseline);
    tlps_version_fill_canonical_format(&info->canonical_format);
    fill_capabilities(&info->capabilities);
}

Tlps_Status Tlps_Abi_GetInfo(Tlps_AbiInfo *out_info)
{
    uint32_t requested_size;
    Tlps_Status status;

    status = prepare_output(out_info,
                            sizeof(*out_info),
                            sizeof(*out_info),
                            &requested_size);
    (void)requested_size;
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    fill_info(out_info);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Abi_GetVersion(Tlps_Version *out_version)
{
    if (out_version == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    tlps_version_fill_abi(out_version);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Abi_GetCapabilities(Tlps_Capabilities *out_capabilities)
{
    uint32_t requested_size;
    Tlps_Status status;

    status = prepare_output(out_capabilities,
                            sizeof(*out_capabilities),
                            sizeof(*out_capabilities),
                            &requested_size);
    (void)requested_size;
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    fill_capabilities(out_capabilities);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Abi_Negotiate(const Tlps_Version *requested,
                               uint64_t requested_capabilities,
                               Tlps_AbiInfo *out_info)
{
    Tlps_Status status;
    uint32_t requested_size;

    status = prepare_output(out_info,
                            sizeof(*out_info),
                            sizeof(*out_info),
                            &requested_size);
    (void)requested_size;
    if (status != TLPS_STATUS_OK || requested == NULL)
    {
        return status != TLPS_STATUS_OK ? status : TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (requested->major != TLPS_ABI_MAJOR || requested->minor > TLPS_ABI_MINOR)
    {
        return TLPS_STATUS_VERSION_MISMATCH;
    }
    if ((requested_capabilities & ~supported_capabilities) != 0u)
    {
        return TLPS_STATUS_CAPABILITY_MISMATCH;
    }
    fill_info(out_info);
    return TLPS_STATUS_OK;
}

static const char *status_name(Tlps_Status status)
{
    switch (status)
    {
    case TLPS_STATUS_OK:
        return "TLPS_STATUS_OK";
    case TLPS_STATUS_INVALID_ARGUMENT:
        return "TLPS_STATUS_INVALID_ARGUMENT";
    case TLPS_STATUS_INVALID_HANDLE:
        return "TLPS_STATUS_INVALID_HANDLE";
    case TLPS_STATUS_OUT_OF_MEMORY:
        return "TLPS_STATUS_OUT_OF_MEMORY";
    case TLPS_STATUS_LIMIT_EXCEEDED:
        return "TLPS_STATUS_LIMIT_EXCEEDED";
    case TLPS_STATUS_INVALID_INPUT:
        return "TLPS_STATUS_INVALID_INPUT";
    case TLPS_STATUS_PARSE_ERROR:
        return "TLPS_STATUS_PARSE_ERROR";
    case TLPS_STATUS_NOT_FOUND:
        return "TLPS_STATUS_NOT_FOUND";
    case TLPS_STATUS_TYPE_MISMATCH:
        return "TLPS_STATUS_TYPE_MISMATCH";
    case TLPS_STATUS_BUFFER_TOO_SMALL:
        return "TLPS_STATUS_BUFFER_TOO_SMALL";
    case TLPS_STATUS_OVERFLOW:
        return "TLPS_STATUS_OVERFLOW";
    case TLPS_STATUS_UNSUPPORTED:
        return "TLPS_STATUS_UNSUPPORTED";
    case TLPS_STATUS_VERSION_MISMATCH:
        return "TLPS_STATUS_VERSION_MISMATCH";
    case TLPS_STATUS_CAPABILITY_MISMATCH:
        return "TLPS_STATUS_CAPABILITY_MISMATCH";
    case TLPS_STATUS_CALLBACK_ERROR:
        return "TLPS_STATUS_CALLBACK_ERROR";
    case TLPS_STATUS_CALLBACK_EOF:
        return "TLPS_STATUS_CALLBACK_EOF";
    case TLPS_STATUS_THREAD_VIOLATION:
        return "TLPS_STATUS_THREAD_VIOLATION";
    case TLPS_STATUS_STALE_VIEW:
        return "TLPS_STATUS_STALE_VIEW";
    case TLPS_STATUS_RELEASED:
        return "TLPS_STATUS_RELEASED";
    case TLPS_STATUS_ITERATOR_END:
        return "TLPS_STATUS_ITERATOR_END";
    case TLPS_STATUS_INTERNAL_ERROR:
        return "TLPS_STATUS_INTERNAL_ERROR";
    default:
        return NULL;
    }
}

Tlps_Status Tlps_Status_GetInfo(Tlps_Status status,
                                Tlps_StatusInfo *out_info)
{
    const char *name;
    size_t name_length;
    uint32_t requested_size;
    Tlps_Status result;

    result = prepare_output(out_info,
                            sizeof(*out_info),
                            sizeof(*out_info),
                            &requested_size);
    (void)requested_size;
    if (result != TLPS_STATUS_OK)
    {
        return result;
    }
    name = status_name(status);
    if (name == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    name_length = strlen(name);
    out_info->struct_size = (uint32_t)sizeof(*out_info);
    out_info->status = status;
    out_info->reserved = 0u;
    out_info->name.data = name;
    out_info->name.length = name_length;
    return TLPS_STATUS_OK;
}

Tlps_Bool Tlps_Status_IsSuccess(Tlps_Status status)
{
    return status == TLPS_STATUS_OK ? TLPS_TRUE : TLPS_FALSE;
}
