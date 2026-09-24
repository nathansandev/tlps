#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/document.h"
#include "tlps/encode.h"
#include "tlps/schema.h"
#include "tlps/value.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

static int test_version_and_capabilities(void)
{
    Tlps_AbiInfo info = {0};
    Tlps_Version version = {0};
    Tlps_Capabilities capabilities = {0};
    Tlps_Version requested = {TLPS_ABI_MAJOR, TLPS_ABI_MINOR};
    Tlps_StatusInfo status_info = {0};

    info.struct_size = (uint32_t)sizeof(info);
    CHECK(Tlps_Abi_GetInfo(&info) == TLPS_STATUS_OK);
    CHECK(info.abi_version.major == TLPS_ABI_MAJOR);
    CHECK(info.abi_version.minor == TLPS_ABI_MINOR);
    CHECK(info.language_contract.major == 0u);
    CHECK(info.language_contract.minor == 4u);
    CHECK(info.public_baseline.major == 0u);
    CHECK(info.public_baseline.minor == 3u);
    CHECK(info.canonical_format.major == 1u);
    CHECK(Tlps_Abi_GetVersion(&version) == TLPS_STATUS_OK);
    CHECK(version.major == TLPS_ABI_MAJOR);
    capabilities.struct_size = (uint32_t)sizeof(capabilities);
    CHECK(Tlps_Abi_GetCapabilities(&capabilities) == TLPS_STATUS_OK);
    CHECK((capabilities.bits & TLPS_CAPABILITY_DOCUMENT) != 0u);
    CHECK((capabilities.bits & TLPS_CAPABILITY_CANONICAL_ENCODING) != 0u);
    CHECK((capabilities.bits & TLPS_CAPABILITY_EXACT_NUMBERS) != 0u);
    CHECK(Tlps_Abi_Negotiate(&requested, capabilities.bits, &info) ==
          TLPS_STATUS_OK);
    requested.major = 99u;
    CHECK(Tlps_Abi_Negotiate(&requested, 0u, &info) ==
          TLPS_STATUS_VERSION_MISMATCH);
    requested.major = TLPS_ABI_MAJOR;
    requested.minor = TLPS_ABI_MINOR + 1u;
    CHECK(Tlps_Abi_Negotiate(&requested, 0u, &info) ==
          TLPS_STATUS_VERSION_MISMATCH);
    requested.minor = TLPS_ABI_MINOR;
    CHECK(Tlps_Abi_Negotiate(&requested, UINT64_C(1) << 63, &info) ==
          TLPS_STATUS_CAPABILITY_MISMATCH);
    status_info.struct_size = (uint32_t)sizeof(status_info);
    CHECK(Tlps_Status_GetInfo(TLPS_STATUS_VERSION_MISMATCH, &status_info) ==
          TLPS_STATUS_OK);
    CHECK(status_info.name.length != 0u);
    return 0;
}

static int test_extensible_records(void)
{
    Tlps_AbiInfo small = {0};
    Tlps_Capabilities tiny = {0};
    struct
    {
        Tlps_AbiInfo info;
        uint64_t extension;
    } extended = {0};

    small.struct_size = 4u;
    CHECK(Tlps_Abi_GetInfo(&small) == TLPS_STATUS_INVALID_ARGUMENT);
    tiny.struct_size = 4u;
    CHECK(Tlps_Abi_GetCapabilities(&tiny) == TLPS_STATUS_INVALID_ARGUMENT);
    extended.info.struct_size = (uint32_t)sizeof(extended);
    extended.extension = UINT64_C(0xA5A5A5A5A5A5A5A5);
    CHECK(Tlps_Abi_GetInfo(&extended.info) == TLPS_STATUS_OK);
    CHECK(extended.info.struct_size == sizeof(Tlps_AbiInfo));
    CHECK(extended.extension == UINT64_C(0xA5A5A5A5A5A5A5A5));
    return 0;
}

static int test_public_canonical_path(void)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_EncodedBuffer *buffer = NULL;
    Tlps_ByteView view = {0};
    const char *source = "const host = \"localhost\";\ndefault host;\n";
    const char *expected = "const host = \"localhost\";\ndefault host;\n";

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              NULL) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_EncodeOwned(document, &encode_options, &buffer) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_EncodedBuffer_Data(buffer, &view) == TLPS_STATUS_OK);
    CHECK(view.length == strlen(expected));
    CHECK(memcmp(view.data, expected, view.length) == 0);
    CHECK(Tlps_EncodedBuffer_Release(buffer) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_convert_header_not_public(void)
{
    /* The conversion header must remain outside the installed public set. */
    FILE *file = fopen("../include/tlps/convert.h", "rb");
    if (file != NULL)
    {
        (void)fclose(file);
        return 1;
    }
    file = fopen("include/tlps/convert.h", "rb");
    if (file != NULL)
    {
        (void)fclose(file);
        return 1;
    }
    return 0;
}

int main(void)
{
    CHECK(test_version_and_capabilities() == 0);
    CHECK(test_extensible_records() == 0);
    CHECK(test_public_canonical_path() == 0);
    CHECK(test_convert_header_not_public() == 0);
    return 0;
}
