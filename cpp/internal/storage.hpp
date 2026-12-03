#ifndef TLPS_CPP_INTERNAL_STORAGE_HPP
#define TLPS_CPP_INTERNAL_STORAGE_HPP

#include "tlps/document.hpp"

namespace tlps::detail
{

struct Storage
{
    struct TypeExpr
    {
        std::string name;
        std::vector<TypeExpr> arguments;
        SourceSpan span;
        bool isUnion = false;
        bool requiresDiscriminator = false;
        std::vector<std::string> discriminatorLabels;
        std::vector<TypeExpr> discriminatorBranches;
        std::vector<std::vector<std::string>> discriminatorPaths;
    };

    struct Node
    {
        ValueKind kind = ValueKind::Null;
        bool boolean = false;
        std::string text;
        std::string declaredType;
        std::string structName;
        bool forced = false;
        std::vector<std::size_t> children;
        std::vector<std::pair<std::string, std::size_t>> entries;
        std::vector<SourceSpan> entryKeySpans;
        std::vector<bool> entryKeyQuoted;
        std::vector<bool> entryExtra;
        std::vector<std::string> absentFields;
        bool pendingTypeEntry = false;
        bool mixedCollection = false;
        bool canonicalZero = false;
        std::string inferredType;
        std::string origin;
        std::string reference;
        std::string enumName;
        std::string enumMember;
        std::string unionBranch;
        std::vector<std::string> unionPath;
        std::string unionDiscriminator;
        SourceSpan unionDiscriminatorSpan;
        SourceSpan span;
    };

    struct Field
    {
        std::string name;
        TypeExpr type;
        TypeExpr effectiveType;
        bool hasType = false;
        bool hasEffectiveType = false;
        bool hasDefault = false;
        std::size_t defaultValue = 0;
        SourceSpan span;
    };

    struct EnumMember
    {
        std::string name;
        std::size_t value = 0;
        SourceSpan span;
    };

    struct Schema
    {
        std::string name;
        TypeKind kind = TypeKind::Unknown;
        TypeExpr type;
        std::vector<Field> fields;
        std::string enumUnderlying;
        std::vector<EnumMember> enumMembers;
        bool requiresDiscriminator = false;
        std::vector<std::string> discriminatorLabels;
        std::vector<TypeExpr> discriminatorBranches;
        std::vector<std::vector<std::string>> discriminatorPaths;
        SourceSpan span;
    };

    std::string source;
    std::vector<Node> values;
    std::vector<std::pair<std::string, std::size_t>> constants;
    std::vector<DeclarationInfo> declarations;
    std::vector<std::string> constantDeclaredTypes;
    std::vector<std::string> constantReferences;
    std::vector<SourceSpan> constantReferenceSpans;
    std::vector<Schema> schemas;
    std::optional<std::string> defaultName;
    Limits limits;
};

} // namespace tlps::detail

#endif
