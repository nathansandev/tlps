#include "replay.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--selftest")
    {
        try
        {
            tlps::fuzz::CheckDiscoverySelfTests();
            tlps::fuzz::CheckFailingCanonicalWriter();
            std::cout << "C++ fuzz discovery self-tests passed\n";
            return 0;
        }
        catch (const std::exception& error)
        {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (argc != 2)
    {
        std::cerr << "usage: tlps_cpp_fuzz_replay <shared-fuzz-corpus-root>\n";
        return 2;
    }
    try
    {
        const auto seeds = tlps::fuzz::DiscoverSeeds(argv[1]);
        tlps::fuzz::CheckFailingCanonicalWriter();
        for (const auto& seed : seeds)
        {
            const std::string first = tlps::fuzz::Replay(seed);
            const std::string second = tlps::fuzz::Replay(seed);
            if (first != second)
                throw std::runtime_error(
                    seed.relativePath + " [" + seed.name
                    + "]: consecutive replay classifications or bounded results differ"
                );
        }
        std::cout << "C++ deterministic fuzz replay: " << seeds.size() << " inputs, two identical bounded runs each\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
