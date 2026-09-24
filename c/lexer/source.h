#ifndef TLPS_LEXER_SOURCE_H
#define TLPS_LEXER_SOURCE_H

#include "tlps/allocator.h"
#include "tlps/document.h"

typedef struct Tlps_Source
{
    Tlps_Allocator allocator;
    Tlps_Limits limits;
    Tlps_OwnedBuffer storage;
} Tlps_Source;

Tlps_Status Tlps_Source_Init(Tlps_Source *source,
                             const Tlps_Allocator *allocator,
                             const Tlps_Limits *limits,
                             Tlps_ByteView input);
void Tlps_Source_Destroy(Tlps_Source *source);
Tlps_ByteView Tlps_Source_View(const Tlps_Source *source);

Tlps_Status Tlps_Source_DecodeUtf8(Tlps_ByteView input,
                                   size_t offset,
                                   uint32_t *out_scalar,
                                   size_t *out_width);
Tlps_Status Tlps_Source_ValidateUtf8(Tlps_ByteView input,
                                     size_t *out_invalid_offset);
Tlps_Status Tlps_Source_PositionAt(Tlps_ByteView input,
                                   size_t offset,
                                   Tlps_SourcePosition *out_position);
Tlps_Status Tlps_Source_Advance(Tlps_ByteView input,
                                size_t *inout_offset,
                                Tlps_SourcePosition *inout_position);

#endif
