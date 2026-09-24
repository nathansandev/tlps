#include "tlps/abi.h"

#include <stddef.h>
#include <string.h>

static Tlps_Version parse_dotted_version(const char *text)
{
    Tlps_Version version = {0u, 0u};
    unsigned major = 0u;
    unsigned minor = 0u;
    const char *cursor;

    if (text == NULL)
    {
        return version;
    }
    while (*text != '\0' && (*text < '0' || *text > '9'))
    {
        ++text;
    }
    cursor = text;
    while (*cursor >= '0' && *cursor <= '9')
    {
        major = major * 10u + (unsigned)(*cursor - '0');
        ++cursor;
    }
    if (*cursor == '.')
    {
        ++cursor;
        while (*cursor >= '0' && *cursor <= '9')
        {
            minor = minor * 10u + (unsigned)(*cursor - '0');
            ++cursor;
        }
    }
    version.major = major;
    version.minor = minor;
    return version;
}

void tlps_version_fill_abi(Tlps_Version *out_version)
{
    if (out_version == NULL)
    {
        return;
    }
    out_version->major = TLPS_ABI_MAJOR;
    out_version->minor = TLPS_ABI_MINOR;
}

void tlps_version_fill_language_contract(Tlps_Version *out_version)
{
    if (out_version == NULL)
    {
        return;
    }
    *out_version = parse_dotted_version(TLPS_LANGUAGE_CONTRACT_VERSION);
}

void tlps_version_fill_public_baseline(Tlps_Version *out_version)
{
    if (out_version == NULL)
    {
        return;
    }
    *out_version = parse_dotted_version(TLPS_PUBLIC_BASELINE_VERSION);
}

void tlps_version_fill_canonical_format(Tlps_Version *out_version)
{
    if (out_version == NULL)
    {
        return;
    }
    *out_version = parse_dotted_version(TLPS_CANONICAL_FORMAT_VERSION);
}

const char *tlps_version_language_contract_text(void)
{
    return TLPS_LANGUAGE_CONTRACT_VERSION;
}

const char *tlps_version_public_baseline_text(void)
{
    return TLPS_PUBLIC_BASELINE_VERSION;
}

const char *tlps_version_canonical_format_text(void)
{
    return TLPS_CANONICAL_FORMAT_VERSION;
}
