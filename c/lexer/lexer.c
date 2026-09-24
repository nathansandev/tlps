#include "internal.h"
#include "lexer/lexer.h"
#include "number.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct LexerMark
{
    size_t offset;
    Tlps_SourcePosition position;
} LexerMark;

typedef struct LexerError
{
    Tlps_DiagnosticCode code;
    Tlps_DiagnosticPhase phase;
    Tlps_TextView message;
    size_t start;
    size_t end;
} LexerError;

static Tlps_TextView static_text(const char *text)
{
    return (Tlps_TextView){text, text == NULL ? 0u : strlen(text)};
}

static Tlps_SourceSpan source_span(const Tlps_Lexer *lexer,
                                  size_t start,
                                  size_t end)
{
    Tlps_SourceSpan span;

    memset(&span, 0, sizeof(span));
    (void)Tlps_Source_PositionAt(Tlps_Source_View(&lexer->source),
                                 start,
                                 &span.start);
    (void)Tlps_Source_PositionAt(Tlps_Source_View(&lexer->source),
                                 end,
                                 &span.end);
    return span;
}

static LexerMark lexer_mark(const Tlps_Lexer *lexer)
{
    LexerMark mark;

    mark.offset = lexer->offset;
    mark.position = lexer->position;
    return mark;
}

static void lexer_advance(Tlps_Lexer *lexer)
{
    (void)Tlps_Source_Advance(Tlps_Source_View(&lexer->source),
                              &lexer->offset,
                              &lexer->position);
}

static Tlps_Bool at_end(const Tlps_Lexer *lexer)
{
    return lexer->offset >= Tlps_Source_View(&lexer->source).length
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static uint8_t current_byte(const Tlps_Lexer *lexer)
{
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);

    return source.data[lexer->offset];
}

static Tlps_Bool next_is(const Tlps_Lexer *lexer, uint8_t value)
{
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);

    return lexer->offset < source.length && current_byte(lexer) == value
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool following_is(const Tlps_Lexer *lexer, uint8_t value)
{
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);

    return lexer->offset + 1u < source.length &&
                   source.data[lexer->offset + 1u] == value
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Token token_from_mark(const Tlps_Lexer *lexer,
                                  LexerMark mark,
                                  Tlps_TokenKind kind)
{
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);
    Tlps_Token token;

    memset(&token, 0, sizeof(token));
    token.kind = kind;
    token.span.start = mark.position;
    token.span.end = lexer->position;
    token.lexeme.data = (const char *)(source.data + mark.offset);
    token.lexeme.length = lexer->offset - mark.offset;
    token.text = token.lexeme;
    return token;
}

static void set_error(LexerError *error,
                      Tlps_DiagnosticCode code,
                      Tlps_DiagnosticPhase phase,
                      const char *message,
                      size_t start,
                      size_t end)
{
    if (error->code != 0)
    {
        return;
    }
    error->code = code;
    error->phase = phase;
    error->message = static_text(message);
    error->start = start;
    error->end = end;
}

static void set_error_at_current(LexerError *error,
                                 Tlps_DiagnosticCode code,
                                 Tlps_DiagnosticPhase phase,
                                 const char *message,
                                 size_t offset)
{
    set_error(error, code, phase, message, offset, offset);
}

static Tlps_Bool terminal_newline_offset(const Tlps_Lexer *lexer,
                                         size_t error_offset)
{
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);
    size_t terminal_offset;

    if (source.length == 0u ||
        (source.data[source.length - 1u] != UINT8_C('\n') &&
         source.data[source.length - 1u] != UINT8_C('\r')))
    {
        return TLPS_FALSE;
    }
    terminal_offset = source.length - 1u;
    if (source.data[terminal_offset] == UINT8_C('\n') && terminal_offset != 0u &&
        source.data[terminal_offset - 1u] == UINT8_C('\r'))
    {
        --terminal_offset;
    }
    return error_offset == terminal_offset ? TLPS_TRUE : TLPS_FALSE;
}

