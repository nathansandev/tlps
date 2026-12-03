#include "ast/ast_builder.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>

namespace tlps::detail::ast
{
using parser::CstKind;
using parser::CstNode;

namespace
{

bool IsValueNode(CstKind kind)
{
    return kind == CstKind::LiteralValue || kind == CstKind::ReferenceValue || kind == CstKind::ArrayValue
           || kind == CstKind::ObjectValue || kind == CstKind::StructValue || kind == CstKind::Error;
}

bool IsTypeNode(CstKind kind)
{
    return kind == CstKind::TypeExpression || kind == CstKind::NamedType || kind == CstKind::ArrayType
           || kind == CstKind::MapType || kind == CstKind::TupleType || kind == CstKind::OptionalType
           || kind == CstKind::UnionType || kind == CstKind::Error;
}

bool IsDeclarationNode(CstKind kind)
{
    return kind == CstKind::ConstDeclaration || kind == CstKind::StructDeclaration || kind == CstKind::TypeDeclaration
           || kind == CstKind::EnumDeclaration || kind == CstKind::DefaultDeclaration || kind == CstKind::Error;
}

int HexValue(char value)
{
    if (value >= '0' && value <= '9')
        return value - '0';
    if (value >= 'a' && value <= 'f')
        return value - 'a' + 10;
    if (value >= 'A' && value <= 'F')
        return value - 'A' + 10;
    return -1;
}

void AppendUtf8(std::string& output, std::uint32_t scalar)
{
    if (scalar <= 0x7fU)
        output.push_back(static_cast<char>(scalar));
    else if (scalar <= 0x7ffU)
    {
        output.push_back(static_cast<char>(0xc0U | (scalar >> 6U)));
        output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
    }
    else if (scalar <= 0xffffU)
    {
        output.push_back(static_cast<char>(0xe0U | (scalar >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3fU)));
        output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
    }
    else
    {
        output.push_back(static_cast<char>(0xf0U | (scalar >> 18U)));
        output.push_back(static_cast<char>(0x80U | ((scalar >> 12U) & 0x3fU)));
        output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3fU)));
        output.push_back(static_cast<char>(0x80U | (scalar & 0x3fU)));
    }
}

std::optional<std::string> CookString(std::string_view raw)
{
    if (raw.size() < 2 || raw.front() != '"' || raw.back() != '"')
        return std::nullopt;
    std::string value;
    for (std::size_t index = 1; index + 1 < raw.size(); ++index)
    {
        const unsigned char character = static_cast<unsigned char>(raw[index]);
        if (raw[index] != '\\')
        {
            if (character < 0x20U)
                return std::nullopt;
            value.push_back(raw[index]);
            continue;
        }
        if (++index + 1 >= raw.size())
            return std::nullopt;
        const char escaped = raw[index];
        switch (escaped)
        {
        case '"':
            value.push_back('"');
            break;
        case '\\':
            value.push_back('\\');
            break;
        case '/':
            value.push_back('/');
            break;
        case 'b':
            value.push_back('\b');
            break;
        case 'f':
            value.push_back('\f');
            break;
        case 'n':
            value.push_back('\n');
            break;
        case 'r':
            value.push_back('\r');
            break;
        case 't':
            value.push_back('\t');
            break;
        case 'x':
        case 'u':
        case 'U':
        {
            const std::size_t digitCount = escaped == 'x' ? 2 : escaped == 'u' ? 4 : 8;
            if (raw.size() - index - 2 < digitCount)
                return std::nullopt;
            std::uint32_t scalar = 0;
            for (std::size_t digit = 0; digit < digitCount; ++digit)
            {
                const int valueOfDigit = HexValue(raw[++index]);
                if (valueOfDigit < 0)
                    return std::nullopt;
                scalar = (scalar << 4U) | static_cast<std::uint32_t>(valueOfDigit);
            }
            if (scalar > 0x10ffffU || (scalar >= 0xd800U && scalar <= 0xdfffU))
                return std::nullopt;
            AppendUtf8(value, scalar);
            break;
        }
        default:
            return std::nullopt;
        }
    }
    return value;
}

class Builder
{
public:
    Builder(
        const lexer::Source& source, const std::vector<lexer::Token>& tokens,
        const std::vector<Diagnostic>& diagnostics, CheckedBudget& budget
    )
        : m_source(source), m_tokens(tokens), m_diagnostics(diagnostics), m_budget(budget)
    {
    }

    Ast Build(const CstNode& root)
    {
        Ast ast;
        for (const auto& child : root.children)
        {
            if (!IsDeclarationNode(child.kind))
                continue;
            if (child.kind != CstKind::Error)
            {
                if (const auto failure = m_budget.Charge(
                        BudgetResource::Declarations, 1, "maximum declaration count exceeded", child.span
                    ))
                {
                    m_limitError = *failure;
                    break;
                }
            }
            ast.declarations.push_back(BuildDeclaration(child));
        }
        return ast;
    }

