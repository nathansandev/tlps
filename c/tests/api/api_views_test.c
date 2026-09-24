#include "tlps/abi.h"
#include "tlps/allocator.h"
#include "tlps/diagnostic.h"
#include "tlps/document.h"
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
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #expression); \
            return 1;     \
        }                 \
    } while (0)

static Tlps_Status parse_text(const char *text,
                              Tlps_Context **out_context,
                              Tlps_Document **out_document)
{
    Tlps_Allocator allocator;
    Tlps_ContextOptions options;
    Tlps_ParseOptions parse_options;
    Tlps_Status status;

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    options.allocator = &allocator;
    status = Tlps_Context_Create(&options, out_context);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    return Tlps_Document_ParseMemory(
        *out_context,
        (Tlps_ByteView){(const uint8_t *)text, strlen(text)},
        &parse_options,
        out_document,
        NULL);
}

static int text_eq(Tlps_TextView view, const char *expected)
{
    size_t length = strlen(expected);
    return view.length == length &&
           (length == 0u || memcmp(view.data, expected, length) == 0);
}

static int test_root_default_and_names(void)
{
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *root = NULL;
    const Tlps_Value *value = NULL;
    const Tlps_Value *def = NULL;
    Tlps_TextView name = {0};
    Tlps_Bool present = TLPS_FALSE;
    size_t count = 0u;
    Tlps_Iterator *iterator = NULL;
    Tlps_ValueInfo info = {0};

    CHECK(parse_text("const a = 1;\nconst b = true;\ndefault a;\n",
                     &context,
                     &document) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Root(document, &root) == TLPS_STATUS_OK);
    CHECK(root != NULL);
    CHECK(Tlps_Value_Length(root, &count) == TLPS_STATUS_OK);
    CHECK(count == 2u);
    CHECK(Tlps_Document_NameCount(document, &count) == TLPS_STATUS_OK);
    CHECK(count == 2u);
    CHECK(Tlps_Document_NameAt(document, 0u, &name) == TLPS_STATUS_OK);
    CHECK(text_eq(name, "a"));
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"b", 1u},
                              &value) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_GetBool(value, &present) == TLPS_STATUS_OK);
    CHECK(present == TLPS_TRUE);
    CHECK(Tlps_Document_Default(document, &def) == TLPS_STATUS_OK);
    CHECK(def != NULL);
    info.struct_size = (uint32_t)sizeof(info);
    CHECK(Tlps_Value_GetInfo(def, &info) == TLPS_STATUS_OK);
    CHECK(info.category == TLPS_VALUE_NUMBER);
    CHECK(Tlps_Document_DefaultName(document, &name, &present) == TLPS_STATUS_OK);
    CHECK(present == TLPS_TRUE);
    CHECK(text_eq(name, "a"));
    CHECK(Tlps_Document_NamesBegin(document, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetName(iterator, &name) == TLPS_STATUS_OK);
    CHECK(text_eq(name, "a"));
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetName(iterator, &name) == TLPS_STATUS_OK);
    CHECK(text_eq(name, "b"));
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_ITERATOR_END);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_presence_null_and_number(void)
{
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Value *config = NULL;
    const Tlps_Value *child = NULL;
    Tlps_Bool absent = TLPS_FALSE;
    Tlps_Bool present = TLPS_FALSE;
    Tlps_TextView lexeme = {0};
    Tlps_OwnedBuffer copied = {0};
    Tlps_Allocator allocator;
    Tlps_ValueInfo info = {0};
    const char *source =
        "struct Config {\n"
        "    required: string\n"
        "    optional: optional<string>\n"
        "    retries: uint8 = 3\n"
        "}\n"
        "const config = Config!{required = \"ok\", empty = null, "
        "\"future-field\" = [1, 2]};\n";

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(parse_text(source, &context, &document) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"config", 6u},
                              &config) == TLPS_STATUS_OK);
    info.struct_size = (uint32_t)sizeof(info);
    CHECK(Tlps_Value_GetInfo(config, &info) == TLPS_STATUS_OK);
    CHECK((info.flags & TLPS_VALUE_FLAG_FORCED) != 0u);
    CHECK(Tlps_Value_IsFieldAbsent(config,
                                   (Tlps_TextView){"optional", 8u},
                                   &absent) == TLPS_STATUS_OK);
    CHECK(absent == TLPS_TRUE);
    CHECK(Tlps_Value_Field(config,
                           (Tlps_TextView){"optional", 8u},
                           &child) == TLPS_STATUS_NOT_FOUND);
    CHECK(Tlps_Value_Field(config,
                           (Tlps_TextView){"empty", 5u},
                           &child) == TLPS_STATUS_OK);
    info.struct_size = (uint32_t)sizeof(info);
    CHECK(Tlps_Value_GetInfo(child, &info) == TLPS_STATUS_OK);
    CHECK(info.category == TLPS_VALUE_NULL);
    CHECK(Tlps_Value_FieldPresent(config,
                                  (Tlps_TextView){"retries", 7u},
                                  &present) == TLPS_STATUS_OK);
    CHECK(present == TLPS_TRUE);
    CHECK(Tlps_Value_Field(config,
                           (Tlps_TextView){"retries", 7u},
                           &child) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_GetNumber(child, &lexeme) == TLPS_STATUS_OK);
    CHECK(text_eq(lexeme, "3"));
    CHECK(Tlps_Value_CopyNumber(child, &copied) == TLPS_STATUS_OK);
    CHECK(copied.length == 1u && copied.data[0] == (uint8_t)'3');
    CHECK(Tlps_Allocator_ReleaseBuffer(&allocator, &copied) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_schema_and_union(void)
{
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Schema *schema = NULL;
    const Tlps_Type *type = NULL;
    const Tlps_Declaration *declaration = NULL;
    const Tlps_Value *value = NULL;
    Tlps_TypeInfo type_info = {0};
    Tlps_DeclarationInfo decl_info = {0};
    Tlps_ValueInfo value_info = {0};
    size_t count = 0u;
    const char *source =
        "type Strings = map<string>;\n"
        "type Numbers = map<number>;\n"
        "type Value = Strings | Numbers;\n"
        "const value: Value = {\"$type\": \"Strings\", name: \"edge\"};\n";

    CHECK(parse_text(source, &context, &document) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Schema(document, &schema) == TLPS_STATUS_OK);
    CHECK(Tlps_Schema_DeclarationCount(schema, &count) == TLPS_STATUS_OK);
    CHECK(count == 4u);
    CHECK(Tlps_Schema_FindType(schema,
                               (Tlps_TextView){"Value", 5u},
                               &type) == TLPS_STATUS_OK);
    type_info.struct_size = (uint32_t)sizeof(type_info);
    CHECK(Tlps_Type_GetInfo(type, &type_info) == TLPS_STATUS_OK);
    CHECK(type_info.kind == TLPS_TYPE_UNION);
    CHECK(type_info.requires_discriminator == TLPS_TRUE);
    CHECK(Tlps_Document_DeclarationAt(document, 3u, &declaration) ==
          TLPS_STATUS_OK);
    decl_info.struct_size = (uint32_t)sizeof(decl_info);
    CHECK(Tlps_Declaration_GetInfo(declaration, &decl_info) == TLPS_STATUS_OK);
    CHECK(decl_info.kind == TLPS_DECLARATION_CONST);
    CHECK(text_eq(decl_info.name, "value"));
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"value", 5u},
                              &value) == TLPS_STATUS_OK);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(value, &value_info) == TLPS_STATUS_OK);
    CHECK((value_info.flags & TLPS_VALUE_FLAG_DISCRIMINATED) != 0u);
    CHECK(text_eq(value_info.union_discriminator, "Strings"));
    CHECK(text_eq(value_info.union_discriminator_key, "$type"));
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_expanded_union_duplicate_label(void)
{
    const char *source =
        "struct First { value: string; }\n"
        "struct Second { value: number; }\n"
        "type Nested = First | Second;\n"
        "type NestedAlias = Nested;\n"
        "type ChainedAlias = NestedAlias;\n"
        "type Choice = ChainedAlias | First;\n";
    Tlps_Allocator allocator;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo info = {0};
    size_t count = 0u;

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    context_options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              &diagnostics) == TLPS_STATUS_PARSE_ERROR);
    CHECK(document == NULL);
    CHECK(diagnostics != NULL);
    CHECK(Tlps_DiagnosticList_Count(diagnostics, &count) == TLPS_STATUS_OK);
    CHECK(count != 0u);
    CHECK(Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic) ==
          TLPS_STATUS_OK);
    info.struct_size = (uint32_t)sizeof(info);
    CHECK(Tlps_Diagnostic_GetInfo(diagnostic, &info) == TLPS_STATUS_OK);
    CHECK(info.code == TLPS_DIAGNOSTIC_DUPLICATE_UNION_BRANCH);
    CHECK(info.phase == TLPS_DIAGNOSTIC_PHASE_VALIDATION);
    CHECK(Tlps_DiagnosticList_Release(diagnostics) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_complete_views_and_lifetime(void)
{
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    const Tlps_Schema *schema = NULL;
    const Tlps_Type *server_type = NULL;
    const Tlps_Type *mode_type = NULL;
    const Tlps_Type *choice_type = NULL;
    const Tlps_Field *field = NULL;
    const Tlps_EnumMember *member = NULL;
    const Tlps_Type *branch_type = NULL;
    const Tlps_Value *server = NULL;
    const Tlps_Value *default_value = NULL;
    Tlps_TypeInfo type_info = {0};
    Tlps_FieldInfo field_info = {0};
    Tlps_EnumMemberInfo member_info = {0};
    Tlps_UnionInfo union_info = {0};
    Tlps_ValueInfo value_info = {0};
    Tlps_DeclarationInfo declaration_info = {0};
    const Tlps_Value *selected = NULL;
    Tlps_TextView text = {0};
    Tlps_Iterator *iterator = NULL;
    size_t count = 0u;
    Tlps_Bool present = TLPS_FALSE;
    Tlps_Bool absent = TLPS_FALSE;
    const char *source =
        "type Port = uint16;\n"
        "struct Server { port: Port = 80; host: string = \"localhost\"; "
        "optional: optional<string> }\n"
        "enum Mode: string { dev = \"dev\"; prod = \"prod\" }\n"
        "type Strings = map<string>;\n"
        "type Numbers = map<number>;\n"
        "type Choice = Strings | Numbers;\n"
        "const primary = Server!{host = \"edge\", extra = true};\n"
        "const selected = primary;\n"
        "const mode: Mode = \"dev\";\n"
        "const choice: Choice = {\"$type\": \"Strings\", name: \"edge\"};\n"
        "default primary;\n";

    CHECK(parse_text(source, &context, &document) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Schema(document, &schema) == TLPS_STATUS_OK);
    CHECK(Tlps_Schema_FindType(schema,
                               (Tlps_TextView){"Server", 6u},
                               &server_type) == TLPS_STATUS_OK);
    type_info.struct_size = (uint32_t)sizeof(type_info);
    CHECK(Tlps_Type_GetInfo(server_type, &type_info) == TLPS_STATUS_OK);
    CHECK(type_info.kind == TLPS_TYPE_STRUCT);
    CHECK(text_eq(type_info.identity, "struct:Server"));
    CHECK(Tlps_Type_FieldCount(server_type, &count) == TLPS_STATUS_OK);
    CHECK(count == 3u);
    CHECK(Tlps_Type_FieldAt(server_type, 0u, &field) == TLPS_STATUS_OK);
    field_info.struct_size = (uint32_t)sizeof(field_info);
    CHECK(Tlps_Field_GetInfo(field, &field_info) == TLPS_STATUS_OK);
    CHECK(text_eq(field_info.name, "port"));
    CHECK(field_info.has_default == TLPS_TRUE);
    CHECK(field_info.default_value != NULL);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(field_info.default_value, &value_info) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Value_GetNumber(field_info.default_value, &text) == TLPS_STATUS_OK);
    CHECK(text_eq(text, "80"));
    CHECK(Tlps_Type_FieldAt(server_type, 2u, &field) == TLPS_STATUS_OK);
    field_info.struct_size = (uint32_t)sizeof(field_info);
    CHECK(Tlps_Field_GetInfo(field, &field_info) == TLPS_STATUS_OK);
    CHECK(field_info.optional == TLPS_TRUE && field_info.required == TLPS_FALSE);
    CHECK(Tlps_Type_FieldsBegin(server_type, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetName(iterator, &text) == TLPS_STATUS_OK);
    CHECK(text_eq(text, "port"));
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetName(iterator, &text) == TLPS_STATUS_OK);
    CHECK(text_eq(text, "host"));
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetName(iterator, &text) == TLPS_STATUS_OK);
    CHECK(text_eq(text, "optional"));
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_ITERATOR_END);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    iterator = NULL;

    CHECK(Tlps_Schema_FindType(schema,
                               (Tlps_TextView){"Mode", 4u},
                               &mode_type) == TLPS_STATUS_OK);
    CHECK(Tlps_Type_EnumMemberCount(mode_type, &count) == TLPS_STATUS_OK);
    CHECK(count == 2u);
    CHECK(Tlps_Type_EnumMemberAt(mode_type, 1u, &member) == TLPS_STATUS_OK);
    member_info.struct_size = (uint32_t)sizeof(member_info);
    CHECK(Tlps_EnumMember_GetInfo(member, &member_info) == TLPS_STATUS_OK);
    CHECK(text_eq(member_info.name, "prod"));
    CHECK(Tlps_Type_EnumMembersBegin(mode_type, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetEnumMember(iterator, &member) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetEnumMember(iterator, &member) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_ITERATOR_END);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    iterator = NULL;

    CHECK(Tlps_Schema_FindType(schema,
                               (Tlps_TextView){"Choice", 6u},
                               &choice_type) == TLPS_STATUS_OK);
    type_info.struct_size = (uint32_t)sizeof(type_info);
    CHECK(Tlps_Type_GetInfo(choice_type, &type_info) == TLPS_STATUS_OK);
    CHECK(type_info.kind == TLPS_TYPE_UNION && type_info.branch_count == 2u);
    union_info.struct_size = (uint32_t)sizeof(union_info);
    CHECK(Tlps_Type_GetUnionInfo(choice_type, &union_info) == TLPS_STATUS_OK);
    CHECK((union_info.flags & TLPS_UNION_FLAG_DISCRIMINATOR_REQUIRED) != 0u);
    CHECK(Tlps_Type_UnionBranchesBegin(choice_type, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetType(iterator, &branch_type) == TLPS_STATUS_OK);
    CHECK(branch_type != NULL);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Iterator_GetType(iterator, &branch_type) == TLPS_STATUS_OK);
    CHECK(branch_type != NULL);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_ITERATOR_END);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    iterator = NULL;

    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"primary", 7u},
                              &server) == TLPS_STATUS_OK);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(server, &value_info) == TLPS_STATUS_OK);
    CHECK((value_info.flags & TLPS_VALUE_FLAG_FORCED) != 0u);
    CHECK(value_info.span.start.byte_offset != 0u);
    CHECK(Tlps_Value_FieldPresent(server,
                                  (Tlps_TextView){"optional", 8u},
                                  &present) == TLPS_STATUS_OK);
    CHECK(present == TLPS_FALSE);
    CHECK(Tlps_Value_IsFieldAbsent(server,
                                   (Tlps_TextView){"optional", 8u},
                                   &absent) == TLPS_STATUS_OK);
    CHECK(absent == TLPS_TRUE);
    CHECK(Tlps_Value_Field(server,
                           (Tlps_TextView){"port", 4u},
                           &default_value) == TLPS_STATUS_OK);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(default_value, &value_info) == TLPS_STATUS_OK);
    CHECK((value_info.flags & TLPS_VALUE_FLAG_DEFAULTED) != 0u);
    CHECK(Tlps_Value_Field(server,
                           (Tlps_TextView){"extra", 5u},
                           &default_value) == TLPS_STATUS_OK);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(default_value, &value_info) == TLPS_STATUS_OK);
    CHECK((value_info.flags & TLPS_VALUE_FLAG_EXTRA) != 0u);
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"choice", 6u},
                              &default_value) == TLPS_STATUS_OK);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(default_value, &value_info) == TLPS_STATUS_OK);
    CHECK((value_info.flags & TLPS_VALUE_FLAG_DISCRIMINATED) != 0u);
    CHECK(value_info.union_path_count != 0u);
    CHECK(text_eq(value_info.union_discriminator, "Strings"));
    CHECK(Tlps_Value_UnionPathAt(default_value, 0u, &text) == TLPS_STATUS_OK);
    CHECK(text.length != 0u);
    {
        const Tlps_Declaration *declaration = NULL;
        CHECK(Tlps_Document_DeclarationAt(document, 6u, &declaration) ==
              TLPS_STATUS_OK);
        declaration_info.struct_size = (uint32_t)sizeof(declaration_info);
        CHECK(Tlps_Declaration_GetInfo(declaration, &declaration_info) ==
              TLPS_STATUS_OK);
        CHECK(declaration_info.dependency_count == 0u);
        CHECK(Tlps_Document_DeclarationAt(document, 7u, &declaration) ==
              TLPS_STATUS_OK);
        declaration_info.struct_size = (uint32_t)sizeof(declaration_info);
        CHECK(Tlps_Declaration_GetInfo(declaration, &declaration_info) ==
              TLPS_STATUS_OK);
        CHECK(declaration_info.dependency_count == 1u);
        CHECK(text_eq(declaration_info.reference, "primary"));
        CHECK(Tlps_Declaration_DependencyAt(declaration, 0u, &text) ==
              TLPS_STATUS_OK);
        CHECK(text_eq(text, "primary"));
        CHECK(declaration_info.span.start.byte_offset != 0u);
    }
    CHECK(Tlps_Document_Value(document,
                              (Tlps_TextView){"selected", 8u},
                              &selected) == TLPS_STATUS_OK);
    value_info.struct_size = (uint32_t)sizeof(value_info);
    CHECK(Tlps_Value_GetInfo(selected, &value_info) == TLPS_STATUS_OK);
    CHECK(text_eq(value_info.reference, "primary"));
    CHECK(text_eq(value_info.origin, "const reference"));
    CHECK(Tlps_Document_Default(document, &default_value) == TLPS_STATUS_OK);
    CHECK(default_value == server);

    CHECK(Tlps_Type_FieldsBegin(server_type, &iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_Release(document) == TLPS_STATUS_OK);
    CHECK(Tlps_Value_GetInfo(server, &value_info) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Schema_TypeCount(schema, &count) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Type_GetInfo(choice_type, &type_info) == TLPS_STATUS_INVALID_HANDLE);
    CHECK(Tlps_Iterator_Next(iterator) == TLPS_STATUS_STALE_VIEW);
    CHECK(Tlps_Iterator_Release(iterator) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

static int test_escaped_diagnostic_path(void)
{
    const char *source =
        "type Flags = map<bool>;\n"
        "const original = {\"a~/b\": 1};\n"
        "const config: Flags = original;\n";
    Tlps_Allocator allocator;
    Tlps_ContextOptions context_options;
    Tlps_ParseOptions parse_options;
    Tlps_Context *context = NULL;
    Tlps_Document *document = NULL;
    Tlps_DiagnosticList *diagnostics = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo info = {0};
    size_t count = 0u;

    CHECK(Tlps_Allocator_Init(&allocator) == TLPS_STATUS_OK);
    CHECK(Tlps_ContextOptions_Init(&context_options) == TLPS_STATUS_OK);
    CHECK(Tlps_ParseOptions_Init(&parse_options) == TLPS_STATUS_OK);
    context_options.allocator = &allocator;
    CHECK(Tlps_Context_Create(&context_options, &context) == TLPS_STATUS_OK);
    CHECK(Tlps_Document_ParseMemory(
              context,
              (Tlps_ByteView){(const uint8_t *)source, strlen(source)},
              &parse_options,
              &document,
              &diagnostics) == TLPS_STATUS_PARSE_ERROR);
    CHECK(document == NULL);
    CHECK(diagnostics != NULL);
    CHECK(Tlps_DiagnosticList_Count(diagnostics, &count) == TLPS_STATUS_OK);
    CHECK(count != 0u);
    CHECK(Tlps_DiagnosticList_At(diagnostics, 0u, &diagnostic) ==
          TLPS_STATUS_OK);
    info.struct_size = (uint32_t)sizeof(info);
    CHECK(Tlps_Diagnostic_GetInfo(diagnostic, &info) == TLPS_STATUS_OK);
    CHECK(text_eq(info.path, "/values/config/a~0~1b"));
    CHECK(Tlps_DiagnosticList_Release(diagnostics) == TLPS_STATUS_OK);
    CHECK(Tlps_Context_Release(context) == TLPS_STATUS_OK);
    return 0;
}

int main(void)
{
    CHECK(test_root_default_and_names() == 0);
    CHECK(test_presence_null_and_number() == 0);
    CHECK(test_schema_and_union() == 0);
    CHECK(test_expanded_union_duplicate_label() == 0);
    CHECK(test_complete_views_and_lifetime() == 0);
    CHECK(test_escaped_diagnostic_path() == 0);
    return 0;
}
