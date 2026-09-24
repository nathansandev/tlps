#ifndef TLPS_DIAGNOSTIC_H
#define TLPS_DIAGNOSTIC_H

#include "tlps/abi.h"

TLPS_EXTERN_C_BEGIN

typedef int32_t Tlps_DiagnosticSeverity;
#define TLPS_DIAGNOSTIC_ERROR ((Tlps_DiagnosticSeverity)1)

typedef int32_t Tlps_DiagnosticPhase;
#define TLPS_DIAGNOSTIC_PHASE_LEXICAL ((Tlps_DiagnosticPhase)1)
#define TLPS_DIAGNOSTIC_PHASE_SYNTAX ((Tlps_DiagnosticPhase)2)
#define TLPS_DIAGNOSTIC_PHASE_RESOLUTION ((Tlps_DiagnosticPhase)3)
#define TLPS_DIAGNOSTIC_PHASE_INFERENCE ((Tlps_DiagnosticPhase)4)
#define TLPS_DIAGNOSTIC_PHASE_VALIDATION ((Tlps_DiagnosticPhase)5)
#define TLPS_DIAGNOSTIC_PHASE_CONVERSION ((Tlps_DiagnosticPhase)6)
#define TLPS_DIAGNOSTIC_PHASE_ENCODING ((Tlps_DiagnosticPhase)7)

typedef int32_t Tlps_DiagnosticCode;
#define TLPS_DIAGNOSTIC_INVALID_UTF8 ((Tlps_DiagnosticCode)1001)
#define TLPS_DIAGNOSTIC_BOM ((Tlps_DiagnosticCode)1002)
#define TLPS_DIAGNOSTIC_NUL ((Tlps_DiagnosticCode)1003)
#define TLPS_DIAGNOSTIC_NON_ASCII_IDENTIFIER ((Tlps_DiagnosticCode)1004)
#define TLPS_DIAGNOSTIC_UNTERMINATED_STRING ((Tlps_DiagnosticCode)1005)
#define TLPS_DIAGNOSTIC_UNTERMINATED_COMMENT ((Tlps_DiagnosticCode)1006)
#define TLPS_DIAGNOSTIC_UNESCAPED_CONTROL ((Tlps_DiagnosticCode)1007)
#define TLPS_DIAGNOSTIC_INVALID_STRING_UTF8 ((Tlps_DiagnosticCode)1008)
#define TLPS_DIAGNOSTIC_TRUNCATED_ESCAPE ((Tlps_DiagnosticCode)1009)
#define TLPS_DIAGNOSTIC_TRUNCATED_NUMERIC_ESCAPE ((Tlps_DiagnosticCode)1010)
#define TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE ((Tlps_DiagnosticCode)1011)
#define TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE ((Tlps_DiagnosticCode)1012)
#define TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE ((Tlps_DiagnosticCode)1013)
#define TLPS_DIAGNOSTIC_INVALID_NUMBER ((Tlps_DiagnosticCode)1014)
#define TLPS_DIAGNOSTIC_SYNTAX ((Tlps_DiagnosticCode)2001)
#define TLPS_DIAGNOSTIC_INVALID_DECLARATION ((Tlps_DiagnosticCode)2002)
#define TLPS_DIAGNOSTIC_INVALID_VALUE ((Tlps_DiagnosticCode)2003)
#define TLPS_DIAGNOSTIC_INVALID_OBJECT_KEY ((Tlps_DiagnosticCode)2004)
#define TLPS_DIAGNOSTIC_DUPLICATE_DECLARATION ((Tlps_DiagnosticCode)3001)
#define TLPS_DIAGNOSTIC_DUPLICATE_FIELD ((Tlps_DiagnosticCode)3002)
#define TLPS_DIAGNOSTIC_DUPLICATE_KEY ((Tlps_DiagnosticCode)3003)
#define TLPS_DIAGNOSTIC_DUPLICATE_ENUM_MEMBER ((Tlps_DiagnosticCode)3004)
#define TLPS_DIAGNOSTIC_DUPLICATE_UNION_BRANCH ((Tlps_DiagnosticCode)3005)
#define TLPS_DIAGNOSTIC_STRUCT_CONST_CONFLICT ((Tlps_DiagnosticCode)3006)
#define TLPS_DIAGNOSTIC_UNKNOWN_TYPE ((Tlps_DiagnosticCode)4001)
#define TLPS_DIAGNOSTIC_UNKNOWN_STRUCT ((Tlps_DiagnosticCode)4002)
#define TLPS_DIAGNOSTIC_UNKNOWN_REFERENCE ((Tlps_DiagnosticCode)4003)
#define TLPS_DIAGNOSTIC_DEFAULT_TARGET ((Tlps_DiagnosticCode)4004)
#define TLPS_DIAGNOSTIC_RESERVED_NAME ((Tlps_DiagnosticCode)4005)
#define TLPS_DIAGNOSTIC_INFERENCE ((Tlps_DiagnosticCode)5001)
#define TLPS_DIAGNOSTIC_EMPTY_INFERENCE ((Tlps_DiagnosticCode)5002)
#define TLPS_DIAGNOSTIC_TYPE_ARITY ((Tlps_DiagnosticCode)5003)
#define TLPS_DIAGNOSTIC_TYPE_MISMATCH ((Tlps_DiagnosticCode)6001)
#define TLPS_DIAGNOSTIC_NUMERIC_RANGE ((Tlps_DiagnosticCode)6002)
#define TLPS_DIAGNOSTIC_STRUCT_FIELD_STATE ((Tlps_DiagnosticCode)6003)
#define TLPS_DIAGNOSTIC_MISSING_REQUIRED_FIELD ((Tlps_DiagnosticCode)6004)
#define TLPS_DIAGNOSTIC_RECURSION ((Tlps_DiagnosticCode)6005)
#define TLPS_DIAGNOSTIC_ENUM ((Tlps_DiagnosticCode)6006)
#define TLPS_DIAGNOSTIC_UNION_NO_MATCH ((Tlps_DiagnosticCode)6007)
#define TLPS_DIAGNOSTIC_UNION_AMBIGUOUS ((Tlps_DiagnosticCode)6008)
#define TLPS_DIAGNOSTIC_DISCRIMINATOR ((Tlps_DiagnosticCode)6009)
#define TLPS_DIAGNOSTIC_INVALID_OPTIONAL ((Tlps_DiagnosticCode)6010)
#define TLPS_DIAGNOSTIC_LIMIT ((Tlps_DiagnosticCode)7001)
#define TLPS_DIAGNOSTIC_INPUT_LIMIT ((Tlps_DiagnosticCode)7002)
#define TLPS_DIAGNOSTIC_TOKEN_LIMIT ((Tlps_DiagnosticCode)7003)
#define TLPS_DIAGNOSTIC_OUTPUT_LIMIT ((Tlps_DiagnosticCode)7004)
#define TLPS_DIAGNOSTIC_DIAGNOSTIC_LIMIT ((Tlps_DiagnosticCode)7005)
#define TLPS_DIAGNOSTIC_VALIDATION_LIMIT ((Tlps_DiagnosticCode)7006)
#define TLPS_DIAGNOSTIC_UNION_LIMIT ((Tlps_DiagnosticCode)7007)
#define TLPS_DIAGNOSTIC_REFERENCE_LIMIT ((Tlps_DiagnosticCode)7008)
#define TLPS_DIAGNOSTIC_CYCLE ((Tlps_DiagnosticCode)8001)
#define TLPS_DIAGNOSTIC_ENCODING ((Tlps_DiagnosticCode)8002)
#define TLPS_DIAGNOSTIC_WRITER ((Tlps_DiagnosticCode)8003)
#define TLPS_DIAGNOSTIC_TRUNCATED ((Tlps_DiagnosticCode)9001)