    std::optional<Diagnostic> LimitError() const
    {
        return m_limitError;
    }

    std::optional<Diagnostic> IdentifierLimitError() const
    {
        for (const auto& token : m_tokens)
        {
            if (token.kind == lexer::TokenKind::Identifier)
            {
                if (const auto failure = m_budget.Check(
                        BudgetResource::IdentifierBytes, token.span.length, "maximum identifier size exceeded",
                        token.span
                    ))
                    return failure;
            }
        }
        return std::nullopt;
    }

    std::vector<Diagnostic> ErrorsFor(SourceSpan span) const
    {
        std::vector<Diagnostic> errors;
        const std::size_t end = span.offset + span.length;
        for (const auto& diagnostic : m_diagnostics)
        {
            if (diagnostic.span.offset >= span.offset
                && (diagnostic.span.offset < end || (span.length == 0 && diagnostic.span.offset == span.offset)
                    || (diagnostic.span.length == 0 && diagnostic.span.offset == end)))
            {
                errors.push_back(diagnostic);
            }
        }
        return errors;
    }

private:
    std::vector<std::size_t> DirectTokenIndices(const CstNode& node) const
    {
        std::vector<std::size_t> indices;
        for (const auto& child : node.children)
        {
            if (child.kind == CstKind::Token && child.tokenIndex < m_tokens.size()
                && !lexer::IsTrivia(m_tokens[child.tokenIndex].kind)
                && m_tokens[child.tokenIndex].kind != lexer::TokenKind::End)
            {
                indices.push_back(child.tokenIndex);
            }
        }
        return indices;
    }

    std::string_view TextAt(std::size_t tokenIndex) const
    {
        if (tokenIndex >= m_tokens.size())
            return {};
        return lexer::RawText(m_tokens[tokenIndex], m_source);
    }

    std::string FirstDirectIdentifier(const CstNode& node, std::size_t skip = 0) const
    {
        for (const std::size_t index : DirectTokenIndices(node))
        {
            if (m_tokens[index].kind != lexer::TokenKind::Identifier)
                continue;
            if (skip != 0)
            {
                --skip;
                continue;
            }
            return std::string(TextAt(index));
        }
        return {};
    }

    SourceSpan FirstDirectIdentifierSpan(const CstNode& node, std::size_t skip = 0) const
    {
        for (const std::size_t index : DirectTokenIndices(node))
        {
            if (m_tokens[index].kind != lexer::TokenKind::Identifier)
                continue;
            if (skip != 0)
            {
                --skip;
                continue;
            }
            return m_tokens[index].span;
        }
        return {};
    }

    void AppendErrors(std::vector<Diagnostic>& destination, SourceSpan span) const
    {
        auto errors = ErrorsFor(span);
        destination.insert(destination.end(), errors.begin(), errors.end());
    }

    Declaration BuildDeclaration(const CstNode& node) const
    {
        Declaration declaration;
        declaration.span = node.span;
        switch (node.kind)
        {
        case CstKind::ConstDeclaration:
            declaration.kind = DeclarationKind::Constant;
            break;
        case CstKind::StructDeclaration:
            declaration.kind = DeclarationKind::Struct;
            break;
        case CstKind::TypeDeclaration:
            declaration.kind = DeclarationKind::Type;
            break;
        case CstKind::EnumDeclaration:
            declaration.kind = DeclarationKind::Enum;
            break;
        case CstKind::DefaultDeclaration:
            declaration.kind = DeclarationKind::Default;
            break;
        default:
            declaration.kind = DeclarationKind::Invalid;
            break;
        }
        declaration.name = FirstDirectIdentifier(node);
        declaration.nameSpan = FirstDirectIdentifierSpan(node);
        AppendErrors(declaration.errors, declaration.span);
        if (node.recovered && declaration.errors.empty())
        {
            declaration.errors.push_back(Diagnostic{ErrorCode::Syntax, node.span, "malformed declaration", {}});
        }

        if (node.kind == CstKind::ConstDeclaration)
        {
            for (const auto& child : node.children)
            {
                if (IsTypeNode(child.kind) && child.kind != CstKind::Error)
                {
                    declaration.type = BuildType(child);
                }
                else if (IsValueNode(child.kind))
                    declaration.values.push_back(BuildValue(child));
            }
        }
        else if (node.kind == CstKind::TypeDeclaration)
        {
            for (const auto& child : node.children)
            {
                if (IsTypeNode(child.kind))
                {
                    declaration.type = BuildType(child);
                    break;
                }
            }
        }
        else if (node.kind == CstKind::StructDeclaration)
        {
            for (const auto& child : node.children)
            {
                if (child.kind == CstKind::StructField)
                    declaration.fields.push_back(BuildField(child));
            }
        }
        else if (node.kind == CstKind::EnumDeclaration)
        {
            std::size_t identifierIndex = 0;
            for (const std::size_t index : DirectTokenIndices(node))
            {
                if (m_tokens[index].kind == lexer::TokenKind::Identifier && identifierIndex++ == 1)
                {
                    declaration.underlyingType = std::string(TextAt(index));
                    declaration.underlyingSpan = m_tokens[index].span;
                    break;
                }
            }
            for (const auto& child : node.children)
            {
                if (child.kind == CstKind::EnumMember)
                    declaration.enumMembers.push_back(BuildEnumMember(child));
            }
        }
        return declaration;
    }

