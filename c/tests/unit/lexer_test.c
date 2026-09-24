#include "lexer/lexer.h"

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

static int diagnostic_code(const Tlps_Lexer *lexer,
                           Tlps_DiagnosticCode *out_code)
{
    Tlps_DiagnosticList *list = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    Tlps_DiagnosticInfo info = {0};
    size_t count = 0u;

    if (Tlps_Lexer_Diagnostics(lexer, &list) != TLPS_STATUS_OK || list == NULL ||
        Tlps_DiagnosticList_Count(list, &count) != TLPS_STATUS_OK || count == 0u ||
        Tlps_DiagnosticList_At(list, 0u, &diagnostic) != TLPS_STATUS_OK ||
        Tlps_Diagnostic_GetInfo(diagnostic, &info) != TLPS_STATUS_OK)
    {
        return 0;
    }
    *out_code = info.code;
    return 1;
}

static int diagnostic_info(const Tlps_Lexer *lexer, Tlps_DiagnosticInfo *out_info)
{
    Tlps_DiagnosticList *list = NULL;
    const Tlps_Diagnostic *diagnostic = NULL;
    size_t count = 0u;

    if (out_info == NULL ||
        Tlps_Lexer_Diagnostics(lexer, &list) != TLPS_STATUS_OK || list == NULL ||
        Tlps_DiagnosticList_Count(list, &count) != TLPS_STATUS_OK || count == 0u ||
        Tlps_DiagnosticList_At(list, 0u, &diagnostic) != TLPS_STATUS_OK ||
        Tlps_Diagnostic_GetInfo(diagnostic, out_info) != TLPS_STATUS_OK)
    {
        return 0;
    }
    return 1;
}

static int test_escape_diagnostic_spans(void)
{
    static const struct
    {
        const char *source;
        Tlps_DiagnosticCode code;
    } cases[] = {
        {"\"\\xG0\"", TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE},
        {"\"\\U00110000\"", TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE},
        {"\"\\uD800\"", TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE},
        {"\"\\q\"", TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE}};
    Tlps_Limits limits;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    for (size_t index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        const char *source = cases[index].source;
        Tlps_Lexer lexer;
        Tlps_DiagnosticInfo info = {0};

        CHECK(Tlps_Lexer_Init(&lexer,
                              NULL,
                              &limits,
                              (Tlps_ByteView){(const uint8_t *)source,
                                              strlen(source)}) == TLPS_STATUS_OK);
        CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
        CHECK(diagnostic_info(&lexer, &info) != 0);
        CHECK(info.code == cases[index].code);
        CHECK(info.phase == TLPS_DIAGNOSTIC_PHASE_LEXICAL);
        CHECK(info.primary_span.start.byte_offset == 0u);
        CHECK(info.primary_span.end.byte_offset == strlen(source) - 1u);
        Tlps_Lexer_Destroy(&lexer);
    }
    return 0;
}

static const Tlps_Token *find_token(const Tlps_TokenStream *stream,
                                    Tlps_TokenKind kind,
                                    const char *text)
{
    size_t count;
    size_t index;

    if (Tlps_TokenStream_Count(stream, &count) != TLPS_STATUS_OK)
    {
        return NULL;
    }
    for (index = 0u; index < count; ++index)
    {
        const Tlps_Token *token = NULL;

        if (Tlps_TokenStream_At(stream, index, &token) != TLPS_STATUS_OK)
        {
            return NULL;
        }
        if (token->kind == kind && token->lexeme.length == strlen(text) &&
            memcmp(token->lexeme.data, text, token->lexeme.length) == 0)
        {
            return token;
        }
    }
    return NULL;
}

