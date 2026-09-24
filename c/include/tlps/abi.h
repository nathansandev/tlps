#ifndef TLPS_ABI_H
#define TLPS_ABI_H

#include <stddef.h>
#include <stdint.h>

#define TLPS_ABI_MAJOR 1u
#define TLPS_ABI_MINOR 0u
#define TLPS_LANGUAGE_CONTRACT_VERSION "v0.4.0-target"
#define TLPS_PUBLIC_BASELINE_VERSION "v0.3.0"
#define TLPS_CANONICAL_FORMAT_VERSION "v1"
#define TLPS_ABI_VERSION_MAJOR TLPS_ABI_MAJOR
#define TLPS_ABI_VERSION_MINOR TLPS_ABI_MINOR
#define TLPS_ABI_LANGUAGE_CONTRACT_VERSION TLPS_LANGUAGE_CONTRACT_VERSION
#define TLPS_ABI_PUBLIC_BASELINE_VERSION TLPS_PUBLIC_BASELINE_VERSION
#define TLPS_ABI_CANONICAL_FORMAT_VERSION TLPS_CANONICAL_FORMAT_VERSION

#if defined(_WIN32) && defined(TLPS_BUILD_SHARED)
#if defined(TLPS_BUILDING_LIBRARY)
#define TLPS_API __declspec(dllexport)
#else
#define TLPS_API __declspec(dllimport)
#endif
#elif defined(TLPS_BUILD_SHARED) && (defined(__GNUC__) || defined(__clang__))
#define TLPS_API __attribute__((visibility("default")))
#else
#define TLPS_API
#endif

#ifdef __cplusplus
#define TLPS_EXTERN_C_BEGIN extern "C" {
#define TLPS_EXTERN_C_END }
#else
#define TLPS_EXTERN_C_BEGIN
#define TLPS_EXTERN_C_END
#endif

TLPS_EXTERN_C_BEGIN

typedef uint8_t Tlps_Bool;
#define TLPS_FALSE ((Tlps_Bool)0u)
#define TLPS_TRUE ((Tlps_Bool)1u)

typedef int32_t Tlps_Status;

#define TLPS_STATUS_OK ((Tlps_Status)0)
#define TLPS_STATUS_INVALID_ARGUMENT ((Tlps_Status)1)
#define TLPS_STATUS_INVALID_HANDLE ((Tlps_Status)2)
#define TLPS_STATUS_OUT_OF_MEMORY ((Tlps_Status)3)
#define TLPS_STATUS_LIMIT_EXCEEDED ((Tlps_Status)4)
#define TLPS_STATUS_INVALID_INPUT ((Tlps_Status)5)
#define TLPS_STATUS_PARSE_ERROR ((Tlps_Status)6)
#define TLPS_STATUS_NOT_FOUND ((Tlps_Status)7)
#define TLPS_STATUS_TYPE_MISMATCH ((Tlps_Status)8)
#define TLPS_STATUS_BUFFER_TOO_SMALL ((Tlps_Status)9)
#define TLPS_STATUS_OVERFLOW ((Tlps_Status)10)
#define TLPS_STATUS_UNSUPPORTED ((Tlps_Status)11)
#define TLPS_STATUS_VERSION_MISMATCH ((Tlps_Status)12)
#define TLPS_STATUS_CAPABILITY_MISMATCH ((Tlps_Status)13)
#define TLPS_STATUS_CALLBACK_ERROR ((Tlps_Status)14)
#define TLPS_STATUS_CALLBACK_EOF ((Tlps_Status)15)
#define TLPS_STATUS_THREAD_VIOLATION ((Tlps_Status)16)
#define TLPS_STATUS_STALE_VIEW ((Tlps_Status)17)
#define TLPS_STATUS_RELEASED ((Tlps_Status)18)
#define TLPS_STATUS_ITERATOR_END ((Tlps_Status)19)
#define TLPS_STATUS_INTERNAL_ERROR ((Tlps_Status)20)

typedef struct Tlps_Context Tlps_Context;
typedef struct Tlps_Document Tlps_Document;
typedef struct Tlps_Value Tlps_Value;
typedef struct Tlps_Schema Tlps_Schema;
typedef struct Tlps_Type Tlps_Type;
typedef struct Tlps_Declaration Tlps_Declaration;
typedef struct Tlps_Field Tlps_Field;
typedef struct Tlps_EnumMember Tlps_EnumMember;
typedef struct Tlps_Iterator Tlps_Iterator;
typedef struct Tlps_DiagnosticList Tlps_DiagnosticList;
typedef struct Tlps_Diagnostic Tlps_Diagnostic;
typedef struct Tlps_EncodedBuffer Tlps_EncodedBuffer;