static void apply_error(const Tlps_Lexer *lexer,
                        Tlps_Token *token,
                        const LexerError *error)
{
    if (error->code == 0)
    {
        return;
    }
    token->diagnostic_code = error->code;
    token->diagnostic_phase = error->phase;
    token->diagnostic_message = error->message;
    token->diagnostic_span = source_span(lexer, error->start, error->end);
}

static Tlps_Status record_token(Tlps_Lexer *lexer,
                                Tlps_Token token,
                                const LexerError *error)
{
    apply_error(lexer, &token, error);
    return Tlps_TokenStream_Record(&lexer->stream, token);
}

static Tlps_Bool ascii_digit(uint8_t value)
{
    return value >= UINT8_C('0') && value <= UINT8_C('9') ? TLPS_TRUE
                                                           : TLPS_FALSE;
}

static Tlps_Bool identifier_start(uint8_t value)
{
    return (value >= UINT8_C('a') && value <= UINT8_C('z')) ||
                   (value >= UINT8_C('A') && value <= UINT8_C('Z')) ||
                   value == UINT8_C('_')
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_Bool identifier_continue(uint8_t value)
{
    return identifier_start(value) == TLPS_TRUE || ascii_digit(value) == TLPS_TRUE
               ? TLPS_TRUE
               : TLPS_FALSE;
}

static Tlps_TokenKind identifier_kind(Tlps_TextView text)
{
    if (text.length == 5u && memcmp(text.data, "const", 5u) == 0)
    {
        return TLPS_TOKEN_CONST;
    }
    if (text.length == 6u && memcmp(text.data, "struct", 6u) == 0)
    {
        return TLPS_TOKEN_STRUCT;
    }
    if (text.length == 4u && memcmp(text.data, "type", 4u) == 0)
    {
        return TLPS_TOKEN_TYPE;
    }
    if (text.length == 4u && memcmp(text.data, "enum", 4u) == 0)
    {
        return TLPS_TOKEN_ENUM;
    }
    if (text.length == 7u && memcmp(text.data, "default", 7u) == 0)
    {
        return TLPS_TOKEN_DEFAULT;
    }
    if ((text.length == 4u && memcmp(text.data, "true", 4u) == 0) ||
        (text.length == 5u && memcmp(text.data, "false", 5u) == 0))
    {
        return TLPS_TOKEN_BOOLEAN;
    }
    if (text.length == 4u && memcmp(text.data, "null", 4u) == 0)
    {
        return TLPS_TOKEN_NULL;
    }
    return TLPS_TOKEN_IDENTIFIER;
}

static Tlps_Bool number_boundary(uint8_t value)
{
    switch (value)
    {
    case UINT8_C(' '):
    case UINT8_C('\t'):
    case UINT8_C('\r'):
    case UINT8_C('\n'):
    case UINT8_C('='):
    case UINT8_C(':'):
    case UINT8_C(','):
    case UINT8_C(';'):
    case UINT8_C('{'):
    case UINT8_C('}'):
    case UINT8_C('['):
    case UINT8_C(']'):
    case UINT8_C('!'):
    case UINT8_C('|'):
    case UINT8_C('<'):
    case UINT8_C('>'):
    case UINT8_C('"'):
    case UINT8_C('/'):
        return TLPS_TRUE;
    default:
        return value == 0u || value >= UINT8_C(0x80) ? TLPS_TRUE : TLPS_FALSE;
    }
}

static Tlps_TokenKind punctuation_kind(uint8_t value)
{
    switch (value)
    {
    case UINT8_C('='):
        return TLPS_TOKEN_ASSIGN;
    case UINT8_C(':'):
        return TLPS_TOKEN_COLON;
    case UINT8_C('!'):
        return TLPS_TOKEN_BANG;
    case UINT8_C('|'):
        return TLPS_TOKEN_PIPE;
    case UINT8_C('<'):
        return TLPS_TOKEN_LT;
    case UINT8_C('>'):
        return TLPS_TOKEN_GT;
    case UINT8_C(','):
        return TLPS_TOKEN_COMMA;
    case UINT8_C(';'):
        return TLPS_TOKEN_SEMICOLON;
    case UINT8_C('{'):
        return TLPS_TOKEN_LBRACE;
    case UINT8_C('}'):
        return TLPS_TOKEN_RBRACE;
    case UINT8_C('['):
        return TLPS_TOKEN_LBRACK;
    case UINT8_C(']'):
        return TLPS_TOKEN_RBRACK;
    default:
        return TLPS_TOKEN_ERROR;
    }
}

static Tlps_Bool hex_digit(uint8_t value, uint32_t *out_digit)
{
    if (value >= UINT8_C('0') && value <= UINT8_C('9'))
    {
        *out_digit = (uint32_t)(value - UINT8_C('0'));
        return TLPS_TRUE;
    }
    if (value >= UINT8_C('a') && value <= UINT8_C('f'))
    {
        *out_digit = (uint32_t)(value - UINT8_C('a')) + 10u;
        return TLPS_TRUE;
    }
    if (value >= UINT8_C('A') && value <= UINT8_C('F'))
    {
        *out_digit = (uint32_t)(value - UINT8_C('A')) + 10u;
        return TLPS_TRUE;
    }
    return TLPS_FALSE;
}

static size_t scalar_width(uint32_t scalar)
{
    if (scalar <= UINT32_C(0x7f))
    {
        return 1u;
    }
    if (scalar <= UINT32_C(0x7ff))
    {
        return 2u;
    }
    if (scalar <= UINT32_C(0xffff))
    {
        return 3u;
    }
    return 4u;
}

static void scan_numeric_escape(Tlps_Lexer *lexer,
                                size_t escape_start,
                                size_t digit_count,
                                LexerError *error,
                                size_t *out_decoded_bytes)
{
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);
    uint32_t value = 0u;
    size_t index;
    size_t invalid_offset = SIZE_MAX;

    *out_decoded_bytes = 0u;
    if (digit_count > source.length - lexer->offset)
    {
        while (!at_end(lexer))
        {
            lexer_advance(lexer);
        }
        if (error->code == 0)
        {
            set_error_at_current(error,
                                 TLPS_DIAGNOSTIC_TRUNCATED_NUMERIC_ESCAPE,
                                 TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                                 "truncated numeric escape",
                                 escape_start);
            error->start = escape_start;
            error->end = lexer->offset;
        }
        return;
    }
    for (index = 0u; index < digit_count; ++index)
    {
        uint32_t digit = 0u;

        if (invalid_offset == SIZE_MAX)
        {
            if (hex_digit(source.data[lexer->offset], &digit) == TLPS_FALSE)
            {
                invalid_offset = lexer->offset;
            }
            else
            {
                value = (value << 4u) | digit;
            }
        }
        lexer_advance(lexer);
    }
    if (invalid_offset != SIZE_MAX)
    {
        set_error(error,
                  TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE,
                  TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                  "invalid numeric escape",
                  escape_start,
                  lexer->offset);
        return;
    }
    if (value > UINT32_C(0x10ffff) ||
        (value >= UINT32_C(0xd800) && value <= UINT32_C(0xdfff)))
    {
        set_error(error,
                  TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE,
                  TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                  "numeric escape is not a Unicode scalar value",
                  escape_start,
                  lexer->offset);
        return;
    }
    *out_decoded_bytes = scalar_width(value);
}

