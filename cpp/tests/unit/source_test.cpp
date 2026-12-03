#include "lexer/source.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

int main()
{
    const std::string text = "A\xc3\xa9\r\n\xe7\x8c\xab\rZ\n";
    const tlps::detail::lexer::Source source(text);
    const std::vector<tlps::SourceSpan> expected = {
        {0, 0, 1, 1}, {1, 0, 1, 2}, {2, 0, 1, 3}, {3, 0, 1, 3},  {4, 0, 2, 1},  {5, 0, 2, 1},
        {6, 0, 2, 2}, {8, 0, 2, 2}, {9, 0, 3, 1}, {10, 0, 3, 2}, {11, 0, 4, 1},
    };
    for (const auto& item : expected)
    {
        const auto span = source.Span(item.offset, 3);
        assert(span.offset == item.offset);
        assert(span.length == (item.offset < text.size() ? std::min<std::size_t>(3, text.size() - item.offset) : 0));
        assert(span.line == item.line);
        assert(span.column == item.column);
    }

    std::string largeText;
    std::vector<std::size_t> nodeOffsets;
    constexpr std::size_t nodeCount = 2048;
    nodeOffsets.reserve(nodeCount);
    for (std::size_t index = 0; index < nodeCount; ++index)
    {
        nodeOffsets.push_back(largeText.size());
        largeText += "const n" + std::to_string(index) + "=" + std::to_string(index) + "; ";
    }
    const tlps::detail::lexer::Source largeSource(std::move(largeText));
    for (const std::size_t offset : nodeOffsets)
    {
        const auto span = largeSource.Span(offset, 1);
        assert(span.offset == offset);
        assert(span.length == 1);
        assert(span.line == 1);
        assert(span.column == offset + 1);
    }
    return 0;
}