typedef struct Tlps_RelatedSpan
{
    uint32_t struct_size;
    Tlps_SourceSpan span;
    Tlps_TextView label;
} Tlps_RelatedSpan;

typedef struct Tlps_DiagnosticInfo
{
    uint32_t struct_size;
    Tlps_DiagnosticCode code;
    Tlps_DiagnosticSeverity severity;
    Tlps_DiagnosticPhase phase;
    uint32_t related_count;
    Tlps_SourceSpan primary_span;
    Tlps_TextView message;
    Tlps_TextView path;
    Tlps_TextView origin;
} Tlps_DiagnosticInfo;

TLPS_API Tlps_Status Tlps_DiagnosticList_Count(const Tlps_DiagnosticList *list,
                                               size_t *out_count);
TLPS_API Tlps_Status Tlps_DiagnosticList_At(const Tlps_DiagnosticList *list,
                                            size_t index,
                                            const Tlps_Diagnostic **out_diagnostic);
TLPS_API Tlps_Status Tlps_DiagnosticList_Begin(const Tlps_DiagnosticList *list,
                                               Tlps_Iterator **out_iterator);
TLPS_API Tlps_Status Tlps_Diagnostic_GetInfo(const Tlps_Diagnostic *diagnostic,
                                             Tlps_DiagnosticInfo *out_info);
TLPS_API Tlps_Status Tlps_Diagnostic_GetRelated(const Tlps_Diagnostic *diagnostic,
                                                size_t index,
                                                Tlps_RelatedSpan *out_related);
TLPS_API Tlps_Status Tlps_DiagnosticList_Release(Tlps_DiagnosticList *list);

/*
 * Diagnostic lists returned by a failed parse are independently owned by the
 * caller and must be released exactly once. Diagnostics obtained from a list
 * are borrowed and become invalid when that list is released. Messages,
 * paths, origins, and related labels are bounded UTF-8 views owned by the list.
 * The list is bounded by Tlps_Limits.max_diagnostics and may end with a
 * permanent TLPS_DIAGNOSTIC_TRUNCATED record when that bound is reached.
 */

TLPS_EXTERN_C_END

#endif