static Tlps_Status scan_whitespace(Tlps_Lexer *lexer, LexerMark mark)
{
    while (!at_end(lexer))
    {
        uint8_t value = current_byte(lexer);

        if (value != UINT8_C(' ') && value != UINT8_C('\t') &&
            value != UINT8_C('\r') && value != UINT8_C('\n'))
        {
            break;
        }
        lexer_advance(lexer);
    }
    return record_token(lexer,
                        token_from_mark(lexer, mark, TLPS_TOKEN_WHITESPACE),
                        &(LexerError){0});
}

static Tlps_Status scan_line_comment(Tlps_Lexer *lexer, LexerMark mark)
{
    LexerError error = {0};

    lexer_advance(lexer);
    lexer_advance(lexer);
    while (!at_end(lexer) && current_byte(lexer) != UINT8_C('\n'))
    {
        Tlps_ByteView source = Tlps_Source_View(&lexer->source);
        size_t offset = lexer->offset;
        uint32_t scalar;
        size_t width;

        if (current_byte(lexer) == 0u)
        {
            set_error(&error,
                      TLPS_DIAGNOSTIC_NUL,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "NUL character is not allowed in source",
                      offset,
                      offset + 1u);
            lexer_advance(lexer);
            continue;
        }
        if (Tlps_Source_DecodeUtf8(source, offset, &scalar, &width) !=
            TLPS_STATUS_OK)
        {
            set_error(&error,
                      TLPS_DIAGNOSTIC_INVALID_UTF8,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "invalid UTF-8",
                      offset,
                      offset + 1u);
            lexer_advance(lexer);
            continue;
        }
        lexer_advance(lexer);
    }
    return record_token(lexer,
                        token_from_mark(lexer, mark, TLPS_TOKEN_LINE_COMMENT),
                        &error);
}

