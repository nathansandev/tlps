#ifndef TLPS_NUMBER_H
#define TLPS_NUMBER_H

#include "tlps/allocator.h"
#include "tlps/document.h"

Tlps_Status Tlps_Number_ValidateLexeme(Tlps_TextView lexeme,
                                       const Tlps_Limits *limits,
                                       size_t *out_digit_count);
Tlps_Status Tlps_Number_Validate(Tlps_TextView lexeme,
                                 const Tlps_Limits *limits);

Tlps_Status Tlps_Number_IsIntegral(Tlps_TextView lexeme,
                                   Tlps_Bool *out_integral);
Tlps_Status Tlps_Number_IsIntegralWithLimits(Tlps_TextView lexeme,
                                             const Tlps_Limits *limits,
                                             Tlps_Bool *out_integral);
Tlps_Status Tlps_Number_Equal(Tlps_TextView left,
                              Tlps_TextView right,
                              Tlps_Bool *out_equal);
Tlps_Status Tlps_Number_EqualWithLimits(Tlps_TextView left,
                                        Tlps_TextView right,
                                        const Tlps_Limits *limits,
                                        Tlps_Bool *out_equal);

Tlps_Status Tlps_Number_ToSigned(Tlps_TextView lexeme,
                                 unsigned bits,
                                 const Tlps_Limits *limits,
                                 int64_t *out_value);
Tlps_Status Tlps_Number_ToUnsigned(Tlps_TextView lexeme,
                                   unsigned bits,
                                   const Tlps_Limits *limits,
                                   uint64_t *out_value);
Tlps_Status Tlps_Number_ToInt64(Tlps_TextView lexeme,
                                const Tlps_Limits *limits,
                                int64_t *out_value);
Tlps_Status Tlps_Number_ToUint64(Tlps_TextView lexeme,
                                 const Tlps_Limits *limits,
                                 uint64_t *out_value);
Tlps_Status Tlps_Number_ToFloat32(Tlps_TextView lexeme,
                                  const Tlps_Limits *limits,
                                  float *out_value);
Tlps_Status Tlps_Number_ToFloat64(Tlps_TextView lexeme,
                                  const Tlps_Limits *limits,
                                  double *out_value);

Tlps_Status Tlps_Number_Canonical(Tlps_TextView lexeme,
                                  const Tlps_Allocator *allocator,
                                  Tlps_OwnedBuffer *out_canonical);
Tlps_Status Tlps_Number_CanonicalWithLimits(
    Tlps_TextView lexeme,
    const Tlps_Limits *limits,
    const Tlps_Allocator *allocator,
    Tlps_OwnedBuffer *out_canonical);

Tlps_DiagnosticCode Tlps_Number_DiagnosticCode(Tlps_Status status);

#endif
