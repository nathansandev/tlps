#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/diagnostic.h"
#include "tlps/document.h"
#include "tlps/encode.h"
#include "tlps/schema.h"
#include "tlps/value.h"

int tlps_public_header_compile_cpp()
{
    Tlps_ContextOptions context_options{};
    Tlps_ParseOptions parse_options{};
    Tlps_EncodeOptions encode_options{};
    Tlps_Limits limits{};
    Tlps_AllocatorOptions allocator_options{};

    (void)Tlps_ContextOptions_Init(&context_options);
    (void)Tlps_ParseOptions_Init(&parse_options);
    (void)Tlps_EncodeOptions_Init(&encode_options);
    (void)Tlps_Limits_Init(&limits);
    (void)Tlps_AllocatorOptions_Init(&allocator_options);
    return static_cast<int>(sizeof(Tlps_AbiInfo) + sizeof(Tlps_DiagnosticInfo) +
                            sizeof(Tlps_ValueInfo) + sizeof(Tlps_TypeInfo));
}