    Field BuildField(const CstNode& node) const
    {
        Field field;
        field.name = FirstDirectIdentifier(node);
        field.span = node.span;
        field.nameSpan = FirstDirectIdentifierSpan(node);
        AppendErrors(field.errors, node.span);
        for (const auto& child : node.children)
        {
            if (IsTypeNode(child.kind))
                field.type = BuildType(child);
            else if (IsValueNode(child.kind))
                field.defaultValue = BuildValue(child);
        }
        return field;
    }

    EnumMember BuildEnumMember(const CstNode& node) const
    {
        EnumMember member;
        member.name = FirstDirectIdentifier(node);
        member.span = node.span;
        member.nameSpan = FirstDirectIdentifierSpan(node);
        AppendErrors(member.errors, node.span);
        for (const auto& child : node.children)
        {
            if (child.kind == CstKind::LiteralValue || child.kind == CstKind::Error)
            {
                member.value = BuildValue(child);
                break;
            }
        }
        return member;
    }

    TypeExpr BuildType(const CstNode& node) const
    {
        TypeExpr type;
        type.span = node.span;
        AppendErrors(type.errors, node.span);
        switch (node.kind)
        {
        case CstKind::TypeExpression:
        {
            for (const auto& child : node.children)
            {
                if (IsTypeNode(child.kind))
                {
                    type = BuildType(child);
                    type.span = node.span;
                    return type;
                }
            }
            type.kind = TypeExprKind::Invalid;
            return type;
        }
        case CstKind::NamedType:
            type.kind = TypeExprKind::Named;
            for (const std::size_t index : DirectTokenIndices(node))
            {
                if (m_tokens[index].kind == lexer::TokenKind::Identifier
                    || m_tokens[index].kind == lexer::TokenKind::NullKeyword)
                {
                    type.name = std::string(TextAt(index));
                    break;
                }
            }
            for (const auto& child : node.children)
            {
                if (IsTypeNode(child.kind))
                    type.arguments.push_back(BuildType(child));
            }
            return type;
        case CstKind::ArrayType:
            type.kind = TypeExprKind::Array;
            type.name = "array";
            break;
        case CstKind::MapType:
            type.kind = TypeExprKind::Map;
            type.name = "map";
            break;
        case CstKind::TupleType:
            type.kind = TypeExprKind::Tuple;
            type.name = "tuple";
            break;
        case CstKind::OptionalType:
            type.kind = TypeExprKind::Optional;
            type.name = "optional";
            break;
        case CstKind::UnionType:
            type.kind = TypeExprKind::Union;
            type.name = "union";
            break;
        case CstKind::Error:
            type.kind = TypeExprKind::Invalid;
            break;
        default:
            type.kind = TypeExprKind::Invalid;
            break;
        }
        for (const auto& child : node.children)
        {
            if (IsTypeNode(child.kind))
                type.arguments.push_back(BuildType(child));
        }
        return type;
    }

