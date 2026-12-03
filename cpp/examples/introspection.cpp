#include <tlps/tlps.hpp>

#include <iostream>

int main()
{
    const auto parsed = tlps::Parse("type Port = uint16;\n"
                                    "struct Endpoint { host: string; port: Port = 80; }\n"
                                    "const edge = Endpoint{host = \"db\"};\n"
                                    "default edge;\n");
    if (!parsed)
        return 1;

    const tlps::Document& document = parsed.Value();
    const auto names = document.Names();
    const auto endpointSchema = document.FindSchema("Endpoint");
    const auto portSchema = document.FindSchema("Port");
    const auto endpoint = document.FindValue("edge");
    if (!endpointSchema || !portSchema || !endpoint)
        return 1;

    const auto host = endpoint->Find("host");
    const auto port = endpoint->Find("port");
    const auto portDefault = endpointSchema->FieldDefault(1);
    if (!host || !port || !portDefault)
        return 1;

    std::cout << "declarations=" << document.Declarations().size() << '\n';
    std::cout << "constant=" << names.front() << '\n';
    std::cout << "default=" << *document.DefaultName() << '\n';
    std::cout << "schema=" << endpointSchema->Name() << " fields=" << endpointSchema->FieldCount() << '\n';
    std::cout << "field[0]=" << endpointSchema->FieldName(0) << ':' << endpointSchema->FieldType(0)
              << " required=" << (endpointSchema->FieldRequired(0) ? "yes" : "no") << '\n';
    std::cout << "field[1]=" << endpointSchema->FieldName(1) << ':' << endpointSchema->FieldType(1)
              << " default=" << portDefault->AsNumber().Value().Canonical() << '\n';
    std::cout << "alias=" << portSchema->Name() << " underlying=" << portSchema->UnderlyingType() << '\n';
    std::cout << "value=" << endpoint->StructName() << "{host=" << host->AsString().Value()
              << ", port=" << port->AsNumber().Value().Canonical() << "}\n";
    return 0;
}
