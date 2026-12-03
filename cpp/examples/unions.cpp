#include <tlps/tlps.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <variant>

using Lookup = std::variant<std::map<std::string, std::string>, std::map<std::string, std::int32_t>>;

namespace tlps
{

template <> struct UnionTraits<Lookup>
{
    static std::string BranchName(std::size_t index)
    {
        return index == 0 ? "Strings" : "Numbers";
    }
};

} // namespace tlps

int main()
{
    const auto parsed = tlps::Parse("type Strings = map<string>;\n"
                                    "type Numbers = map<number>;\n"
                                    "type LookupValue = Strings | Numbers;\n"
                                    "const selected: LookupValue = {\"$type\": \"Numbers\", count: 12};\n");
    if (!parsed)
        return 1;

    const auto schema = parsed.Value().FindSchema("LookupValue");
    const auto selected = parsed.Value().FindValue("selected");
    if (!schema || !selected)
        return 1;
    const auto converted = tlps::from_value<Lookup>(*selected);
    const auto count = selected->Find("count");
    if (!converted || !count)
        return 1;

    std::cout << "requires-discriminator=" << (schema->UnionRequiresDiscriminator() ? "yes" : "no") << '\n';
    std::cout << "key=" << schema->DiscriminatorKey() << '\n';
    std::cout << "branches=" << schema->UnionBranchName(0) << ',' << schema->UnionBranchName(1) << '\n';
    std::cout << "selected="
              << (selected->UnionDiscriminator().empty() ? selected->UnionBranch() : selected->UnionDiscriminator())
              << '\n';
    std::cout << "converted-index=" << converted.Value().index() << '\n';
    std::cout << "count=" << count->AsNumber().Value().Canonical() << '\n';
    return 0;
}
