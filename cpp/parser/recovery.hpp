#ifndef TLPS_CPP_PARSER_RECOVERY_HPP
#define TLPS_CPP_PARSER_RECOVERY_HPP

#include "parser/cst.hpp"

namespace tlps::detail::parser
{

enum class RecoveryPoint
{
    Declaration,
    ValueBoundary,
    ObjectEntryBoundary,
    StructFieldBoundary,
    EnumMemberBoundary,
    Delimiter
};

struct RecoveryResult
{
    std::size_t nextToken = 0;
    std::size_t consumedTokens = 0;
    bool synchronized = false;
};

class Recovery
{
public:
    static RecoveryResult SkipUntil(
        const lexer::Source& source, const std::vector<lexer::Token>& tokens, std::size_t firstToken,
        RecoveryPoint point, char delimiter = 0, bool requireProgress = true
    );
};

} // namespace tlps::detail::parser

#endif
