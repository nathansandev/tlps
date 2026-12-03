#ifndef TLPS_NUMBER_HPP
#define TLPS_NUMBER_HPP

#include "tlps/diagnostic.hpp"
#include "tlps/result.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace tlps
{

class Number
{
public:
    static Result<Number, Diagnostic> Parse(std::string_view lexeme);

    const std::string& String() const noexcept;
    std::string Canonical() const;
    bool IsIntegral() const;
    Result<std::int64_t, Diagnostic> Int64() const;
    Result<std::uint64_t, Diagnostic> Uint64() const;
    Result<double, Diagnostic> Float64() const;

private:
    explicit Number(std::string lexeme);
    std::string m_lexeme;
};

} // namespace tlps

#endif
