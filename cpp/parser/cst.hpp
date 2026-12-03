#ifndef TLPS_CPP_PARSER_CST_HPP
#define TLPS_CPP_PARSER_CST_HPP

#include "lexer/token.hpp"

#include <limits>
#include <string>
#include <vector>

namespace tlps::detail::parser
{

enum class CstKind
{
    Document,
    ConstDeclaration,
    StructDeclaration,
    TypeDeclaration,
    EnumDeclaration,
    DefaultDeclaration,
    TypeExpression,
    NamedType,
    ArrayType,
    MapType,
    TupleType,
    OptionalType,
    UnionType,
    LiteralValue,
    ReferenceValue,
    ArrayValue,
    ObjectValue,
    StructValue,
    Entry,
    StructField,
    EnumMember,
    Error,
    Missing,
    Token
};

struct CstNode
{
    static constexpr std::size_t k_noToken = std::numeric_limits<std::size_t>::max();

    CstKind kind = CstKind::Error;
    SourceSpan span;
    std::size_t tokenIndex = k_noToken;
    std::string expected;
    bool recovered = false;
    std::vector<CstNode> children;
};

struct RecoveryStats
{
    std::size_t calls = 0;
    std::size_t tokensConsumed = 0;
    std::size_t synchronizedWithoutConsumption = 0;
    std::size_t endOfInputTerminations = 0;
};

struct CstParseResult
{
    CstNode root;
    std::vector<Diagnostic> diagnostics;
    RecoveryStats recovery;
};

} // namespace tlps::detail::parser

#endif
