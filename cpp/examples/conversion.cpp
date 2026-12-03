#include <tlps/tlps.hpp>

#include <iostream>
#include <cstddef>
#include <map>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

struct Endpoint
{
    std::string host;
    std::uint16_t port = 0;
};

namespace tlps
{

template <> struct FieldTraits<Endpoint>
{
    static constexpr auto Fields()
    {
        return std::tuple{MakeField("host", &Endpoint::host), MakeField("port", &Endpoint::port)};
    }
};

template <> struct UnionTraits<std::variant<std::map<std::string, std::string>, std::map<std::string, std::int32_t>>>
{
    static std::string BranchName(std::size_t index)
    {
        return index == 0 ? "TextLookup" : "ShardLookup";
    }
};

} // namespace tlps

int main()
{
    const auto endpointDocument = tlps::Parse("const endpoint = {host: \"localhost\", port: 8080};");
    const auto exactDocument = tlps::Parse("const exact = 1.250e2;");
    if (!endpointDocument || !exactDocument)
        return 1;
    std::cout << "declarations="
              << endpointDocument.Value().Declarations().size() + exactDocument.Value().Declarations().size() << '\n';
    const auto endpoint = tlps::FromValue<Endpoint>(*endpointDocument.Value().FindValue("endpoint"));
    if (!endpoint)
        return 1;
    std::cout << "endpoint=" << endpoint.Value().host << ':' << endpoint.Value().port << '\n';
    const auto exact = tlps::FromValue<tlps::Number>(*exactDocument.Value().FindValue("exact"));
    if (!exact)
        return 1;
    std::cout << "exact=" << exact.Value().String() << '\n';
    const auto exactCanonicalSource = tlps::Parse("const exact = " + exact.Value().Canonical() + ";");
    const auto endpointCanonical = endpointDocument.Value().Canonical();
    if (!exactCanonicalSource || !endpointCanonical)
        return 1;
    const auto exactCanonical = exactCanonicalSource.Value().Canonical();
    if (!exactCanonical)
        return 1;
    std::cout << "canonical=" << endpointCanonical.Value() << exactCanonical.Value();

    using Lookup = std::variant<std::map<std::string, std::string>, std::map<std::string, std::int32_t>>;
    const Lookup lookup{std::in_place_index<1>, std::map<std::string, std::int32_t>{{"shards", 4}}};
    const auto value = tlps::to_value(lookup, "lookup");
    if (!value)
        return 1;
    const auto decoded = tlps::from_value<Lookup>(value.Value());
    if (!decoded)
        return 1;
    std::cout << "union="
              << (value.Value().UnionDiscriminator().empty() ? value.Value().UnionBranch()
                                                             : value.Value().UnionDiscriminator())
              << '\n';

    tlps::ConversionOptions limits;
    limits.limits.maxConversionNodes = 1;
    const auto limited
        = tlps::FromValue<std::vector<int>>(*tlps::Parse("const items = [1];").Value().FindValue("items"), limits);
    std::cout << "limit=" << (limited ? "accepted" : "rejected") << '\n';
    const auto invalid = tlps::Parse("const broken = [;");
    std::cout << "diagnostic=" << (invalid ? "none" : "reported") << '\n';
    return 0;
}
