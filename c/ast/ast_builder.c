#include "ast/ast_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static Tlps_TextView text(const char *value)
{
    Tlps_TextView result;

    result.data = value;
    result.length = value == NULL ? 0u : strlen(value);
    return result;
}

static const Tlps_CstNode *first_child_kind(const Tlps_CstNode *node,
                                            Tlps_CstNodeKind kind)
{
    if (node == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        if (node->children[index] != NULL && node->children[index]->kind == kind)
        {
            return node->children[index];
        }
    }
    return NULL;
}

static const Tlps_CstNode *first_value_child(const Tlps_CstNode *node)
{
    if (node == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        Tlps_CstNodeKind kind = node->children[index] == NULL
                                    ? TLPS_CST_ERROR
                                    : node->children[index]->kind;
        if (kind >= TLPS_CST_VALUE_NULL && kind <= TLPS_CST_VALUE_STRUCT)
        {
            return node->children[index];
        }
    }
    return NULL;
}

static const Tlps_CstNode *first_missing(const Tlps_CstNode *node)
{
    return first_child_kind(node, TLPS_CST_MISSING);
}

static const Tlps_CstNode *first_token(const Tlps_CstNode *node)
{
    if (node == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        const Tlps_CstNode *child = node->children[index];
        if (child != NULL &&
            (child->kind == TLPS_CST_TOKEN || child->kind == TLPS_CST_ERROR) &&
            child->token.kind != TLPS_TOKEN_EOF)
        {
            return child;
        }
    }
    return NULL;
}

static const Tlps_CstNode *first_identifier(const Tlps_CstNode *node)
{
    if (node == NULL)
    {
        return NULL;
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        const Tlps_CstNode *child = node->children[index];
        if (child != NULL && child->token.kind == TLPS_TOKEN_IDENTIFIER &&
            (child->kind == TLPS_CST_TOKEN || child->kind == TLPS_CST_ERROR))
        {
            return child;
        }
    }
    return NULL;
}

static void mark_nested_errors(Tlps_AstBuilder *builder,
                               const Tlps_CstNode *node,
                               Tlps_TextView *error)
{
    if (node == NULL || tlps_ast_walk_enter(builder) == TLPS_FALSE)
    {
        return;
    }
    if (node->kind == TLPS_CST_ERROR || node->kind == TLPS_CST_MISSING ||
        node->error.data != NULL)
    {
        tlps_ast_mark_error(builder);
        if (error != NULL && error->data == NULL && node->error.data != NULL)
        {
            *error = node->error;
        }
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        mark_nested_errors(builder, node->children[index], error);
    }
    tlps_ast_walk_leave(builder);
}

static Tlps_DiagnosticCode string_error_code(Tlps_TextView error)
{
    if (error.data == NULL)
    {
        return TLPS_DIAGNOSTIC_SYNTAX;
    }
    if (strstr(error.data, "unknown escape") != NULL)
    {
        return TLPS_DIAGNOSTIC_UNKNOWN_ESCAPE;
    }
    if (strstr(error.data, "truncated numeric") != NULL)
    {
        return TLPS_DIAGNOSTIC_TRUNCATED_NUMERIC_ESCAPE;
    }
    if (strstr(error.data, "invalid numeric") != NULL)
    {
        return TLPS_DIAGNOSTIC_INVALID_NUMERIC_ESCAPE;
    }
    if (strstr(error.data, "scalar") != NULL)
    {
        return TLPS_DIAGNOSTIC_NON_SCALAR_ESCAPE;
    }
    if (strstr(error.data, "control") != NULL)
    {
        return TLPS_DIAGNOSTIC_UNESCAPED_CONTROL;
    }
    if (strstr(error.data, "UTF-8") != NULL)
    {
        return TLPS_DIAGNOSTIC_INVALID_STRING_UTF8;
    }
    if (strstr(error.data, "unterminated") != NULL)
    {
        return TLPS_DIAGNOSTIC_UNTERMINATED_STRING;
    }
    return TLPS_DIAGNOSTIC_SYNTAX;
}

