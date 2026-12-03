#ifndef TLPS_CPP_AST_AST_HPP
#define TLPS_CPP_AST_AST_HPP

#include "parser/cst.hpp"

#include <optional>
#include <string>
#include <vector>

namespace tlps::detail::ast
{

enum class TypeExprKind
{
    Invalid,
    Named,
    Array,
    Map,
    Tuple,
    Optional,
    Union
};

struct TypeExpr
{
    TypeExprKind kind = TypeExprKind::Invalid;
    std::string name;
    SourceSpan span;
    std::vector<TypeExpr> arguments;
    std::vector<Diagnostic> errors;
};

enum class DeclarationKind
{
    Constant,
    Struct,
    Type,
    Enum,
    Default,
    Invalid
};

enum class ValueKind
{
    Invalid,
    Null,
    Boolean,
    String,
    Number,
    Reference,
    Array,
    Object,
    StructInstantiation
};

struct Entry
{
    std::string key;
    SourceSpan span;
    SourceSpan keySpan;
    bool stringKey = false;
    bool malformed = false;
    std::size_t valueIndex = 0;
};

struct Value
{
    ValueKind kind = ValueKind::Invalid;
    SourceSpan span;
    std::string name;
    std::string rawLexeme;
    std::string cookedString;
    bool hasCookedString = false;
    bool boolean = false;
    bool forced = false;
    std::vector<std::string> references;
    std::vector<std::string> keys;
    std::vector<Value> children;
    std::vector<Entry> entries;
    std::vector<Diagnostic> errors;
};

struct Field
{
    std::string name;
    SourceSpan span;
    SourceSpan nameSpan;
    std::optional<TypeExpr> type;
    std::optional<Value> defaultValue;
    std::vector<Diagnostic> errors;
};

struct EnumMember
{
    std::string name;
    SourceSpan span;
    SourceSpan nameSpan;
    std::optional<Value> value;
    std::vector<Diagnostic> errors;
};

struct Declaration
{
    DeclarationKind kind = DeclarationKind::Invalid;
    std::string name;
    std::string underlyingType;
    SourceSpan span;
    SourceSpan nameSpan;
    SourceSpan underlyingSpan;
    std::optional<TypeExpr> type;
    std::vector<Value> values;
    std::vector<Field> fields;
    std::vector<EnumMember> enumMembers;
    std::vector<Diagnostic> errors;
};

struct Ast
{
    std::vector<Declaration> declarations;
};

} // namespace tlps::detail::ast

#endif