static int test_lossless_stream(void)
{
    const char input[] =
        "const n = 1_000.25e-2; const s = \"a\\\"b\\n\";\r\n"
        "const y = 2;\r\n// line\r\n/* block\nkeep */ struct S { value: int32 }";
    Tlps_Lexer lexer;
    Tlps_Limits limits;
    Tlps_ByteView reconstructed = {NULL, 0u};
    const Tlps_TokenStream *stream;
    const Tlps_Token *number;
    const Tlps_Token *string;
    const Tlps_Token *second_const = NULL;
    size_t count;
    size_t index;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)input,
                                          sizeof(input) - 1u}) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    stream = Tlps_Lexer_Tokens(&lexer);
    CHECK(stream != NULL);
    CHECK(Tlps_TokenStream_Reconstruct(stream, &reconstructed) == TLPS_STATUS_OK);
    CHECK(reconstructed.length == sizeof(input) - 1u);
    CHECK(memcmp(reconstructed.data, input, reconstructed.length) == 0);
    CHECK(Tlps_TokenStream_Count(stream, &count) == TLPS_STATUS_OK);
    CHECK(count > 1u);
    number = find_token(stream, TLPS_TOKEN_NUMBER, "1_000.25e-2");
    CHECK(number != NULL);
    string = find_token(stream, TLPS_TOKEN_STRING, "\"a\\\"b\\n\"");
    CHECK(string != NULL);
    CHECK(Tlps_TokenKind_IsTrivia(TLPS_TOKEN_LINE_COMMENT) == TLPS_TRUE);
    CHECK(Tlps_TokenKind_IsTrivia(TLPS_TOKEN_IDENTIFIER) == TLPS_FALSE);
    for (index = 0u; index < count; ++index)
    {
        const Tlps_Token *candidate = NULL;

        CHECK(Tlps_TokenStream_At(stream, index, &candidate) == TLPS_STATUS_OK);
        if (candidate->kind == TLPS_TOKEN_CONST &&
            candidate->span.start.line == 2u)
        {
            second_const = candidate;
            break;
        }
    }
    CHECK(second_const != NULL);
    CHECK(second_const->span.start.line == 2u);
    CHECK(second_const->span.start.column == 1u);
    CHECK(second_const->span.start.byte_offset > 0u);
    CHECK(Tlps_Lexer_Position(&lexer).byte_offset == sizeof(input) - 1u);
    Tlps_Lexer_Destroy(&lexer);
    return 0;
}

static int test_near_keyword_identifier(void)
{
    const char input[] = "cons = 1; const value = 2;";
    Tlps_Limits limits;
    Tlps_Lexer lexer;
    const Tlps_TokenStream *stream;
    const Tlps_Token *token;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)input,
                                          sizeof(input) - 1u}) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    stream = Tlps_Lexer_Tokens(&lexer);
    CHECK(stream != NULL);
    token = find_token(stream, TLPS_TOKEN_IDENTIFIER, "cons");
    CHECK(token != NULL);
    CHECK(find_token(stream, TLPS_TOKEN_CONST, "const") != NULL);
    Tlps_Lexer_Destroy(&lexer);
    return 0;
}

static int test_malformed_source(void)
{
    const uint8_t input[] = {'a', 0xffu, 'b', 0u, 'c'};
    Tlps_Lexer lexer;
    Tlps_DiagnosticCode code = 0;
    Tlps_TokenStream *stream;
    Tlps_Limits limits;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){input, sizeof(input)}) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    stream = (Tlps_TokenStream *)Tlps_Lexer_Tokens(&lexer);
    CHECK(stream != NULL);
    CHECK(diagnostic_code(&lexer, &code) != 0);
    CHECK(code == TLPS_DIAGNOSTIC_INVALID_UTF8);
    CHECK(stream->items[1u].kind == TLPS_TOKEN_ERROR);
    CHECK(stream->items[1u].lexeme.length == 1u);
    CHECK(stream->items[1u].lexeme.data[0] == (char)0xffu);
    CHECK(stream->items[3u].kind == TLPS_TOKEN_ERROR);
    CHECK(stream->items[3u].diagnostic_code == TLPS_DIAGNOSTIC_NUL);
    Tlps_Lexer_Destroy(&lexer);

    {
        const uint8_t bom[] = {0xefu, 0xbbu, 0xbfu, 'x'};

        CHECK(Tlps_Lexer_Init(&lexer,
                              NULL,
                              &limits,
                              (Tlps_ByteView){bom, sizeof(bom)}) ==
              TLPS_STATUS_OK);
        CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
        stream = (Tlps_TokenStream *)Tlps_Lexer_Tokens(&lexer);
        CHECK(stream->items[0u].diagnostic_code == TLPS_DIAGNOSTIC_BOM);
        CHECK(stream->items[0u].lexeme.length == 3u);
        CHECK(stream->items[1u].kind == TLPS_TOKEN_IDENTIFIER);
        Tlps_Lexer_Destroy(&lexer);
    }
    return 0;
}