static Tlps_Bool hex_digit(uint8_t value, uint32_t *out_digit)
{
    if (value >= (uint8_t)'0' && value <= (uint8_t)'9')
    {
        *out_digit = (uint32_t)(value - (uint8_t)'0');
        return TLPS_TRUE;
    }
    if (value >= (uint8_t)'a' && value <= (uint8_t)'f')
    {
        *out_digit = (uint32_t)(value - (uint8_t)'a') + 10u;
        return TLPS_TRUE;
    }
    if (value >= (uint8_t)'A' && value <= (uint8_t)'F')
    {
        *out_digit = (uint32_t)(value - (uint8_t)'A') + 10u;
        return TLPS_TRUE;
    }
    return TLPS_FALSE;
}

static size_t append_scalar(char *destination, size_t offset, uint32_t scalar)
{
    if (scalar <= 0x7fu)
    {
        destination[offset++] = (char)scalar;
    }
    else if (scalar <= 0x7ffu)
    {
        destination[offset++] = (char)(0xc0u | (scalar >> 6u));
        destination[offset++] = (char)(0x80u | (scalar & 0x3fu));
    }
    else if (scalar <= 0xffffu)
    {
        destination[offset++] = (char)(0xe0u | (scalar >> 12u));
        destination[offset++] = (char)(0x80u | ((scalar >> 6u) & 0x3fu));
        destination[offset++] = (char)(0x80u | (scalar & 0x3fu));
    }
    else
    {
        destination[offset++] = (char)(0xf0u | (scalar >> 18u));
        destination[offset++] = (char)(0x80u | ((scalar >> 12u) & 0x3fu));
        destination[offset++] = (char)(0x80u | ((scalar >> 6u) & 0x3fu));
        destination[offset++] = (char)(0x80u | (scalar & 0x3fu));
    }
    return offset;
}

