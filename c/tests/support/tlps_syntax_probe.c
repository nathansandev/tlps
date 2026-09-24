#include "tlps_syntax_probe.h"
#include "internal.h"
#include "ast/ast.h"
#include "ast/ast_internal.h"
#include "lexer/lexer.h"
#include "parser/cst.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

Tlps_Status Tlps_SyntaxProbe_Run(Tlps_ByteView source,
                                 Tlps_SyntaxProbeObservation *out_observation)
{
    Tlps_Limits limits;
    Tlps_Lexer lexer;
    Tlps_Arena arena;
    Tlps_CstTree cst;
    Tlps_AstDocument ast;
    const Tlps_TokenStream *tokens;
    Tlps_ByteView reconstructed;
    size_t index;
    Tlps_Status status;

    if (out_observation == NULL)
    {
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    if (source.length != 0u && source.data == NULL)
    {
        memset(out_observation, 0, sizeof(*out_observation));
        out_observation->struct_size = (uint32_t)sizeof(*out_observation);
        return TLPS_STATUS_INVALID_ARGUMENT;
    }
    memset(out_observation, 0, sizeof(*out_observation));
    out_observation->struct_size = (uint32_t)sizeof(*out_observation);
    out_observation->source_span.start.byte_offset = 0u;
    out_observation->source_span.start.line = 1u;
    out_observation->source_span.start.column = 1u;
    if (Tlps_Limits_Init(&limits) != TLPS_STATUS_OK)
    {
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    status = Tlps_Lexer_Init(&lexer, NULL, &limits, source);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_Lexer_Destroy(&lexer);
        return status;
    }
    status = Tlps_Lexer_Scan(&lexer);
    if (status != TLPS_STATUS_OK)
    {
        Tlps_Lexer_Destroy(&lexer);
        return status;
    }
    tokens = Tlps_Lexer_Tokens(&lexer);
    if (tokens == NULL ||
        Tlps_TokenStream_Reconstruct(tokens, &reconstructed) != TLPS_STATUS_OK)
    {
        Tlps_Lexer_Destroy(&lexer);
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    if (reconstructed.length != source.length ||
        (source.length != 0u &&
         memcmp(reconstructed.data, source.data, source.length) != 0))
    {
        Tlps_Lexer_Destroy(&lexer);
        return TLPS_STATUS_INTERNAL_ERROR;
    }
    if (tlps_arena_init(&arena, &lexer.stream.allocator) != TLPS_STATUS_OK)
    {
        Tlps_Lexer_Destroy(&lexer);
        return TLPS_STATUS_OUT_OF_MEMORY;
    }
    memset(&cst, 0, sizeof(cst));
    status = tlps_cst_parse(&arena,
                            Tlps_Source_View(Tlps_Lexer_Source(&lexer)),
                            tokens,
                            &limits,
                            &cst);
    if (status != TLPS_STATUS_OK)
    {
        tlps_arena_destroy(&arena);
        Tlps_Lexer_Destroy(&lexer);
        return status;
    }
    memset(&ast, 0, sizeof(ast));
    status = tlps_ast_build(&arena, &cst, &limits, &ast);
    if (status != TLPS_STATUS_OK)
    {
        tlps_arena_destroy(&arena);
        Tlps_Lexer_Destroy(&lexer);
        return status;
    }
    out_observation->reconstructed = source;
    out_observation->token_count = tokens->count;
    out_observation->source_span.end = Tlps_Lexer_Position(&lexer);
    out_observation->missing_token_count = cst.missing_token_count;
    out_observation->error_node_count = cst.error_node_count;
    out_observation->recovery_steps = cst.recovery_steps;
    out_observation->unresolved_ast_origin_count =
        tlps_ast_origin_count(&ast, &limits);
    out_observation->semantic_resolution_observed = TLPS_FALSE;
    for (index = 0u; index < tokens->count; ++index)
    {
        const Tlps_Token *token = &tokens->items[index];

        if (Tlps_TokenKind_IsTrivia(token->kind) == TLPS_TRUE)
        {
            out_observation->trivia_bytes += token->lexeme.length;
        }
        if (token->kind == TLPS_TOKEN_NUMBER &&
            token->diagnostic_code == TLPS_DIAGNOSTIC_INVALID_NUMBER)
        {
            out_observation->invalid_number_token_diagnostic_code =
                token->diagnostic_code;
        }
    }
    tlps_arena_destroy(&arena);
    Tlps_Lexer_Destroy(&lexer);
    return status;
}