static Tlps_Status scan_block_comment(Tlps_Lexer *lexer, LexerMark mark)
{
    LexerError error = {0};
    Tlps_Bool closed = TLPS_FALSE;

    lexer_advance(lexer);
    lexer_advance(lexer);
    while (!at_end(lexer))
    {
        Tlps_ByteView source = Tlps_Source_View(&lexer->source);
        size_t offset = lexer->offset;
        uint32_t scalar;
        size_t width;

        if (next_is(lexer, UINT8_C('*')) && following_is(lexer, UINT8_C('/')))
        {
            lexer_advance(lexer);
            lexer_advance(lexer);
            closed = TLPS_TRUE;
            break;
        }
        if (current_byte(lexer) == 0u)
        {
            set_error(&error,
                      TLPS_DIAGNOSTIC_NUL,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "NUL character is not allowed in source",
                      offset,
                      offset + 1u);
            lexer_advance(lexer);
            continue;
        }
        if (Tlps_Source_DecodeUtf8(source, offset, &scalar, &width) !=
            TLPS_STATUS_OK)
        {
            set_error(&error,
                      TLPS_DIAGNOSTIC_INVALID_UTF8,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "invalid UTF-8",
                      offset,
                      offset + 1u);
            lexer_advance(lexer);
            continue;
        }
        lexer_advance(lexer);
    }
    if (closed == TLPS_FALSE && error.code == 0)
    {
        set_error(&error,
                  TLPS_DIAGNOSTIC_UNTERMINATED_COMMENT,
                  TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                  "unterminated block comment",
                  mark.offset,
                  lexer->offset);
    }
    return record_token(lexer,
                        token_from_mark(lexer, mark, TLPS_TOKEN_BLOCK_COMMENT),
                        &error);
}