static Tlps_TextView cook_string(Tlps_AstBuilder *builder,
                                 const Tlps_CstNode *token_node,
                                 Tlps_TextView *out_error,
                                 Tlps_SourceSpan *out_error_span)
{
    Tlps_TextView raw;
    Tlps_TextView result = {NULL, 0u};
    Tlps_ByteView bytes;
    char *destination;
    size_t end;
    size_t index;
    size_t output = 0u;
    Tlps_Bool terminated = TLPS_FALSE;

    *out_error = (Tlps_TextView){NULL, 0u};
    memset(out_error_span, 0, sizeof(*out_error_span));
    if (token_node == NULL)
    {
        *out_error = text("missing string literal");
        return result;
    }
    raw = token_node->token.lexeme;
    bytes.data = (const uint8_t *)raw.data;
    bytes.length = raw.length;
    if (raw.length == 0u || raw.data == NULL || raw.data[0] != '"')
    {
        *out_error = text("string lexeme missing opening quote");
        *out_error_span = token_node->span;
        return result;
    }
    end = raw.length;
    if (raw.length >= 2u && raw.data[raw.length - 1u] == '"')
    {
        size_t slash_count = 0u;
        size_t cursor = raw.length - 1u;
        while (cursor > 0u && raw.data[cursor - 1u] == '\\')
        {
            ++slash_count;
            --cursor;
        }
        if ((slash_count & 1u) == 0u)
        {
            terminated = TLPS_TRUE;
            --end;
        }
    }
    destination = (char *)tlps_ast_alloc(builder, raw.length + 1u);
    if (destination == NULL)
    {
        return result;
    }
    for (index = 1u; index < end; ++index)
    {
        uint8_t value = (uint8_t)raw.data[index];
        uint32_t scalar;
        size_t width;

        if (value != (uint8_t)'\\')
        {
            if (value < 0x20u)
            {
                *out_error = text("unescaped control character in string literal");
                out_error_span->start = token_node->span.start;
                out_error_span->start.byte_offset += index;
                out_error_span->end = out_error_span->start;
                ++out_error_span->end.byte_offset;
                return (Tlps_TextView){destination, output};
            }
            if (Tlps_Source_DecodeUtf8(bytes, index, &scalar, &width) !=
                TLPS_STATUS_OK)
            {
                *out_error = text("invalid UTF-8 in string literal");
                out_error_span->start = token_node->span.start;
                out_error_span->start.byte_offset += index;
                out_error_span->end = out_error_span->start;
                ++out_error_span->end.byte_offset;
                return (Tlps_TextView){destination, output};
            }
            memcpy(destination + output, raw.data + index, width);
            output += width;
            index += width - 1u;
            continue;
        }
        ++index;
        if (index >= end)
        {
            *out_error = text("truncated escape sequence");
            out_error_span->start = token_node->span.start;
            out_error_span->start.byte_offset += index - 1u;
            out_error_span->end = token_node->span.end;
            return (Tlps_TextView){destination, output};
        }
        switch (raw.data[index])
        {
        case '"':
            destination[output++] = '"';
            break;
        case '\\':
            destination[output++] = '\\';
            break;
        case '/':
            destination[output++] = '/';
            break;
        case 'b':
            destination[output++] = '\b';
            break;
        case 'f':
            destination[output++] = '\f';
            break;
        case 'n':
            destination[output++] = '\n';
            break;
        case 'r':
            destination[output++] = '\r';
            break;
        case 't':
            destination[output++] = '\t';
            break;
        case 'x':
        case 'u':
        case 'U':
        {
            size_t digits = raw.data[index] == 'x'
                                ? 2u
                                : (raw.data[index] == 'u' ? 4u : 8u);
            uint32_t scalar_value = 0u;
            size_t digit;

            if (digits > end - index - 1u)
            {
                *out_error = text("truncated numeric escape");
                out_error_span->start = token_node->span.start;
                out_error_span->start.byte_offset += index - 1u;
                out_error_span->end = token_node->span.end;
                return (Tlps_TextView){destination, output};
            }
            for (digit = 0u; digit < digits; ++digit)
            {
                uint32_t value_digit;
                uint8_t character = (uint8_t)raw.data[index + 1u + digit];
                if (hex_digit(character, &value_digit) == TLPS_FALSE)
                {
                    *out_error = text("invalid numeric escape");
                    out_error_span->start = token_node->span.start;
                    out_error_span->start.byte_offset += index + 1u + digit;
                    out_error_span->end = out_error_span->start;
                    ++out_error_span->end.byte_offset;
                    return (Tlps_TextView){destination, output};
                }
                scalar_value = (scalar_value << 4u) | value_digit;
            }
            if (scalar_value > 0x10ffffu ||
                (scalar_value >= 0xd800u && scalar_value <= 0xdfffu))
            {
                *out_error = text("numeric escape is not a Unicode scalar value");
                out_error_span->start = token_node->span.start;
                out_error_span->start.byte_offset += index - 1u;
                out_error_span->end = token_node->span.end;
                return (Tlps_TextView){destination, output};
            }
            output = append_scalar(destination, output, scalar_value);
            index += digits;
            break;
        }
        default:
            *out_error = text("unknown escape sequence");
            out_error_span->start = token_node->span.start;
            out_error_span->start.byte_offset += index - 1u;
            out_error_span->end = out_error_span->start;
            ++out_error_span->end.byte_offset;
            return (Tlps_TextView){destination, output};
        }
    }
    if (terminated == TLPS_FALSE)
    {
        *out_error = text("unterminated string literal");
        *out_error_span = token_node->span;
    }
    result.data = destination;
    result.length = output;
    destination[output] = '\0';
    return result;
}

