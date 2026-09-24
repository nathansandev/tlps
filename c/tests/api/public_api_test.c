#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/diagnostic.h"
#include "tlps/document.h"
#include "tlps/encode.h"

#include <stddef.h>
#include <stdint.h>

#define CHECK(expression) \
    do                    \
    {                     \
        if (!(expression)) \
        {                 \
            return 1;     \
        }                 \
    } while (0)

int main(void)
{
    Tlps_AbiInfo abi_info = {0};
    Tlps_StatusInfo status_info = {0};
    Tlps_Version requested = {TLPS_ABI_MAJOR, TLPS_ABI_MINOR};
    Tlps_Limits limits;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_EncodeOptions encode_options;
    Tlps_Allocator allocator;
    Tlps_AllocatorOptions allocator_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo diagnostic_info = {0};
    Tlps_Limits copied_limits = {0};
    size_t count;
    const uint8_t input[] = {'x', 'y'};

    CHECK(Tlps_Abi_GetInfo(&abi_info) == TLPS_STATUS_OK);
    CHECK(abi_info.abi_version.major == TLPS_ABI_MAJOR);
    CHECK(abi_info.language_contract.minor == 4u);
    CHECK(Tlps_Abi_Negotiate(&requested, abi_info.capabilities.bits, &abi_info) ==
          TLPS_STATUS_OK);
    requested.major = 99u;
    CHECK(Tlps_Abi_Negotiate(&requested, 0u, &abi_info) ==
          TLPS_STATUS_VERSION_MISMATCH);
    CHECK(Tlps_Status_GetInfo(TLPS_STATUS_LIMIT_EXCEEDED, &status_info) ==
          TLPS_STATUS_OK);
    CHECK(status_info.name.length != 0u);
    CHECK(Tlps_Status_IsSuccess(TLPS_STATUS_OK) == TLPS_TRUE);
    CHECK(Tlps_Status_IsSuccess(TLPS_STATUS_INTERNAL_ERROR) == TLPS_FALSE);

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_AllocatorOptions_Init(&allocator_options) == TLPS_STATUS_OK);
    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    CHECK(Tlps_EncodeOptions_Init(&encode_options) == TLPS_STATUS_OK);
    limits.max_input_bytes = 1u;
    context_options.allocator = &allocator;
    context_options.limits = &limits;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_GetLimits(context, &copied_limits) == TLPS_STATUS_OK);
    CHECK(copied_limits.max_input_bytes == 1u);
    parse_options.limits = NULL;
    CHECK(Tlps_Document_ParseMemory(context,
                                    (Tlps_ByteView){input, sizeof(input)},
                                    &parse_options,
                                    &document,
                                    &diagnostics) == TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(document == NULL);
    CHECK(diagnostics != NULL);
    CHECK(Tlps_DiagnosticList_Count(diagnostics, &count) == TLPS_STATUS_OK);
    CHECK(count == 1u);
    CHECK(Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Diagnostic_GetInfo(diagnostic, &diagnostic_info) == TLPS_STATUS_OK);
    CHECK(diagnostic_info.code == TLPS_DIAGNOSTIC_INPUT_LIMIT);
    CHECK(diagnostic_info.phase == TLPS_DIAGNOSTIC_PHASE_SYNTAX);
    CHECK(Tlps_DiagnosticList_Release(diagnostics) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(NULL) == TLPS_STATUS_INVALID_ARGUMENT);
    return 0;
}