static Tlps_Status scan_string(Tlps_Lexer *lexer, LexerMark mark)
{
    LexerError error = {0};
    uint64_t decoded_bytes = 0u;
    Tlps_Bool closed = TLPS_FALSE;
    size_t control_error_offset = SIZE_MAX;

    lexer_advance(lexer);
    while (!at_end(lexer))
    {
        Tlps_ByteView source = Tlps_Source_View(&lexer->source);
        size_t offset = lexer->offset;
        uint8_t value = current_byte(lexer);
        uint32_t scalar;
        size_t width;
        size_t added = 0u;

        if (value == 0u)
        {
            set_error(&error,
                      TLPS_DIAGNOSTIC_NUL,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "NUL character is not allowed in source",
                      offset,
                      offset + 1u);
            lexer_advance(lexer);
            continue;
        }
        if (value == UINT8_C('"'))
        {
            lexer_advance(lexer);
            closed = TLPS_TRUE;
            break;
        }
        if (value == UINT8_C('\\'))
        {
            size_t escape_start = lexer->offset;

            lexer_advance(lexer);
            if (at_end(lexer))
            {
                set_error(&error,
                          TLPS_DIAGNOSTIC_TRUNCATED_ESCAPE,
                          TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                          "truncated escape sequence",
                          escape_start,
                          lexer->offset);
                break;
            }
            value = current_byte(lexer);
            switch (value)
            {
            case UINT8_C('"'):
            case UINT8_C('\\'):
            case UINT8_C('/'):
            case UINT8_C('b'):
            case UINT8_C('f'):
            case UINT8_C('n'):
            case UINT8_C('r'):
            case UINT8_C('t'):
                lexer_advance(lexer);
                added = 1u;
                break;
            case UINT8_C('x'):
                lexer_advance(lexer);
                scan_numeric_escape(lexer,
                                    escape_start,
                                    2u,
                                    &error,
                                    &added);
                break;
            case UINT8_C('u'):
                lexer_advance(lexer);
                scan_numeric_escape(lexer,
                                    escape_start,
                                    4u,
                                    &error,
                                    &added);
                break;
            case UINT8_C('U'):
                lexer_advance(lexer);
                scan_numeric_escape(lexer,
                                    escape_start,
                                    8u,
                                    &error,
                                    &added);
                break;
            default:
                lexer_advance(lexer);
                set_error(&error,
                          TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE,
                          TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                          "unknown escape sequence",
                          escape_start,
                          lexer->offset);
                break;
            }
            if (error.code == TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE ||
                error.code == TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE ||
                error.code == TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE)
            {
                error.start = mark.offset;
            }
        }
        else if (value < UINT8_C(0x20))
        {
            lexer_advance(lexer);
            if (error.code == 0)
            {
                control_error_offset = offset;
            }
            set_error(&error,
                      TLPS_DIAGNOSTIC_UNESCAPED_CONTROL,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "unescaped control character in string literal",
                      mark.offset,
                      lexer->offset);
        }
        else if (value < UINT8_C(0x80))
        {
            lexer_advance(lexer);
            added = 1u;
        }
        else if (Tlps_Source_DecodeUtf8(source, offset, &scalar, &width) !=
                 TLPS_STATUS_OK)
        {
            lexer_advance(lexer);
            set_error(&error,
                      TLPS_DIAGNOSTIC_INVALID_STRING_UTF8,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "invalid UTF-8 in string literal",
                      offset,
                      lexer->offset);
        }
        else
        {
            lexer_advance(lexer);
            added = width;
        }
        if (UINT64_MAX - decoded_bytes < (uint64_t)added)
        {
            decoded_bytes = UINT64_MAX;
        }
        else
        {
            decoded_bytes += (uint64_t)added;
        }
    }
    if (closed == TLPS_FALSE &&
        (error.code == 0 ||
         (error.code == TLPS_DIAGNOSTIC_UNESCAPED_CONTROL &&
          terminal_newline_offset(lexer, control_error_offset) == TLPS_TRUE)))
    {
        error.code = TLPS_DIAGNOSTIC_UNTERMINATED_STRING;
        error.phase = TLPS_DIAGNOSTIC_PHASE_LEXICAL;
        error.message = static_text("unterminated string literal");
        error.start = mark.offset;
        error.end = lexer->offset;
    }
    if (error.code == 0 && decoded_bytes > lexer->stream.limits.max_string_bytes)
    {
        set_error(&error,
                  TLPS_DIAGNOSTIC_LIMIT,
                  TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                  "string byte limit exceeded",
                  mark.offset,
                  lexer->offset);
    }
    return record_token(lexer,
                        token_from_mark(lexer, mark, TLPS_TOKEN_STRING),
                        &error);
}