static Tlps_AstTypeExpr *build_type_primary(Tlps_AstBuilder *builder,
                                            const Tlps_CstNode *node)
{
    Tlps_AstTypeExpr *result;
    const Tlps_CstNode *child;

    if (node == NULL)
    {
        return NULL;
    }
    result = (Tlps_AstTypeExpr *)tlps_ast_alloc(builder, sizeof(*result));
    if (result == NULL) return NULL;
    result->span = node->span;
    child = first_child_kind(node, TLPS_CST_TYPE_NAME);
    if (child != NULL)
    {
        const Tlps_CstNode *token = first_token(child);

        result->kind = TLPS_AST_TYPE_NAME;
        /* The identifier or null token is a child leaf. The type-name
           container does not store that lexeme. */
        if (token != NULL &&
            (token->token.kind == TLPS_TOKEN_IDENTIFIER ||
             token->token.kind == TLPS_TOKEN_NULL))
        {
            result->name = token->token.lexeme;
            result->name_span = token->span;
        }
        else
        {
            result->kind = TLPS_AST_TYPE_ERROR;
            result->error = text("missing type name");
            tlps_ast_mark_error(builder);
        }
        if (child->error.data != NULL && result->error.data == NULL)
        {
            result->error = child->error;
        }
        mark_nested_errors(builder, child, &result->error);
        return result;
    }
    child = first_child_kind(node, TLPS_CST_TYPE_CONSTRUCTOR);
    if (child != NULL)
    {
        result->kind = TLPS_AST_TYPE_CONSTRUCTOR;
        const Tlps_CstNode *name = first_token(child);
        if (name != NULL)
        {
            result->name = name->token.lexeme;
            result->name_span = name->span;
        }
        for (size_t index = 0u; index < child->child_count; ++index)
        {
            const Tlps_CstNode *argument = child->children[index];
            if (argument != NULL && argument->kind == TLPS_CST_TYPE_EXPR)
            {
                Tlps_AstTypeExpr *value = tlps_ast_build_type(builder, argument);
                if (value != NULL)
                {
                    (void)tlps_ast_append_pointer(
                        builder,
                        (void ***)&result->args,
                        &result->arg_count,
                        &result->arg_capacity,
                        value);
                }
            }
        }
        mark_nested_errors(builder, child, &result->error);
        return result;
    }
    result->kind = TLPS_AST_TYPE_ERROR;
    result->error = text("missing type primary");
    mark_nested_errors(builder, node, &result->error);
    tlps_ast_mark_error(builder);
    return result;
}

static Tlps_AstTypeExpr *build_type_impl(Tlps_AstBuilder *builder,
                                         const Tlps_CstNode *node)
{
    Tlps_AstTypeExpr *result;
    size_t primary_count = 0u;

    if (node == NULL)
    {
        tlps_ast_mark_error(builder);
        return NULL;
    }
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        if (node->children[index] != NULL &&
            node->children[index]->kind == TLPS_CST_TYPE_PRIMARY)
        {
            ++primary_count;
        }
    }
    if (primary_count <= 1u)
    {
        for (size_t index = 0u; index < node->child_count; ++index)
        {
            if (node->children[index] != NULL &&
                node->children[index]->kind == TLPS_CST_TYPE_PRIMARY)
            {
                return build_type_primary(builder, node->children[index]);
            }
        }
        result = (Tlps_AstTypeExpr *)tlps_ast_alloc(builder, sizeof(*result));
        if (result != NULL)
        {
            result->kind = TLPS_AST_TYPE_ERROR;
            result->span = node->span;
            result->error = text("missing type expression");
            mark_nested_errors(builder, node, &result->error);
        }
        tlps_ast_mark_error(builder);
        return result;
    }
    result = (Tlps_AstTypeExpr *)tlps_ast_alloc(builder, sizeof(*result));
    if (result == NULL) return NULL;
    result->kind = TLPS_AST_TYPE_UNION;
    result->span = node->span;
    for (size_t index = 0u; index < node->child_count; ++index)
    {
        const Tlps_CstNode *child = node->children[index];
        if (child != NULL && child->kind == TLPS_CST_TYPE_PRIMARY)
        {
            Tlps_AstTypeExpr *branch = build_type_primary(builder, child);
            if (branch != NULL)
            {
                (void)tlps_ast_append_pointer(builder,
                                              (void ***)&result->branches,
                                              &result->branch_count,
                                              &result->branch_capacity,
                                              branch);
            }
        }
        else if (child != NULL &&
                 (child->kind == TLPS_CST_ERROR || child->kind == TLPS_CST_MISSING))
        {
            mark_nested_errors(builder, child, &result->error);
        }
    }
    return result;
}