static int test_lexical_number_and_limits(void)
{
    static const char *const invalid_forms[] = {".5", "+1"};
    Tlps_Lexer lexer;
    Tlps_Limits limits;
    Tlps_Status status;
    Tlps_DiagnosticCode code = 0;
    size_t exact_count;
    const char input[] = "const value = 1.;";

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)input,
                                          sizeof(input) - 1u}) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    CHECK(diagnostic_code(&lexer, &code) != 0);
    CHECK(code == TLPS_DIAGNOSTIC_INVALID_NUMBER);
    Tlps_Lexer_Destroy(&lexer);

    for (size_t index = 0u;
         index < sizeof(invalid_forms) / sizeof(invalid_forms[0]);
         ++index)
    {
        const char *form = invalid_forms[index];
        const Tlps_Token *token;

        CHECK(Tlps_Lexer_Init(&lexer,
                              NULL,
                              &limits,
                              (Tlps_ByteView){(const uint8_t *)form,
                                              strlen(form)}) == TLPS_STATUS_OK);
        CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
        CHECK(diagnostic_code(&lexer, &code) != 0);
        CHECK(code == TLPS_DIAGNOSTIC_INVALID_NUMBER);
        token = find_token(Tlps_Lexer_Tokens(&lexer),
                           TLPS_TOKEN_NUMBER,
                           form);
        CHECK(token != NULL);
        CHECK(token->diagnostic_code == TLPS_DIAGNOSTIC_INVALID_NUMBER);
        Tlps_Lexer_Destroy(&lexer);
    }

    limits.max_number_digits = 2u;
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)"12_3", 4u}) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    /* Digit limits are enforced during resolution, not lexical scan. */
    CHECK(diagnostic_code(&lexer, &code) == 0);
    {
        const Tlps_Token *token = find_token(Tlps_Lexer_Tokens(&lexer),
                                             TLPS_TOKEN_NUMBER,
                                             "12_3");

        CHECK(token != NULL);
        CHECK(token->diagnostic_code == 0);
    }
    Tlps_Lexer_Destroy(&lexer);

    limits.max_number_digits = 100u;
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)"1 2", 3u}) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    CHECK(Tlps_TokenStream_Count(Tlps_Lexer_Tokens(&lexer), &exact_count) ==
          TLPS_STATUS_OK);
    Tlps_Lexer_Destroy(&lexer);
    limits.max_tokens = exact_count - 1u;
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)"1 2", 3u}) ==
          TLPS_STATUS_OK);
    status = Tlps_Lexer_Scan(&lexer);
    CHECK(status == TLPS_STATUS_LIMIT_EXCEEDED);
    CHECK(diagnostic_code(&lexer, &code) != 0);
    CHECK(code == TLPS_DIAGNOSTIC_TOKEN_LIMIT);
    Tlps_Lexer_Destroy(&lexer);
    return 0;
}

static int test_source_copy_and_long_identifier(void)
{
    uint8_t input[] = {'h', 'o', 's', 't'};
    Tlps_Limits limits;
    Tlps_Lexer lexer;
    Tlps_ByteView reconstructed;
    Tlps_DiagnosticCode code = 0;

    CHECK(Tlps_Limits_Init(&limits) == TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){input, sizeof(input)}) == TLPS_STATUS_OK);
    input[0] = 'x';
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    CHECK(Tlps_TokenStream_Reconstruct(Tlps_Lexer_Tokens(&lexer),
                                       &reconstructed) == TLPS_STATUS_OK);
    CHECK(reconstructed.data[0] == 'h');
    Tlps_Lexer_Destroy(&lexer);

    limits.max_identifier_bytes = 3u;
    CHECK(Tlps_Lexer_Init(&lexer,
                          NULL,
                          &limits,
                          (Tlps_ByteView){(const uint8_t *)"host", 4u}) ==
          TLPS_STATUS_OK);
    CHECK(Tlps_Lexer_Scan(&lexer) == TLPS_STATUS_OK);
    CHECK(diagnostic_code(&lexer, &code) != 0);
    CHECK(code == TLPS_DIAGNOSTIC_LIMIT);
    Tlps_Lexer_Destroy(&lexer);
    return 0;
}

int main(void)
{
    CHECK(test_escape_diagnostic_spans() == 0);
    CHECK(test_lossless_stream() == 0);
    CHECK(test_near_keyword_identifier() == 0);
    CHECK(test_malformed_source() == 0);
    CHECK(test_lexical_number_and_limits() == 0);
    CHECK(test_source_copy_and_long_identifier() == 0);
    return 0;
}
