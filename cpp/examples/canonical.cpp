#include <tlps/tlps.hpp>

#include <iostream>

int main()
{
    const auto parsed = tlps::Parse("const   config={z: 2, a: 1,};\n"
                                    "const title=\"edge\";");
    if (!parsed)
        return 1;

    const auto canonical = parsed.Value().Canonical();
    if (!canonical)
        return 1;
    std::cout << canonical.Value();
    return 0;
}