Tlps_AstTypeExpr *tlps_ast_build_type(Tlps_AstBuilder *builder,
                                      const Tlps_CstNode *node)
{
    Tlps_AstTypeExpr *result;

    if (node == NULL)
    {
        tlps_ast_mark_error(builder);
        return NULL;
    }
    if (tlps_ast_enter_type(builder, node) == TLPS_FALSE)
    {
        return NULL;
    }
    result = build_type_impl(builder, node);
    tlps_ast_leave_type(builder);
    return result;
}

static Tlps_AstValue *missing_value(Tlps_AstBuilder *builder,
                                    const Tlps_CstNode *node)
{
    Tlps_AstValue *result = (Tlps_AstValue *)tlps_ast_alloc(builder, sizeof(*result));

    if (result == NULL) return NULL;
    result->kind = TLPS_AST_VALUE_ERROR;
    result->span = node == NULL ? (Tlps_SourceSpan){{0u, 1u, 1u}, {0u, 1u, 1u}}
                                : node->span;
    result->error = node != NULL && node->error.data != NULL
                        ? node->error
                        : text("missing value");
    tlps_ast_mark_error(builder);
    return result;
}

static Tlps_AstValue *build_string_value(Tlps_AstBuilder *builder,
                                         const Tlps_CstNode *node)
{
    Tlps_AstValue *result = (Tlps_AstValue *)tlps_ast_alloc(builder, sizeof(*result));
    const Tlps_CstNode *token;
    Tlps_TextView error;
    Tlps_SourceSpan error_span;

    if (result == NULL) return NULL;
    result->kind = TLPS_AST_VALUE_STRING;
    result->span = node->span;
    token = first_token(node);
    if (token == NULL)
    {
        result->error = text("missing string literal");
        tlps_ast_mark_error(builder);
        return result;
    }
    result->raw = token->token.lexeme;
    result->cooked = cook_string(builder, token, &error, &error_span);
    if (token->token.diagnostic_code != 0)
    {
        result->cook_error = token->token.diagnostic_message;
        result->cook_error_span = token->token.diagnostic_span;
    }
    else if (error.data != NULL)
    {
        result->cook_error = error;
        result->cook_error_span = error_span;
        tlps_ast_note(builder,
                      string_error_code(error),
                      TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                      error_span,
                      error,
                      (Tlps_TextView){NULL, 0u},
                      text("ast"));
    }
    return result;
}

static Tlps_AstValue *build_entry_value(Tlps_AstBuilder *builder,
                                        const Tlps_CstNode *node,
                                        Tlps_AstValueKind kind)
{
    Tlps_AstValue *result = (Tlps_AstValue *)tlps_ast_alloc(builder, sizeof(*result));

    if (result == NULL) return NULL;
    result->kind = kind;
    result->span = node->span;
    return result;
}

static Tlps_AstEntry *build_entry(Tlps_AstBuilder *builder,
                                  const Tlps_CstNode *node,
                                  Tlps_AstEntryKind kind)
{
    Tlps_AstEntry *result = (Tlps_AstEntry *)tlps_ast_alloc(builder, sizeof(*result));
    const Tlps_CstNode *key;
    const Tlps_CstNode *value;

    if (result == NULL) return NULL;
    result->kind = kind;
    result->span = node->span;
    key = first_token(node);
    if (key == NULL ||
        (key->token.kind != TLPS_TOKEN_IDENTIFIER &&
         key->token.kind != TLPS_TOKEN_STRING))
    {
        result->kind = TLPS_AST_ENTRY_ERROR;
        result->error = text("missing entry key");
        mark_nested_errors(builder, node, &result->error);
    }
    else
    {
        result->key_span = key->span;
        if (key->token.kind == TLPS_TOKEN_STRING)
        {
            result->key_quoted = TLPS_TRUE;
            result->key_raw = key->token.lexeme;
            result->key_cooked = cook_string(builder,
                                             key,
                                             &result->key_cook_error,
                                             &result->key_cook_error_span);
            result->key = result->key_cooked;
            if (key->token.diagnostic_code != 0)
            {
                result->key_cook_error = key->token.diagnostic_message;
                result->key_cook_error_span = key->token.diagnostic_span;
            }
            else if (result->key_cook_error.data != NULL)
            {
                tlps_ast_note(builder,
                              string_error_code(result->key_cook_error),
                              TLPS_DIAGNOSTIC_PHASE_LEXICAL,
                              result->key_cook_error_span,
                              result->key_cook_error,
                              (Tlps_TextView){NULL, 0u},
                              text("ast"));
            }
        }
        else
        {
            result->key = key->token.lexeme;
            result->key_cooked = key->token.lexeme;
        }
    }
    value = first_value_child(node);
    if (value != NULL)
    {
        result->value = tlps_ast_build_value(builder, value);
    }
    else if (first_missing(node) != NULL)
    {
        result->value = missing_value(builder, first_missing(node));
    }
    mark_nested_errors(builder, node, &result->error);
    return result;
}