static Tlps_Status scan_identifier(Tlps_Lexer *lexer, LexerMark mark)
{
    Tlps_Token token;
    LexerError error = {0};

    lexer_advance(lexer);
    while (!at_end(lexer) && identifier_continue(current_byte(lexer)) == TLPS_TRUE)
    {
        lexer_advance(lexer);
    }
    token = token_from_mark(lexer, mark, TLPS_TOKEN_IDENTIFIER);
    token.kind = identifier_kind(token.lexeme);
    if (token.kind == TLPS_TOKEN_IDENTIFIER &&
        (uintmax_t)token.lexeme.length >
            (uintmax_t)lexer->stream.limits.max_identifier_bytes)
    {
        set_error(&error,
                  TLPS_DIAGNOSTIC_LIMIT,
                  TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                  "identifier byte limit exceeded",
                  mark.offset,
                  lexer->offset);
    }
    return record_token(lexer, token, &error);
}

static Tlps_Status scan_number(Tlps_Lexer *lexer, LexerMark mark)
{
    Tlps_Token token;
    LexerError error = {0};
    Tlps_Status status;
    size_t digit_count = 0u;

    if (current_byte(lexer) == UINT8_C('-'))
    {
        lexer_advance(lexer);
    }
    while (!at_end(lexer) && number_boundary(current_byte(lexer)) == TLPS_FALSE)
    {
        lexer_advance(lexer);
    }
    token = token_from_mark(lexer, mark, TLPS_TOKEN_NUMBER);
    status = Tlps_Number_ValidateLexeme(token.lexeme,
                                        &lexer->stream.limits,
                                        &digit_count);
    (void)digit_count;
    /* Digit and exponent budgets are enforced during resolution so the
     * diagnostic can carry the value path. Lexical syntax still fails here. */
    if (status == TLPS_STATUS_INVALID_INPUT)
    {
        set_error(&error,
                  TLPS_DIAGNOSTIC_INVALID_NUMBER,
                  TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                  "invalid number",
                  mark.offset,
                  lexer->offset);
    }
    else if (status != TLPS_STATUS_OK && status != TLPS_STATUS_LIMIT_EXCEEDED)
    {
        return status;
    }
    return record_token(lexer, token, &error);
}

static Tlps_Status scan_non_ascii(Tlps_Lexer *lexer, LexerMark mark)
{
    LexerError error = {0};
    Tlps_ByteView source = Tlps_Source_View(&lexer->source);
    uint32_t scalar;
    size_t width;
    Tlps_Token token;

    if (Tlps_Source_DecodeUtf8(source,
                               lexer->offset,
                               &scalar,
                               &width) != TLPS_STATUS_OK)
    {
        lexer_advance(lexer);
        set_error(&error,
                  TLPS_DIAGNOSTIC_INVALID_UTF8,
                  TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                  "invalid UTF-8",
                  mark.offset,
                  lexer->offset);
    }
    else
    {
        lexer_advance(lexer);
        set_error(&error,
                  TLPS_DIAGNOSTIC_NON_ASCII_IDENTIFIER,
                  TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                  "non-ASCII identifier character",
                  mark.offset,
                  lexer->offset);
    }
    token = token_from_mark(lexer, mark, TLPS_TOKEN_ERROR);
    return record_token(lexer, token, &error);
}

static Tlps_Status scan_single_error(Tlps_Lexer *lexer,
                                     LexerMark mark,
                                     Tlps_DiagnosticCode code,
                                     const char *message)
{
    LexerError error = {0};

    lexer_advance(lexer);
    set_error(&error,
              code,
              code == TLPS_DIAGNOSTIC_SYNTAX ? TLPS_DIAGNOSTIC_PHASE_SYNTAX
                                             : TLPS_DIAGNOSTIC_PHASE_LEXICAL,
              message,
              mark.offset,
              lexer->offset);
    return record_token(lexer,
                        token_from_mark(lexer, mark, TLPS_TOKEN_ERROR),
                        &error);
}

