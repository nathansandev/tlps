#ifndef TLPS_CPP_FUZZ_REPLAY_HPP
#define TLPS_CPP_FUZZ_REPLAY_HPP

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace tlps::fuzz
{

struct Seed
{
    std::string category;
    std::string name;
    std::string relativePath;
    std::filesystem::path path;
};

std::vector<Seed> DiscoverSeeds(const std::filesystem::path& root);
std::string Replay(const Seed& seed);
void CheckFailingCanonicalWriter();
void CheckDiscoverySelfTests();

} // namespace tlps::fuzz

#endif
