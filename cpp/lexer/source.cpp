#include "lexer/source.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace tlps::detail::lexer
{
namespace
{

std::size_t ScalarWidth(std::string_view bytes, std::size_t offset)
{
    const auto first = static_cast<unsigned char>(bytes[offset]);
    if (first <= 0x7fU)
        return 1;
    std::size_t width = 0;
    std::uint32_t scalar = 0;
    if (first >= 0xc2U && first <= 0xdfU)
    {
        width = 2;
        scalar = first & 0x1fU;
    }
    else if (first >= 0xe0U && first <= 0xefU)
    {
        width = 3;
        scalar = first & 0x0fU;
    }
    else if (first >= 0xf0U && first <= 0xf4U)
    {
        width = 4;
        scalar = first & 0x07U;
    }
    else
        return 1;
    if (bytes.size() - offset < width)
        return 1;
    for (std::size_t index = 1; index < width; ++index)
    {
        const auto continuation = static_cast<unsigned char>(bytes[offset + index]);
        if ((continuation & 0xc0U) != 0x80U)
            return 1;
        scalar = (scalar << 6U) | (continuation & 0x3fU);
    }
    if ((width == 3 && scalar < 0x800U) || (width == 4 && scalar < 0x10000U) || (scalar >= 0xd800U && scalar <= 0xdfffU)
        || scalar > 0x10ffffU)
    {
        return 1;
    }
    return width;
}

} // namespace

Source::Source(std::string bytes) : m_bytes(std::move(bytes))
{
    BuildPositionIndex();
}

std::string_view Source::Text() const noexcept
{
    return m_bytes;
}

std::string_view Source::Slice(SourceSpan span) const noexcept
{
    if (span.offset >= m_bytes.size())
        return {};
    return std::string_view(m_bytes).substr(span.offset, std::min(span.length, m_bytes.size() - span.offset));
}

SourceSpan Source::Span(std::size_t offset, std::size_t length) const noexcept
{
    offset = std::min(offset, m_bytes.size());
    length = std::min(length, m_bytes.size() - offset);
    const auto lineStart = std::upper_bound(m_lineStarts.begin(), m_lineStarts.end(), offset);
    const std::size_t lineIndex = static_cast<std::size_t>(lineStart - m_lineStarts.begin() - 1);
    const std::size_t startOffset = m_lineStarts[lineIndex];
    const auto firstScalar = std::lower_bound(m_scalarStarts.begin(), m_scalarStarts.end(), startOffset);
    const auto scalarAtOffset = std::lower_bound(m_scalarStarts.begin(), m_scalarStarts.end(), offset);
    const std::size_t line = lineIndex + 1;
    const std::size_t column = static_cast<std::size_t>(scalarAtOffset - firstScalar) + 1;
    return SourceSpan{offset, length, line, column};
}

void Source::BuildPositionIndex()
{
    m_lineStarts.clear();
    m_scalarStarts.clear();
    m_lineStarts.push_back(0);
    for (std::size_t index = 0; index < m_bytes.size();)
    {
        const auto byte = static_cast<unsigned char>(m_bytes[index]);
        if (byte == '\r')
        {
            m_lineStarts.push_back(index + 1);
            if (index + 1 < m_bytes.size() && m_bytes[index + 1] == '\n')
                index += 2;
            else
                ++index;
        }
        else if (byte == '\n')
        {
            m_lineStarts.push_back(index + 1);
            ++index;
        }
        else
        {
            m_scalarStarts.push_back(index);
            index += ScalarWidth(m_bytes, index);
        }
    }
}

} // namespace tlps::detail::lexer