typedef int32_t Tlps_IteratorKind;
#define TLPS_ITERATOR_VALUE_CHILDREN ((Tlps_IteratorKind)1)
#define TLPS_ITERATOR_DOCUMENT_NAMES ((Tlps_IteratorKind)2)
#define TLPS_ITERATOR_DECLARATIONS ((Tlps_IteratorKind)3)
#define TLPS_ITERATOR_TYPES ((Tlps_IteratorKind)4)
#define TLPS_ITERATOR_FIELDS ((Tlps_IteratorKind)5)
#define TLPS_ITERATOR_ENUM_MEMBERS ((Tlps_IteratorKind)6)
#define TLPS_ITERATOR_UNION_BRANCHES ((Tlps_IteratorKind)7)
#define TLPS_ITERATOR_DIAGNOSTICS ((Tlps_IteratorKind)8)

typedef struct Tlps_ByteView
{
    const uint8_t *data;
    size_t length;
} Tlps_ByteView;

typedef struct Tlps_TextView
{
    const char *data;
    size_t length;
} Tlps_TextView;

typedef struct Tlps_OwnedBuffer
{
    uint8_t *data;
    size_t length;
} Tlps_OwnedBuffer;

typedef struct Tlps_Version
{
    uint32_t major;
    uint32_t minor;
} Tlps_Version;

typedef struct Tlps_Capabilities
{
    uint32_t struct_size;
    uint32_t reserved;
    uint64_t bits;
} Tlps_Capabilities;

#define TLPS_CAPABILITY_DOCUMENT ((uint64_t)1u << 0)
#define TLPS_CAPABILITY_SCHEMA ((uint64_t)1u << 1)
#define TLPS_CAPABILITY_VALUE_INSPECTION ((uint64_t)1u << 2)
#define TLPS_CAPABILITY_DIAGNOSTICS ((uint64_t)1u << 3)
#define TLPS_CAPABILITY_LIMITS ((uint64_t)1u << 4)
#define TLPS_CAPABILITY_CALLBACK_INPUT ((uint64_t)1u << 5)
#define TLPS_CAPABILITY_CANONICAL_ENCODING ((uint64_t)1u << 6)
#define TLPS_CAPABILITY_DISCRIMINATED_UNIONS ((uint64_t)1u << 7)
#define TLPS_CAPABILITY_EXACT_NUMBERS ((uint64_t)1u << 8)

typedef struct Tlps_AbiInfo
{
    uint32_t struct_size;
    uint32_t reserved;
    Tlps_Version abi_version;
    Tlps_Version language_contract;
    Tlps_Version public_baseline;
    Tlps_Version canonical_format;
    Tlps_Capabilities capabilities;
} Tlps_AbiInfo;

typedef struct Tlps_StatusInfo
{
    uint32_t struct_size;
    Tlps_Status status;
    uint32_t reserved;
    Tlps_TextView name;
} Tlps_StatusInfo;

typedef struct Tlps_SourcePosition
{
    uint64_t byte_offset;
    uint32_t line;
    uint32_t column;
} Tlps_SourcePosition;

typedef struct Tlps_SourceSpan
{
    Tlps_SourcePosition start;
    Tlps_SourcePosition end;
} Tlps_SourceSpan;

#define TLPS_POSITION_UNAVAILABLE UINT64_MAX

TLPS_API Tlps_Status Tlps_Abi_GetInfo(Tlps_AbiInfo *out_info);
TLPS_API Tlps_Status Tlps_Abi_GetVersion(Tlps_Version *out_version);
TLPS_API Tlps_Status Tlps_Abi_GetCapabilities(Tlps_Capabilities *out_capabilities);
TLPS_API Tlps_Status Tlps_Abi_Negotiate(const Tlps_Version *requested,
                                        uint64_t requested_capabilities,
                                        Tlps_AbiInfo *out_info);
TLPS_API Tlps_Status Tlps_Status_GetInfo(Tlps_Status status, Tlps_StatusInfo *out_info);
TLPS_API Tlps_Bool Tlps_Status_IsSuccess(Tlps_Status status);

/*
 * Views are borrowed, are not NUL terminated, and use UTF-8 for text. A view
 * is valid only while its documented owner remains alive and unmodified.
 * Tlps_OwnedBuffer is released with Tlps_Allocator_ReleaseBuffer.
 */

TLPS_EXTERN_C_END

#endif
