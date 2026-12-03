#ifndef TLPS_CPP_LEXER_LEXER_HPP
#define TLPS_CPP_LEXER_LEXER_HPP

#include "lexer/source.hpp"
#include "lexer/token.hpp"
#include "tlps/detail/budget.hpp"

#include <optional>
#include <vector>

namespace tlps::detail::lexer
{

struct LexResult
{
    std::vector<Token> tokens;
    std::vector<Diagnostic> diagnostics;
    std::optional<Diagnostic> limitError;
};

class Lexer
{
public:
    static LexResult Scan(const Source& source, CheckedBudget& budget);
    static LexResult Scan(const Source& source, std::size_t maxTokens);
};

} // namespace tlps::detail::lexer

#endif