static Tlps_AstValue *build_value_impl(Tlps_AstBuilder *builder,
                                       const Tlps_CstNode *node)
{
    Tlps_AstValue *result;
    const Tlps_CstNode *token;

    if (node == NULL)
    {
        return missing_value(builder, node);
    }
    switch (node->kind)
    {
    case TLPS_CST_VALUE_NULL:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_NULL);
        mark_nested_errors(builder, node, result == NULL ? NULL : &result->error);
        return result;
    case TLPS_CST_VALUE_BOOL:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_BOOL);
        if (result == NULL) return NULL;
        token = first_token(node);
        result->boolean = token != NULL && token->token.lexeme.length == 4u &&
                                  memcmp(token->token.lexeme.data, "true", 4u) == 0
                              ? TLPS_TRUE
                              : TLPS_FALSE;
        mark_nested_errors(builder, node, &result->error);
        return result;
    case TLPS_CST_VALUE_STRING:
        return build_string_value(builder, node);
    case TLPS_CST_VALUE_NUMBER:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_NUMBER);
        if (result == NULL) return NULL;
        token = first_token(node);
        if (token != NULL) result->raw = token->token.lexeme;
        mark_nested_errors(builder, node, &result->error);
        return result;
    case TLPS_CST_VALUE_REF:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_REF);
        if (result == NULL) return NULL;
        token = first_token(node);
        if (token != NULL)
        {
            result->name = token->token.lexeme;
            result->name_span = token->span;
        }
        mark_nested_errors(builder, node, &result->error);
        return result;
    case TLPS_CST_VALUE_ARRAY:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_ARRAY);
        if (result == NULL) return NULL;
        for (size_t index = 0u; index < node->child_count; ++index)
        {
            const Tlps_CstNode *child = node->children[index];
            if (child != NULL &&
                ((child->kind >= TLPS_CST_VALUE_NULL &&
                  child->kind <= TLPS_CST_VALUE_STRUCT) ||
                 child->kind == TLPS_CST_ERROR))
            {
                Tlps_AstValue *element = tlps_ast_build_value(builder, child);
                if (element != NULL)
                {
                    (void)tlps_ast_append_pointer(builder,
                                                  (void ***)&result->elements,
                                                  &result->element_count,
                                                  &result->element_capacity,
                                                  element);
                }
            }
        }
        mark_nested_errors(builder, node, &result->error);
        return result;
    case TLPS_CST_VALUE_OBJECT:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_OBJECT);
        if (result == NULL) return NULL;
        for (size_t index = 0u; index < node->child_count; ++index)
        {
            const Tlps_CstNode *child = node->children[index];
            if (child == NULL) continue;
            if (child->kind == TLPS_CST_OBJECT_ENTRY)
            {
                Tlps_AstEntry *entry = build_entry(builder,
                                                   child,
                                                   TLPS_AST_ENTRY_OBJECT);
                if (entry != NULL)
                {
                    (void)tlps_ast_append_pointer(builder,
                                                  (void ***)&result->entries,
                                                  &result->entry_count,
                                                  &result->entry_capacity,
                                                  entry);
                }
            }
            else if (child->kind == TLPS_CST_ERROR)
            {
                Tlps_AstEntry *entry = build_entry(builder,
                                                   child,
                                                   TLPS_AST_ENTRY_OBJECT);
                if (entry != NULL)
                {
                    entry->kind = TLPS_AST_ENTRY_ERROR;
                    (void)tlps_ast_append_pointer(builder,
                                                  (void ***)&result->entries,
                                                  &result->entry_count,
                                                  &result->entry_capacity,
                                                  entry);
                }
            }
        }
        mark_nested_errors(builder, node, &result->error);
        return result;
    case TLPS_CST_VALUE_STRUCT:
        result = build_entry_value(builder, node, TLPS_AST_VALUE_STRUCT);
        if (result == NULL) return NULL;
        token = first_identifier(node);
        if (token != NULL)
        {
            result->struct_name = token->token.lexeme;
            result->struct_name_span = token->span;
        }
        for (size_t index = 0u; index < node->child_count; ++index)
        {
            const Tlps_CstNode *child = node->children[index];
            if (child == NULL) continue;
            if (child->kind == TLPS_CST_TOKEN &&
                child->token.kind == TLPS_TOKEN_BANG)
            {
                result->forced = TLPS_TRUE;
            }
            if (child->kind == TLPS_CST_STRUCT_ENTRY ||
                child->kind == TLPS_CST_ERROR)
            {
                Tlps_AstEntry *entry = build_entry(builder,
                                                   child,
                                                   TLPS_AST_ENTRY_STRUCT);
                if (entry != NULL)
                {
                    (void)tlps_ast_append_pointer(builder,
                                                  (void ***)&result->entries,
                                                  &result->entry_count,
                                                  &result->entry_capacity,
                                                  entry);
                }
            }
        }
        mark_nested_errors(builder, node, &result->error);
        return result;
    case TLPS_CST_ERROR:
        result = missing_value(builder, node);
        if (result != NULL)
        {
            result->error = node->error.data == NULL ? text("expected value")
                                                       : node->error;
            token = first_token(node);
            if (token != NULL)
            {
                result->raw = token->token.lexeme;
                result->name = token->token.lexeme;
                result->name_span = token->span;
            }
        }
        return result;
    case TLPS_CST_MISSING:
        return missing_value(builder, node);
    default:
        result = missing_value(builder, node);
        if (result != NULL) result->error = text("unexpected value node");
        return result;
    }
}