static Tlps_Status scan_next(Tlps_Lexer *lexer)
{
    LexerMark mark;
    uint8_t value;

    if (at_end(lexer))
    {
        Tlps_Token token;

        memset(&token, 0, sizeof(token));
        token.kind = TLPS_TOKEN_EOF;
        token.span.start = lexer->position;
        token.span.end = lexer->position;
        token.lexeme.data = NULL;
        token.lexeme.length = 0u;
        token.text = token.lexeme;
        return Tlps_TokenStream_Record(&lexer->stream, token);
    }
    mark = lexer_mark(lexer);
    if (mark.offset == 0u && following_is(lexer, UINT8_C(0xbb)) &&
        Tlps_Source_View(&lexer->source).length >= 3u &&
        Tlps_Source_View(&lexer->source).data[2u] == UINT8_C(0xbf) &&
        current_byte(lexer) == UINT8_C(0xef))
    {
        lexer_advance(lexer);
        {
            LexerError error = {0};

            set_error(&error,
                      TLPS_DIAGNOSTIC_BOM,
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      "UTF-8 byte order mark is not allowed",
                      mark.offset,
                      lexer->offset);
            return record_token(lexer,
                                token_from_mark(lexer, mark, TLPS_TOKEN_ERROR),
                                &error);
        }
    }
    value = current_byte(lexer);
    if (value == UINT8_C(' ') || value == UINT8_C('\t') ||
        value == UINT8_C('\n') || value == UINT8_C('\r'))
    {
        return scan_whitespace(lexer, mark);
    }
    if (value == UINT8_C('/') && following_is(lexer, UINT8_C('/')))
    {
        return scan_line_comment(lexer, mark);
    }
    if (value == UINT8_C('/') && following_is(lexer, UINT8_C('*')))
    {
        return scan_block_comment(lexer, mark);
    }
    if (value == UINT8_C('"'))
    {
        return scan_string(lexer, mark);
    }
    if (value == UINT8_C('-'))
    {
        Tlps_ByteView source = Tlps_Source_View(&lexer->source);

        if (lexer->offset + 1u < source.length &&
            ascii_digit(source.data[lexer->offset + 1u]) == TLPS_TRUE)
        {
            return scan_number(lexer, mark);
        }
        return scan_single_error(lexer,
                                 mark,
                                 TLPS_DIAGNOSTIC_SYNTAX,
                                 "illegal character");
    }
    if ((value == UINT8_C('+') || value == UINT8_C('.')) &&
        lexer->offset + 1u < Tlps_Source_View(&lexer->source).length &&
        ascii_digit(Tlps_Source_View(&lexer->source).data[lexer->offset + 1u]) ==
            TLPS_TRUE)
    {
        return scan_number(lexer, mark);
    }
    if (ascii_digit(value) == TLPS_TRUE)
    {
        return scan_number(lexer, mark);
    }
    if (identifier_start(value) == TLPS_TRUE)
    {
        return scan_identifier(lexer, mark);
    }
    if (value == 0u)
    {
        return scan_single_error(lexer,
                                 mark,
                                 TLPS_DIAGNOSTIC_NUL,
                                 "NUL character is not allowed in source");
    }
    if (value >= UINT8_C(0x80))
    {
        return scan_non_ascii(lexer, mark);
    }
    if (punctuation_kind(value) != TLPS_TOKEN_ERROR)
    {
        Tlps_Token token;

        lexer_advance(lexer);
        token = token_from_mark(lexer, mark, punctuation_kind(value));
        return record_token(lexer, token, &(LexerError){0});
    }
    return scan_single_error(lexer,
                             mark,
                             TLPS_DIAGNOSTIC_SYNTAX,
                             "illegal character");
}

