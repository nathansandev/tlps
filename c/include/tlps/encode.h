#ifndef TLPS_ENCODE_H
#define TLPS_ENCODE_H

#include "tlps/allocator.h"
#include "tlps/document.h"
#include "tlps/value.h"

TLPS_EXTERN_C_BEGIN

typedef struct Tlps_EncodeOptions
{
    uint32_t struct_size;
    uint32_t flags;
    uint64_t max_output_bytes;
} Tlps_EncodeOptions;

#define TLPS_ENCODE_FLAG_INCLUDE_SCHEMA ((uint32_t)1u << 0)
#define TLPS_ENCODE_FLAG_INCLUDE_DEFAULT ((uint32_t)1u << 1)

TLPS_API Tlps_Status Tlps_EncodeOptions_Init(Tlps_EncodeOptions *options);
TLPS_API Tlps_Status Tlps_Document_EncodeCanonical(const Tlps_Document *document,
                                                   const Tlps_EncodeOptions *options,
                                                   uint8_t *destination,
                                                   size_t capacity,
                                                   size_t *out_required);
TLPS_API Tlps_Status Tlps_Value_EncodeCanonical(const Tlps_Value *value,
                                                const Tlps_EncodeOptions *options,
                                                uint8_t *destination,
                                                size_t capacity,
                                                size_t *out_required);
TLPS_API Tlps_Status Tlps_Document_EncodeOwned(const Tlps_Document *document,
                                               const Tlps_EncodeOptions *options,
                                               Tlps_EncodedBuffer **out_buffer);
TLPS_API Tlps_Status Tlps_Value_EncodeOwned(const Tlps_Value *value,
                                            const Tlps_EncodeOptions *options,
                                            Tlps_EncodedBuffer **out_buffer);
TLPS_API Tlps_Status Tlps_EncodedBuffer_Data(const Tlps_EncodedBuffer *buffer,
                                             Tlps_ByteView *out_data);
TLPS_API Tlps_Status Tlps_EncodedBuffer_Release(Tlps_EncodedBuffer *buffer);

/*
 * Canonical encoding is deterministic and uses declaration order, field order,
 * array order, exact number lexemes, and the final default selector position.
 * A caller-buffer operation first computes the complete required size. It
 * returns TLPS_STATUS_BUFFER_TOO_SMALL without writing partial output when the
 * capacity is insufficient, and never writes beyond capacity. A zero-capacity
 * query is valid when destination is NULL. Output limits are checked before
 * allocation and before every append; a failed operation leaves no owned
 * output. Library-owned buffers are allocated by the source document's
 * allocator and are released exactly once with Tlps_EncodedBuffer_Release.
 * Encoding callbacks and typed conversion callbacks are deliberately outside
 * this stable ABI. The optional C-only conversion API is not declared here.
 */

TLPS_EXTERN_C_END

#endif