    Value BuildValue(const CstNode& node) const
    {
        Value value;
        value.span = node.span;
        value.rawLexeme = std::string(m_source.Slice(node.span));
        AppendErrors(value.errors, node.span);
        if (node.recovered && value.errors.empty())
        {
            value.errors.push_back(Diagnostic{ErrorCode::Syntax, node.span, "malformed value", {}});
        }

        if (node.kind == CstKind::Error)
        {
            value.kind = ValueKind::Invalid;
            return value;
        }
        if (node.kind == CstKind::LiteralValue)
        {
            const auto indices = DirectTokenIndices(node);
            if (indices.empty())
                return value;
            const auto& token = m_tokens[indices.front()];
            switch (token.kind)
            {
            case lexer::TokenKind::NullKeyword:
                value.kind = ValueKind::Null;
                break;
            case lexer::TokenKind::TrueKeyword:
                value.kind = ValueKind::Boolean;
                value.boolean = true;
                break;
            case lexer::TokenKind::FalseKeyword:
                value.kind = ValueKind::Boolean;
                value.boolean = false;
                break;
            case lexer::TokenKind::String:
                value.kind = ValueKind::String;
                if (!token.malformed)
                {
                    if (const auto cooked = CookString(lexer::RawText(token, m_source)))
                    {
                        value.cookedString = *cooked;
                        value.hasCookedString = true;
                    }
                }
                break;
            case lexer::TokenKind::Number:
                value.kind = ValueKind::Number;
                break;
            default:
                value.kind = ValueKind::Invalid;
                break;
            }
            value.rawLexeme = std::string(lexer::RawText(token, m_source));
            return value;
        }
        if (node.kind == CstKind::ReferenceValue)
        {
            value.kind = ValueKind::Reference;
            const auto indices = DirectTokenIndices(node);
            if (!indices.empty())
            {
                value.name = std::string(TextAt(indices.front()));
                value.references.push_back(value.name);
                value.rawLexeme = value.name;
            }
            return value;
        }
        if (node.kind == CstKind::ArrayValue)
        {
            value.kind = ValueKind::Array;
            for (const auto& child : node.children)
            {
                if (IsValueNode(child.kind))
                    value.children.push_back(BuildValue(child));
            }
            return value;
        }
        if (node.kind == CstKind::ObjectValue || node.kind == CstKind::StructValue)
        {
            value.kind = node.kind == CstKind::StructValue ? ValueKind::StructInstantiation : ValueKind::Object;
            const auto tokens = DirectTokenIndices(node);
            if (node.kind == CstKind::StructValue)
            {
                for (const std::size_t index : tokens)
                {
                    if (m_tokens[index].kind == lexer::TokenKind::Identifier)
                    {
                        value.name = std::string(TextAt(index));
                        break;
                    }
                }
                value.forced = std::any_of(
                    tokens.begin(), tokens.end(), [&](std::size_t index) { return TextAt(index) == "!"; }
                );
            }
            for (const auto& child : node.children)
            {
                if (child.kind != CstKind::Entry && child.kind != CstKind::Error)
                    continue;
                if (child.kind == CstKind::Error)
                {
                    value.children.push_back(BuildValue(child));
                    value.keys.emplace_back();
                    value.entries.push_back(Entry{{}, child.span, child.span, false, true, value.children.size() - 1});
                    continue;
                }
                Entry entry;
                entry.span = child.span;
                const auto keyTokens = DirectTokenIndices(child);
                if (!keyTokens.empty())
                {
                    const auto& keyToken = m_tokens[keyTokens.front()];
                    entry.keySpan = keyToken.span;
                    entry.stringKey = keyToken.kind == lexer::TokenKind::String;
                    if (entry.stringKey)
                    {
                        const auto cooked
                            = keyToken.malformed ? std::optional<std::string>{} : CookString(TextAt(keyTokens.front()));
                        entry.key = cooked.value_or(std::string(TextAt(keyTokens.front())));
                    }
                    else
                        entry.key = std::string(TextAt(keyTokens.front()));
                }
                const CstNode* childValue = nullptr;
                for (const auto& entryChild : child.children)
                {
                    if (IsValueNode(entryChild.kind))
                    {
                        childValue = &entryChild;
                        break;
                    }
                }
                if (childValue == nullptr)
                {
                    entry.malformed = true;
                    value.children.push_back(Value{});
                }
                else
                    value.children.push_back(BuildValue(*childValue));
                value.keys.push_back(entry.key);
                entry.valueIndex = value.children.size() - 1;
                entry.malformed = entry.malformed || child.recovered;
                value.entries.push_back(std::move(entry));
            }
            return value;
        }
        value.kind = ValueKind::Invalid;
        return value;
    }

    const lexer::Source& m_source;
    const std::vector<lexer::Token>& m_tokens;
    const std::vector<Diagnostic>& m_diagnostics;
    CheckedBudget& m_budget;
    std::optional<Diagnostic> m_limitError;
};

} // namespace

BuildResult AstBuilder::Build(
    const parser::CstNode& root, const lexer::Source& source, const std::vector<lexer::Token>& tokens,
    const std::vector<Diagnostic>& diagnostics, CheckedBudget& budget
)
{
    Builder builder(source, tokens, diagnostics, budget);
    BuildResult result;
    if (const auto identifierError = builder.IdentifierLimitError())
    {
        result.limitError = identifierError;
        return result;
    }
    result.ast = builder.Build(root);
    result.limitError = builder.LimitError();
    return result;
}

} // namespace tlps::detail::ast
