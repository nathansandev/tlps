#include "internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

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
    Tlps_Limits limits;
    Tlps_DiagnosticList *list = NULL;
    Tlps_Diagnostic *diagnostic = NULL;
    const Tlps_Diagnostic *view = NULL;
    Tlps_DiagnosticInfo info = {0};
    Tlps_RelatedSpan related = {0};
    Tlps_DiagnosticList *bounded_list = NULL;
    const Tlps_Diagnostic *bounded_view = NULL;
    Tlps_DiagnosticInfo bounded_info = {0};
    Tlps_SourceSpan span = {
        {4u, 2u, 3u},
        {8u, 2u, 7u}};
    Tlps_TextView message = {"invalid input", 13u};
    Tlps_TextView path = {"/values/name", 12u};
    Tlps_TextView origin = {"unit", 4u};
    char long_message[5000];
    size_t index;
    size_t count;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    limits.max_diagnostics = 2u;
    limits.max_diagnostic_records = 0u;
    limits.max_related_spans = 1u;
    limits.max_string_bytes = 128u;
    CHECK(tlps_diagnostic_list_create(NULL, &limits, &list) == TLPS_STATUS_OK);
    CHECK(tlps_diagnostic_add(list,
                             TLPS_DIAGNOSTIC_SYNTAX,
                             TLPS_DIAGNOSTIC_ERROR,
                             TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                             span,
                             message,
                             path,
                             origin,
                             &diagnostic) == TLPS_STATUS_OK);
    CHECK(diagnostic != NULL);
    CHECK(tlps_diagnostic_add_related(diagnostic,
                                      span,
                                      (Tlps_TextView){"definition", 10u}) ==
          TLPS_STATUS_OK);
    CHECK(tlps_diagnostic_add_related(diagnostic,
                                      span,
                                      (Tlps_TextView){"second", 6u}) ==
          TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(Tlps_Diagnostic_GetInfo(diagnostic, &info) == TLPS_STATUS_OK);
    CHECK(info.code == TLPS_DIAGNOSTIC_SYNTAX);
    CHECK(info.primary_span.start.byte_offset == 4u);
    CHECK(info.message.length == message.length);
    CHECK(info.path.length == path.length);
    CHECK(Tlps_Diagnostic_GetRelated(diagnostic, 0u, &related) ==
          TLPS_STATUS_OK);
    CHECK(related.span.start.line == 2u);
    CHECK(related.label.length == 10u);
    CHECK(Tlps_DiagnosticList_Release(list) == TLPS_STATUS_OK);
    list = NULL;
    CHECK(tlps_diagnostic_list_create(NULL, &limits, &bounded_list) ==
          TLPS_STATUS_OK);
    CHECK(tlps_diagnostic_add(bounded_list,
                             TLPS_DIAGNOSTIC_INVALID_VALUE,
                             TLPS_DIAGNOSTIC_ERROR,
                             TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                             span,
                             message,
                             (Tlps_TextView){NULL, 0u},
                             origin,
                             NULL) == TLPS_STATUS_OK);
    CHECK(tlps_diagnostic_add(bounded_list,
                             TLPS_DIAGNOSTIC_INVALID_VALUE,
                             TLPS_DIAGNOSTIC_ERROR,
                             TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                             span,
                             message,
                             (Tlps_TextView){NULL, 0u},
                             origin,
                             NULL) == TLPS_STATUS_OK);
    CHECK(tlps_diagnostic_add(bounded_list,
                             TLPS_DIAGNOSTIC_INVALID_VALUE,
                             TLPS_DIAGNOSTIC_ERROR,
                             TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                             span,
                             message,
                             (Tlps_TextView){NULL, 0u},
                             origin,
                             NULL) == TLPS_STATUS_OK);
    CHECK(Tlps_DiagnosticList_Count(bounded_list, &count) == TLPS_STATUS_OK);
    CHECK(count == 3u);
    CHECK(Tlps_DiagnosticList_At(bounded_list, 2u, &view) == TLPS_STATUS_OK);
    CHECK(view != NULL);
    CHECK(Tlps_Diagnostic_GetInfo(view, &info) == TLPS_STATUS_OK);
    CHECK(info.code == TLPS_DIAGNOSTIC_TRUNCATED);
    CHECK(info.phase == TLPS_DIAGNOSTIC_PHASE_VALIDATION);
    CHECK(info.related_count == 0u);

    for (index = 0u; index < sizeof(long_message); ++index)
    {
        long_message[index] = 'x';
    }
    CHECK(Tlps_DiagnosticList_Release(bounded_list) == TLPS_STATUS_OK);
    bounded_list = NULL;
    CHECK(tlps_diagnostic_list_create(NULL, &limits, &bounded_list) ==
          TLPS_STATUS_OK);
    CHECK(tlps_diagnostic_add(bounded_list,
                             TLPS_DIAGNOSTIC_INVALID_VALUE,
                             TLPS_DIAGNOSTIC_ERROR,
                             TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                             span,
                             (Tlps_TextView){long_message, sizeof(long_message)},
                             (Tlps_TextView){NULL, 0u},
                             origin,
                             NULL) == TLPS_STATUS_OK);
    CHECK(Tlps_DiagnosticList_At(bounded_list, 0u, &bounded_view) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Diagnostic_GetInfo(bounded_view, &bounded_info) ==
          TLPS_STATUS_OK);
    CHECK(bounded_info.message.length <= 128u);
    CHECK(Tlps_DiagnosticList_Release(bounded_list) == TLPS_STATUS_OK);

    limits.max_diagnostics = 0u;
    limits.max_diagnostic_records = 8u;
    limits.max_reference_work = 7u;
    limits.max_const_reference_work = 0u;
    CHECK(tlps_limits_normalize(&limits, &limits) == TLPS_STATUS_OK);
    CHECK(limits.max_reference_work == 7u);
    CHECK(limits.max_const_reference_work == 7u);
    CHECK(limits.max_diagnostics == 8u);
    CHECK(limits.max_diagnostic_records == 8u);
    CHECK(limits.max_input_bytes != 0u);
    CHECK(limits.max_output_bytes != 0u);
    CHECK(limits.max_tokens != 0u);
    CHECK(limits.max_depth != 0u);
    CHECK(limits.max_type_depth != 0u);
    CHECK(limits.max_type_nodes != 0u);
    CHECK(limits.max_declarations != 0u);
    CHECK(limits.max_identifier_bytes != 0u);
    CHECK(limits.max_struct_fields != 0u);
    CHECK(limits.max_map_entries != 0u);
    CHECK(limits.max_array_entries != 0u);
    CHECK(limits.max_string_bytes != 0u);
    CHECK(limits.max_key_bytes != 0u);
    CHECK(limits.max_value_nodes != 0u);
    CHECK(limits.max_enum_members != 0u);
    CHECK(limits.max_union_branches != 0u);
    CHECK(limits.max_total_struct_fields != 0u);
    CHECK(limits.max_total_enum_members != 0u);
    CHECK(limits.max_total_union_branches != 0u);
    CHECK(limits.max_total_array_entries != 0u);
    CHECK(limits.max_total_map_entries != 0u);
    CHECK(limits.max_validation_work != 0u);
    CHECK(limits.max_union_work != 0u);
    CHECK(limits.max_related_spans != 0u);
    CHECK(limits.max_conversion_nodes != 0u);
    CHECK(limits.max_number_digits != 0u);
    CHECK(limits.max_number_exponent > 0);
    return 0;
}
