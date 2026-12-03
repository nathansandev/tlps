#include <tlps/result.hpp>

#include <cassert>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{

struct Tracked
{
    explicit Tracked(int& liveCount) : live(liveCount)
    {
        ++live;
    }
    Tracked(Tracked&& other) noexcept : live(other.live)
    {
        ++live;
    }
    Tracked(const Tracked&) = delete;
    Tracked& operator=(const Tracked&) = delete;
    ~Tracked()
    {
        --live;
    }

    int& live;
};

} // namespace

int main()
{
    int liveCount = 0;
    {
        auto value = tlps::Result<Tracked, std::string>::Success(Tracked(liveCount));
        assert(value && liveCount == 1);
        auto moved = std::move(value);
        assert(moved && liveCount == 2);
        bool threw = false;
        try
        {
            static_cast<void>(moved.Error());
        }
        catch (const std::logic_error&)
        {
            threw = true;
        }
        assert(threw);
    }
    assert(liveCount == 0);

    const auto failure = tlps::Result<int, std::vector<std::string>>::Failure({"first", "second"});
    assert(!failure);
    assert(failure.Error().size() == 2);
    bool threw = false;
    try
    {
        static_cast<void>(failure.Value());
    }
    catch (const std::logic_error&)
    {
        threw = true;
    }
    assert(threw);

    const auto voidSuccess = tlps::Result<void, std::string>::Success();
    assert(voidSuccess);
    const auto voidFailure = tlps::Result<void, std::string>::Failure("failure");
    assert(!voidFailure && voidFailure.Error() == "failure");
    return 0;
}