static Tlps_Status input_limit_diagnostic(Tlps_TokenStream *stream)
{
    Tlps_SourceSpan span = {{0u, 1u, 1u}, {0u, 1u, 1u}};

    return tlps_diagnostic_add(stream->diagnostics,
                               TLPS_DIAGNOSTIC_INPUT_LIMIT,
                               TLPS_DIAGNOSTIC_ERROR,
                               TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                               span,
                               static_text("input exceeds configured limit"),
                               (Tlps_TextView){NULL, 0u},
                               static_text("limits"),
                               NULL);
}

Tlps_Status Tlps_Lexer_Init(Tlps_Lexer *lexer,
                            const Tlps_Allocator *allocator,
                            const Tlps_Limits *limits,
                            Tlps_ByteView input)
{
    Tlps_Limits normalized;
    Tlps_Status status;

    if (lexer == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(lexer, 0, sizeof(*lexer));
    if (input.length != 0u && input.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = tlps_limits_normalize(limits, &normalized);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = Tlps_TokenStream_Init(&lexer->stream,
                                   allocator,
                                   &normalized,
                                   (Tlps_ByteView){NULL, 0u});
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    lexer->initialized = TLPS_TRUE;
    lexer->position.byte_offset = 0u;
    lexer->position.line = 1u;
    lexer->position.column = 1u;
    if ((uintmax_t)input.length > (uintmax_t)normalized.max_input_bytes)
    {
        status = input_limit_diagnostic(&lexer->stream);
        if (status != TLPS_STATUS_OK)
        {
            Tlps_Lexer_Destroy(lexer);
            return status;
        }
        lexer->complete = TLPS_TRUE;
        return TLPS_STATUS_LIMIT_EXCEEDED;
    }
    status = Tlps_Source_Init(&lexer->source,
                              &lexer->stream.allocator,
                              &normalized,
                              input);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_Lexer_Destroy(lexer);
        return status;
    }
    lexer->stream.source = Tlps_Source_View(&lexer->source);
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_Lexer_Scan(Tlps_Lexer *lexer)
{
    Tlps_Status status;

    if (lexer == NULL || lexer->initialized == TLPS_FALSE)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (lexer->complete == TLPS_TRUE)
    {
        return TLPS_STATUS_OK;
    }
    for (;;)
    {
        status = scan_next(lexer);
        if (status != TLPS_STATUS_OK)
        {
            lexer->complete = TLPS_TRUE;
            return status;
        }
        if (lexer->stream.count != 0u &&
            lexer->stream.items[lexer->stream.count - 1u].kind == TLPS_TOKEN_EOF)
        {
            lexer->complete = TLPS_TRUE;
            return TLPS_STATUS_OK;
        }
    }
}

void Tlps_Lexer_Destroy(Tlps_Lexer *lexer)
{
    if (lexer == NULL)
    {
        return;
    }
    Tlps_Source_Destroy(&lexer->source);
    Tlps_TokenStream_Destroy(&lexer->stream);
    memset(lexer, 0, sizeof(*lexer));
}

const Tlps_Source *Tlps_Lexer_Source(const Tlps_Lexer *lexer)
{
    if (lexer == NULL || lexer->initialized == TLPS_FALSE)
    {
        return NULL;
    }
    return &lexer->source;
}

const Tlps_TokenStream *Tlps_Lexer_Tokens(const Tlps_Lexer *lexer)
{
    if (lexer == NULL || lexer->initialized == TLPS_FALSE)
    {
        return NULL;
    }
    return &lexer->stream;
}

Tlps_Status Tlps_Lexer_Diagnostics(const Tlps_Lexer *lexer,
                                   Tlps_DiagnosticList **out_diagnostics)
{
    if (out_diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (lexer == NULL)
    {
        *out_diagnostics = NULL;
        return TLPS_STATUS_INVALID_HANDLE;
    }
    return Tlps_TokenStream_Diagnostics(&lexer->stream, out_diagnostics);
}

Tlps_SourcePosition Tlps_Lexer_Position(const Tlps_Lexer *lexer)
{
    Tlps_SourcePosition position = {0u, 1u, 1u};

    if (lexer != NULL)
    {
        position = lexer->position;
    }
    return position;
}
