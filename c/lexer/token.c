#include "internal.h"
#include "lexer/token.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_TextView text_view(const char *text)
{
    Tlps_TextView view;

    view.data = text;
    view.length = text == NULL ? 0u : strlen(text);
    return view;
}

static Tlps_Status ensure_capacity(Tlps_TokenStream *stream)
{
    size_t new_capacity;
    size_t old_size;
    size_t new_size;
    Tlps_Token *items;

    if (stream->count < stream->capacity)
    {
        return TLPS_STATUS_OK;
    }
    if (stream->capacity == 0u)
    {
        new_capacity = 16u;
        if ((uintmax_t)new_capacity > (uintmax_t)stream->limits.max_tokens)
        {
            new_capacity = (size_t)stream->limits.max_tokens;
        }
    }
    else if (stream->capacity > SIZE_MAX / 2u)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    else
    {
        new_capacity = stream->capacity * 2u;
        if ((uintmax_t)new_capacity > (uintmax_t)stream->limits.max_tokens)
        {
            new_capacity = (size_t)stream->limits.max_tokens;
        }
    }
    if (tlps_size_mul(stream->capacity, sizeof(*stream->items), &old_size) !=
            TLPS_STATUS_OK ||
        tlps_size_mul(new_capacity, sizeof(*stream->items), &new_size) !=
            TLPS_STATUS_OK)
    {
        return TLPS_STATUS_OVERFLOW;
    }
    items = (Tlps_Token *)tlps_realloc_raw(&stream->allocator,
                                           stream->items,
                                           old_size,
                                           new_size,
                                           tlps_default_alignment());
    if (items == NULL)
    {
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(items + stream->capacity,
           0,
           (new_capacity - stream->capacity) * sizeof(*items));
    stream->items = items;
    stream->capacity = new_capacity;
    return TLPS_STATUS_OK;
}

static Tlps_Status append_limit_diagnostic(Tlps_TokenStream *stream,
                                           Tlps_SourceSpan span)
{
    static const char message[] = "token limit exceeded";
    static const char origin[] = "lexer";

    return tlps_diagnostic_add(stream->diagnostics,
                               TLPS_DIAGNOSTIC_TOKEN_LIMIT,
                               TLPS_DIAGNOSTIC_ERROR,
                               TLPS_DIAGNOSTIC_PHASE_SYNTAX,
                               span,
                               (Tlps_TextView){message, sizeof(message) - 1u},
                               (Tlps_TextView){NULL, 0u},
                               (Tlps_TextView){origin, sizeof(origin) - 1u},
                               NULL);
}

const char *Tlps_TokenKind_Name(Tlps_TokenKind kind)
{
    switch (kind)
    {
    case TLPS_TOKEN_EOF:
        return "EOF";
    case TLPS_TOKEN_ERROR:
        return "ERROR";
    case TLPS_TOKEN_WHITESPACE:
        return "WHITESPACE";
    case TLPS_TOKEN_LINE_COMMENT:
        return "LINE_COMMENT";
    case TLPS_TOKEN_BLOCK_COMMENT:
        return "BLOCK_COMMENT";
    case TLPS_TOKEN_IDENTIFIER:
        return "IDENTIFIER";
    case TLPS_TOKEN_STRING:
        return "STRING";
    case TLPS_TOKEN_NUMBER:
        return "NUMBER";
    case TLPS_TOKEN_BOOLEAN:
        return "BOOLEAN";
    case TLPS_TOKEN_NULL:
        return "NULL";
    case TLPS_TOKEN_CONST:
        return "CONST";
    case TLPS_TOKEN_STRUCT:
        return "STRUCT";
    case TLPS_TOKEN_TYPE:
        return "TYPE";
    case TLPS_TOKEN_ENUM:
        return "ENUM";
    case TLPS_TOKEN_DEFAULT:
        return "DEFAULT";
    case TLPS_TOKEN_ASSIGN:
        return "=";
    case TLPS_TOKEN_COLON:
        return ":";
    case TLPS_TOKEN_BANG:
        return "!";
    case TLPS_TOKEN_PIPE:
        return "|";
    case TLPS_TOKEN_LT:
        return "<";
    case TLPS_TOKEN_GT:
        return ">";
    case TLPS_TOKEN_COMMA:
        return ",";
    case TLPS_TOKEN_SEMICOLON:
        return ";";
    case TLPS_TOKEN_LBRACE:
        return "{";
    case TLPS_TOKEN_RBRACE:
        return "}";
    case TLPS_TOKEN_LBRACK:
        return "[";
    case TLPS_TOKEN_RBRACK:
        return "]";
    default:
        return "UNKNOWN";
    }
}

Tlps_Bool Tlps_TokenKind_IsTrivia(Tlps_TokenKind kind)
{
    return kind == TLPS_TOKEN_WHITESPACE || kind == TLPS_TOKEN_LINE_COMMENT ||
                   kind == TLPS_TOKEN_BLOCK_COMMENT
               ? TLPS_TRUE
               : TLPS_FALSE;
}

Tlps_Bool Tlps_Token_HasDiagnostic(const Tlps_Token *token)
{
    return token != NULL && token->diagnostic_code != 0
               ? TLPS_TRUE
               : TLPS_FALSE;
}

Tlps_Status Tlps_TokenStream_Init(Tlps_TokenStream *stream,
                                  const Tlps_Allocator *allocator,
                                  const Tlps_Limits *limits,
                                  Tlps_ByteView source)
{
    Tlps_Status status;

    if (stream == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(stream, 0, sizeof(*stream));
    if (source.length != 0u && source.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    status = tlps_allocator_copy(allocator, &stream->allocator);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    status = tlps_limits_normalize(limits, &stream->limits);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    stream->source = source;
    status = tlps_diagnostic_list_create(&stream->allocator,
                                         &stream->limits,
                                         &stream->diagnostics);
    if (status != TLPS_STATUS_OK)
    {
        memset(stream, 0, sizeof(*stream));
        return status;
    }
    return TLPS_STATUS_OK;
}

void Tlps_TokenStream_Destroy(Tlps_TokenStream *stream)
{
    if (stream == NULL)
    {
        return;
    }
    if (stream->items != NULL)
    {
        tlps_dealloc_raw(&stream->allocator,
                         stream->items,
                         stream->capacity * sizeof(*stream->items),
                         tlps_default_alignment());
    }
    if (stream->diagnostics != NULL)
    {
        (void)Tlps_DiagnosticList_Release(stream->diagnostics);
    }
    memset(stream, 0, sizeof(*stream));
}

Tlps_Status Tlps_TokenStream_Append(Tlps_TokenStream *stream,
                                    Tlps_Token token)
{
    Tlps_Status status;

    if (stream == NULL || stream->diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if ((uintmax_t)stream->count >= (uintmax_t)stream->limits.max_tokens)
    {
        Tlps_SourceSpan limit_span = token.span;

        limit_span.end = limit_span.start;
        status = append_limit_diagnostic(stream, limit_span);
        return status == TLPS_STATUS_OK ? TLPS_STATUS_LIMIT_EXCEEDED : status;
    }
    status = ensure_capacity(stream);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    token.text = token.lexeme;
    stream->items[stream->count] = token;
    ++stream->count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_TokenStream_Record(Tlps_TokenStream *stream,
                                     Tlps_Token token)
{
    Tlps_Status status;

    status = Tlps_TokenStream_Append(stream, token);
    if (status != TLPS_STATUS_OK)
    {
        return status;
    }
    if (token.diagnostic_code == 0)
    {
        return TLPS_STATUS_OK;
    }
    if (token.diagnostic_message.data == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    return tlps_diagnostic_add(stream->diagnostics,
                               token.diagnostic_code,
                               TLPS_DIAGNOSTIC_ERROR,
                               token.diagnostic_phase,
                               token.diagnostic_span,
                               token.diagnostic_message,
                               (Tlps_TextView){NULL, 0u},
                               text_view("lexer"),
                               NULL);
}

Tlps_Status Tlps_TokenStream_Count(const Tlps_TokenStream *stream,
                                   size_t *out_count)
{
    if (out_count == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_count = 0u;
    if (stream == NULL || stream->diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_count = stream->count;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_TokenStream_At(const Tlps_TokenStream *stream,
                                size_t index,
                                const Tlps_Token **out_token)
{
    if (out_token == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_token = NULL;
    if (stream == NULL || stream->diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    if (index >= stream->count)
    {
        return TLPS_STATUS_NOT_FOUND;
    }
    *out_token = &stream->items[index];
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_TokenStream_Reconstruct(const Tlps_TokenStream *stream,
                                         Tlps_ByteView *out_source)
{
    size_t offset = 0u;
    size_t index;

    if (out_source == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    out_source->data = NULL;
    out_source->length = 0u;
    if (stream == NULL || stream->diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    for (index = 0u; index < stream->count; ++index)
    {
        const Tlps_Token *token = &stream->items[index];
        uint64_t start = token->span.start.byte_offset;
        uint64_t end = token->span.end.byte_offset;

        if (token->kind == TLPS_TOKEN_EOF)
        {
            if (index + 1u != stream->count || start != end ||
                start != (uint64_t)offset ||
                start != (uint64_t)stream->source.length ||
                token->lexeme.length != 0u)
            {
                return TLPS_STATUS_INTERNAL_ERROR;
            }
            continue;
        }
        if (start != (uint64_t)offset || end < start ||
            end - start != (uint64_t)token->lexeme.length ||
            end > (uint64_t)stream->source.length ||
            (token->lexeme.length != 0u &&
             token->lexeme.data !=
                 (const char *)(stream->source.data + offset)))
        {
            return TLPS_STATUS_INTERNAL_ERROR;
        }
        offset = (size_t)end;
    }
    *out_source = stream->source;
    return TLPS_STATUS_OK;
}

Tlps_Status Tlps_TokenStream_Diagnostics(
    const Tlps_TokenStream *stream,
    Tlps_DiagnosticList **out_diagnostics)
{
    if (out_diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    *out_diagnostics = NULL;
    if (stream == NULL || stream->diagnostics == NULL)
    {
        return TLPS_STATUS_INVALID_HANDLE;
    }
    *out_diagnostics = stream->diagnostics;
    return TLPS_STATUS_OK;
}
