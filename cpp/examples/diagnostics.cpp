#include <tlps/tlps.hpp>

#include <iostream>
#include <string>

int main()
{
    const std::string source = "struct Item {\n"
                               "    name: string;\n"
                               "    name: string;\n"
                               "}\n";
    const auto parsed = tlps::Parse(source);
    if (parsed || parsed.Error().empty())
        return 1;

    std::cout << tlps::RenderDiagnostic(parsed.Error().front(), source) << '\n';
    return 0;
}
