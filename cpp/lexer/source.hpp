#ifndef TLPS_CPP_LEXER_SOURCE_HPP
#define TLPS_CPP_LEXER_SOURCE_HPP

#include "tlps/diagnostic.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace tlps::detail::lexer
{

class Source
{
public:
    explicit Source(std::string bytes);

    std::string_view Text() const noexcept;
    std::string_view Slice(SourceSpan span) const noexcept;
    SourceSpan Span(std::size_t offset, std::size_t length = 0) const noexcept;

private:
    void BuildPositionIndex();

    std::string m_bytes;
    std::vector<std::size_t> m_lineStarts;
    std::vector<std::size_t> m_scalarStarts;
};

} // namespace tlps::detail::lexer

#endif