Tlps_AstValue *tlps_ast_build_value(Tlps_AstBuilder *builder,
                                    const Tlps_CstNode *node)
{
    Tlps_AstValue *result;

    if (node == NULL)
    {
        return missing_value(builder, node);
    }
    if (tlps_ast_enter_value(builder, node) == TLPS_FALSE)
    {
        return NULL;
    }
    result = build_value_impl(builder, node);
    tlps_ast_leave_value(builder);
    return result;
}

Tlps_AstDeclaration *tlps_ast_build_declaration(Tlps_AstBuilder *builder,
                                                const Tlps_CstNode *node)
{
    Tlps_AstDeclaration *result;
    const Tlps_CstNode *name;

    if (node == NULL)
    {
        return NULL;
    }
    result = (Tlps_AstDeclaration *)tlps_ast_alloc(builder, sizeof(*result));
    if (result == NULL) return NULL;
    result->span = node->span;
    switch (node->kind)
    {
    case TLPS_CST_CONST_DECL:
        result->kind = TLPS_AST_DECL_CONST;
        break;
    case TLPS_CST_STRUCT_DECL:
        result->kind = TLPS_AST_DECL_STRUCT;
        break;
    case TLPS_CST_TYPE_DECL:
        result->kind = TLPS_AST_DECL_TYPE;
        break;
    case TLPS_CST_ENUM_DECL:
        result->kind = TLPS_AST_DECL_ENUM;
        break;
    case TLPS_CST_DEFAULT_DECL:
        result->kind = TLPS_AST_DECL_DEFAULT;
        break;
    default:
        result->kind = TLPS_AST_DECL_ERROR;
        result->error = node->error.data == NULL ? text("malformed declaration")
                                                   : node->error;
        mark_nested_errors(builder, node, &result->error);
        return result;
    }
    name = first_identifier(node);
    if (name != NULL)
    {
        result->name = name->token.lexeme;
        result->name_span = name->span;
    }
    else
    {
        result->error = text("missing declaration name");
        tlps_ast_mark_error(builder);
    }
    if (result->kind == TLPS_AST_DECL_CONST)
    {
        const Tlps_CstNode *type = first_child_kind(node, TLPS_CST_TYPE_EXPR);
        const Tlps_CstNode *value = first_value_child(node);
        if (type != NULL)
        {
            result->type = tlps_ast_build_type(builder, type);
            result->has_explicit_type = TLPS_TRUE;
        }
        result->value = value != NULL ? tlps_ast_build_value(builder, value)
                                       : missing_value(builder, first_missing(node));
    }
    else if (result->kind == TLPS_AST_DECL_STRUCT)
    {
        for (size_t index = 0u; index < node->child_count; ++index)
        {
            const Tlps_CstNode *child = node->children[index];
            if (child != NULL && child->kind == TLPS_CST_STRUCT_FIELD)
            {
                Tlps_AstStructField *field = (Tlps_AstStructField *)tlps_ast_alloc(
                    builder, sizeof(*field));
                const Tlps_CstNode *field_name;
                if (field == NULL) continue;
                field->span = child->span;
                field_name = first_identifier(child);
                if (field_name != NULL)
                {
                    field->name = field_name->token.lexeme;
                    field->name_span = field_name->span;
                }
                else
                {
                    field->error = text("missing struct field name");
                }
                {
                    const Tlps_CstNode *field_type =
                        first_child_kind(child, TLPS_CST_TYPE_EXPR);
                    const Tlps_CstNode *field_value = first_value_child(child);
                    field->type = field_type == NULL
                                      ? NULL
                                      : tlps_ast_build_type(builder, field_type);
                    field->has_explicit_type = field->type != NULL ? TLPS_TRUE
                                                                     : TLPS_FALSE;
                    field->default_value = field_value == NULL
                                               ? NULL
                                               : tlps_ast_build_value(builder, field_value);
                }
                mark_nested_errors(builder, child, &field->error);
                (void)tlps_ast_append_pointer(builder,
                                              (void ***)&result->fields,
                                              &result->field_count,
                                              &result->field_capacity,
                                              field);
            }
        }
    }
    else if (result->kind == TLPS_AST_DECL_TYPE)
    {
        result->alias = tlps_ast_build_type(
            builder, first_child_kind(node, TLPS_CST_TYPE_EXPR));
    }
    else if (result->kind == TLPS_AST_DECL_ENUM)
    {
        result->enum_base = tlps_ast_build_type(
            builder, first_child_kind(node, TLPS_CST_TYPE_EXPR));
        for (size_t index = 0u; index < node->child_count; ++index)
        {
            const Tlps_CstNode *child = node->children[index];
            if (child != NULL && child->kind == TLPS_CST_ENUM_MEMBER)
            {
                Tlps_AstEnumMember *member = (Tlps_AstEnumMember *)tlps_ast_alloc(
                    builder, sizeof(*member));
                const Tlps_CstNode *member_name;
                if (member == NULL) continue;
                member->span = child->span;
                member_name = first_identifier(child);
                if (member_name != NULL)
                {
                    member->name = member_name->token.lexeme;
                    member->name_span = member_name->span;
                }
                member->value = tlps_ast_build_value(
                    builder, first_value_child(child));
                mark_nested_errors(builder, child, &member->error);
                (void)tlps_ast_append_pointer(builder,
                                              (void ***)&result->enum_members,
                                              &result->enum_member_count,
                                              &result->enum_member_capacity,
                                              member);
            }
        }
    }
    mark_nested_errors(builder, node, &result->error);
    return result;
}
