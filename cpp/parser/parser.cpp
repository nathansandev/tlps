#include "parser/parser.hpp"

#include "parser/recovery.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace tlps::detail::parser
{
namespace
{

std::string_view KindName(lexer::TokenKind kind)
{
    switch (kind)
    {
    case lexer::TokenKind::Whitespace:
        return "whitespace";
    case lexer::TokenKind::LineComment:
        return "line comment";
    case lexer::TokenKind::BlockComment:
        return "block comment";
    case lexer::TokenKind::Identifier:
        return "identifier";
    case lexer::TokenKind::ConstKeyword:
        return "const";
    case lexer::TokenKind::StructKeyword:
        return "struct";
    case lexer::TokenKind::TypeKeyword:
        return "type";
    case lexer::TokenKind::EnumKeyword:
        return "enum";
    case lexer::TokenKind::DefaultKeyword:
        return "default";
    case lexer::TokenKind::TrueKeyword:
        return "true";
    case lexer::TokenKind::FalseKeyword:
        return "false";
    case lexer::TokenKind::NullKeyword:
        return "null";
    case lexer::TokenKind::Number:
        return "number";
    case lexer::TokenKind::String:
        return "string";
    case lexer::TokenKind::Punctuation:
        return "punctuation";
    case lexer::TokenKind::InvalidUtf8:
        return "invalid UTF-8";
    case lexer::TokenKind::Illegal:
        return "illegal token";
    case lexer::TokenKind::End:
        return "end of input";
    }
    return "token";
}

std::string_view DeclarationExpected()
{
    return "const, struct, type, enum, or default declaration";
}

} // namespace

Parser::Parser(const lexer::Source& source, const std::vector<lexer::Token>& tokens, CheckedBudget& budget)
    : m_source(source), m_tokens(tokens), m_budget(budget)
{
}

CstParseResult Parser::Parse()
{
    CstNode root;
    root.kind = CstKind::Document;
    while (!m_tokens.empty())
    {
        TakeTrivia(root);
        if (AtEnd())
        {
            TakeToken(root);
            break;
        }
        if (AtDeclarationStart())
        {
            root.children.push_back(ParseDeclaration());
        }
        else
        {
            Recover(
                root, RecoveryPoint::Declaration,
                "expected " + std::string(DeclarationExpected()) + ", got " + TokenName(Current()), 0, true
            );
        }
    }
    Finish(root, 0);
    root.span = m_source.Span(0, m_source.Text().size());
    m_result.root = std::move(root);
    return std::move(m_result);
}

CstNode Parser::ParseDeclaration()
{
    switch (Current().kind)
    {
    case lexer::TokenKind::ConstKeyword:
        return ParseConstantDeclaration();
    case lexer::TokenKind::StructKeyword:
        return ParseStructDeclaration();
    case lexer::TokenKind::TypeKeyword:
        return ParseTypeDeclaration();
    case lexer::TokenKind::EnumKeyword:
        return ParseEnumDeclaration();
    case lexer::TokenKind::DefaultKeyword:
        return ParseDefaultDeclaration();
    default:
    {
        CstNode node;
        node.kind = CstKind::Error;
        Recover(
            node, RecoveryPoint::Declaration,
            "expected " + std::string(DeclarationExpected()) + ", got " + TokenName(Current()), 0, true
        );
        Finish(node, CurrentSpan().offset);
        return node;
    }
    }
}

CstNode Parser::ParseConstantDeclaration()
{
    CstNode node;
    node.kind = CstKind::ConstDeclaration;
    const std::size_t fallback = CurrentSpan().offset;
    TakeToken(node);
    ExpectKind(node, lexer::TokenKind::Identifier, "identifier");
    if (TakeIfText(node, ":"))
        node.children.push_back(ParseTypeExpression(1));
    ExpectText(node, "=");
    node.children.push_back(ParseValue(0));
    TakeIfText(node, ";");
    if (!AtEnd() && !AtDeclarationStart() && !AtText("}"))
    {
        Recover(node, RecoveryPoint::Declaration, "unexpected tokens after constant value", 0, true);
    }
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseStructDeclaration()
{
    CstNode node;
    node.kind = CstKind::StructDeclaration;
    const std::size_t fallback = CurrentSpan().offset;
    TakeToken(node);
    ExpectKind(node, lexer::TokenKind::Identifier, "identifier");
    ExpectText(node, "{");
    while (!AtEnd() && !AtText("}") && !AtDeclarationStart())
    {
        if (TakeIfText(node, ";"))
            continue;
        if (AtKind(lexer::TokenKind::Identifier))
        {
            CstNode field = ParseStructField();
            if (AtText(";"))
                TakeIfText(field, ";");
            node.children.push_back(std::move(field));
            if (!AtEnd() && !AtText("}") && !AtDeclarationStart() && !AtKind(lexer::TokenKind::Identifier))
            {
                Recover(node, RecoveryPoint::StructFieldBoundary, "expected struct field, ';', or '}'", 0, true);
            }
            continue;
        }
        Recover(node, RecoveryPoint::StructFieldBoundary, "expected struct field name", 0, true);
    }
    ExpectText(node, "}");
    TakeIfText(node, ";");
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseTypeDeclaration()
{
    CstNode node;
    node.kind = CstKind::TypeDeclaration;
    const std::size_t fallback = CurrentSpan().offset;
    TakeToken(node);
    ExpectKind(node, lexer::TokenKind::Identifier, "identifier");
    ExpectText(node, "=");
    node.children.push_back(ParseTypeExpression(1));
    TakeIfText(node, ";");
    if (!AtEnd() && !AtDeclarationStart() && !AtText("}"))
    {
        Recover(node, RecoveryPoint::Declaration, "unexpected tokens after type expression", 0, true);
    }
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseEnumDeclaration()
{
    CstNode node;
    node.kind = CstKind::EnumDeclaration;
    const std::size_t fallback = CurrentSpan().offset;
    TakeToken(node);
    ExpectKind(node, lexer::TokenKind::Identifier, "identifier");
    ExpectText(node, ":");
    if (AtKind(lexer::TokenKind::Identifier))
    {
        const std::string_view underlying = CurrentText();
        static constexpr std::string_view k_integerTypes[]
            = {"int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64"};
        const bool supported = underlying == "string"
                               || std::find(std::begin(k_integerTypes), std::end(k_integerTypes), underlying)
                                      != std::end(k_integerTypes);
        if (!supported)
            AddError(node, "expected enum underlying type", CurrentSpan());
        TakeToken(node);
    }
    else
        ExpectKind(node, lexer::TokenKind::Identifier, "enum underlying type");
    ExpectText(node, "{");
    while (!AtEnd() && !AtText("}") && (!AtDeclarationStart() || AtKind(lexer::TokenKind::DefaultKeyword)))
    {
        if (TakeIfText(node, ";"))
            continue;
        if (AtKind(lexer::TokenKind::Identifier))
        {
            CstNode member = ParseEnumMember();
            if (AtText(";"))
                TakeIfText(member, ";");
            node.children.push_back(std::move(member));
            if (!AtEnd() && !AtText("}") && !AtDeclarationStart() && !AtKind(lexer::TokenKind::Identifier))
            {
                Recover(node, RecoveryPoint::EnumMemberBoundary, "enum members require semicolon terminators", 0, true);
            }
            continue;
        }
        Recover(node, RecoveryPoint::EnumMemberBoundary, "expected enum member name", 0, true);
    }
    ExpectText(node, "}");
    TakeIfText(node, ";");
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseDefaultDeclaration()
{
    CstNode node;
    node.kind = CstKind::DefaultDeclaration;
    const std::size_t fallback = CurrentSpan().offset;
    TakeToken(node);
    ExpectKind(node, lexer::TokenKind::Identifier, "identifier");
    TakeIfText(node, ";");
    if (!AtEnd() && !AtDeclarationStart() && !AtText("}"))
    {
        Recover(node, RecoveryPoint::Declaration, "unexpected tokens after default selector", 0, true);
    }
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseTypeExpression(std::size_t depth)
{
    CstNode expression;
    expression.kind = CstKind::TypeExpression;
    const std::size_t fallback = CurrentSpan().offset;
    if (const auto failure
        = m_budget.Check(BudgetResource::TypeDepth, depth, "maximum type expression depth exceeded", CurrentSpan()))
    {
        AddError(expression, failure->message, failure->span, failure->code);
        expression.recovered = true;
        Recover(expression, RecoveryPoint::Delimiter, "maximum type expression depth exceeded", '>', true);
        Finish(expression, fallback);
        return expression;
    }

    CstNode first = ParseTypePrimary(depth);
    if (AtText("|"))
    {
        CstNode unionType;
        unionType.kind = CstKind::UnionType;
        unionType.children.push_back(std::move(first));
        while (TakeIfText(unionType, "|"))
        {
            unionType.children.push_back(ParseTypePrimary(depth + 1));
        }
        Finish(unionType, fallback);
        expression.children.push_back(std::move(unionType));
    }
    else
        expression.children.push_back(std::move(first));
    Finish(expression, fallback);
    return expression;
}

CstNode Parser::ParseTypePrimary(std::size_t depth)
{
    CstNode node;
    const std::size_t fallback = CurrentSpan().offset;
    if (Current().kind == lexer::TokenKind::NullKeyword)
    {
        node.kind = CstKind::NamedType;
        TakeToken(node);
        Finish(node, fallback);
        return node;
    }
    if (!AtKind(lexer::TokenKind::Identifier))
    {
        node.kind = CstKind::Error;
        node.recovered = true;
        AddError(node, "expected type name, got " + TokenName(Current()), CurrentSpan());
        if (!AtEnd() && !AtDeclarationStart() && !AtText("=") && !AtText(";") && !AtText("}") && !AtText(","))
        {
            Recover(node, RecoveryPoint::Delimiter, "expected type name", '>', true);
        }
        else
            AddMissing(node, "type name");
        Finish(node, fallback);
        return node;
    }

    const std::string_view name = CurrentText();
    if (name != "array" && name != "map" && name != "tuple" && name != "optional")
    {
        node.kind = CstKind::NamedType;
        TakeToken(node);
        if (AtText("<"))
        {
            ExpectText(node, "<");
            if (IsTypeStart())
            {
                node.children.push_back(ParseTypeExpression(depth + 1));
                while (TakeIfText(node, ","))
                {
                    if (!IsTypeStart())
                    {
                        AddMissing(node, "type expression");
                        break;
                    }
                    node.children.push_back(ParseTypeExpression(depth + 1));
                }
            }
            else
                AddMissing(node, "type expression");
            ExpectText(node, ">");
        }
        Finish(node, fallback);
        return node;
    }

    node.kind = name == "array"   ? CstKind::ArrayType
                : name == "map"   ? CstKind::MapType
                : name == "tuple" ? CstKind::TupleType
                                  : CstKind::OptionalType;
    TakeToken(node);
    ExpectText(node, "<");
    if (IsTypeStart())
    {
        node.children.push_back(ParseTypeExpression(depth + 1));
        while (TakeIfText(node, ","))
        {
            if (node.kind == CstKind::TupleType && AtText(">"))
                break;
            if (!IsTypeStart())
            {
                AddMissing(node, "type expression");
                break;
            }
            node.children.push_back(ParseTypeExpression(depth + 1));
        }
    }
    else
        AddMissing(node, "type expression");
    ExpectText(node, ">");
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseValue(std::size_t depth)
{
    const std::size_t fallback = CurrentSpan().offset;
    if (const auto failure
        = m_budget.Check(BudgetResource::ValueDepth, depth + 1, "maximum value depth exceeded", CurrentSpan()))
    {
        CstNode error;
        error.kind = CstKind::Error;
        error.recovered = true;
        AddError(error, failure->message, failure->span, failure->code);
        Recover(error, RecoveryPoint::ValueBoundary, "maximum value depth exceeded", 0, true);
        Finish(error, fallback);
        return error;
    }
    if (AtText("["))
        return ParseArrayValue(depth + 1);
    if (AtText("{"))
        return ParseObjectValue(depth + 1, false, CstNode::k_noToken);
    if (AtKind(lexer::TokenKind::String) || AtKind(lexer::TokenKind::Number) || AtKind(lexer::TokenKind::TrueKeyword)
        || AtKind(lexer::TokenKind::FalseKeyword) || AtKind(lexer::TokenKind::NullKeyword))
    {
        CstNode node;
        node.kind = CstKind::LiteralValue;
        TakeToken(node);
        Finish(node, fallback);
        return node;
    }
    if (AtKind(lexer::TokenKind::Identifier))
    {
        const std::size_t nameToken = CurrentIndex();
        std::size_t next = nameToken + 1;
        while (next < m_tokens.size() && lexer::IsTrivia(m_tokens[next].kind))
            ++next;
        const bool forced = next < m_tokens.size() && lexer::RawText(m_tokens[next], m_source) == "!";
        if (forced)
            ++next;
        while (next < m_tokens.size() && lexer::IsTrivia(m_tokens[next].kind))
            ++next;
        if (next < m_tokens.size() && lexer::RawText(m_tokens[next], m_source) == "{")
        {
            return ParseObjectValue(depth + 1, true, nameToken);
        }
        CstNode node;
        node.kind = CstKind::ReferenceValue;
        TakeToken(node);
        Finish(node, fallback);
        return node;
    }

    CstNode node;
    node.kind = CstKind::Error;
    node.recovered = true;
    AddError(node, "expected literal value, got " + TokenName(Current()), CurrentSpan());
    if (AtEnd() || AtText(",") || AtText("]") || AtText("}"))
    {
        AddMissing(node, "value");
    }
    else
    {
        Recover(node, RecoveryPoint::ValueBoundary, "expected literal value", 0, true);
    }
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseArrayValue(std::size_t depth)
{
    CstNode node;
    node.kind = CstKind::ArrayValue;
    const std::size_t fallback = CurrentSpan().offset;
    TakeToken(node);
    while (!AtEnd() && !AtText("]") && !AtDeclarationStart())
    {
        if (AtText(","))
        {
            CstNode error;
            error.kind = CstKind::Error;
            error.recovered = true;
            AddError(error, "expected value before ','", CurrentSpan());
            TakeToken(error);
            Finish(error, CurrentSpan().offset);
            node.children.push_back(std::move(error));
            continue;
        }
        node.children.push_back(ParseValue(depth));
        if (TakeIfText(node, ","))
        {
            if (AtText("]"))
                break;
            continue;
        }
        if (AtText("]") || AtEnd() || AtDeclarationStart())
            break;
        AddMissing(node, "',' or ']' ");
        if (!IsValueStart())
        {
            Recover(node, RecoveryPoint::ValueBoundary, "expected ',' or ']' after array value", 0, true);
        }
    }
    ExpectText(node, "]");
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseObjectValue(std::size_t depth, bool structValue, std::size_t nameToken)
{
    CstNode node;
    node.kind = structValue ? CstKind::StructValue : CstKind::ObjectValue;
    const std::size_t fallback = CurrentSpan().offset;
    if (structValue)
    {
        if (nameToken != CstNode::k_noToken && nameToken == CurrentIndex())
            TakeToken(node);
        static_cast<void>(TakeIfText(node, "!"));
        ExpectText(node, "{");
    }
    else
        TakeToken(node);

    while (!AtEnd() && !AtText("}") && (!AtDeclarationStart() || AtKind(lexer::TokenKind::DefaultKeyword)))
    {
        if (AtText(","))
        {
            CstNode error;
            error.kind = CstKind::Error;
            error.recovered = true;
            AddError(error, "expected object entry before ','", CurrentSpan());
            TakeToken(error);
            Finish(error, CurrentSpan().offset);
            node.children.push_back(std::move(error));
            continue;
        }
        node.children.push_back(ParseEntry(depth, structValue));
        if (TakeIfText(node, ","))
        {
            if (AtText("}"))
                break;
            continue;
        }
        if (AtText("}") || AtEnd() || (AtDeclarationStart() && !AtKind(lexer::TokenKind::DefaultKeyword)))
            break;
        if (IsEntryKey())
        {
            AddMissing(node, "','");
            continue;
        }
        Recover(node, RecoveryPoint::ObjectEntryBoundary, "expected ',' or '}' after object entry", 0, true);
    }
    ExpectText(node, "}");
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseEntry(std::size_t depth, bool structValue)
{
    CstNode node;
    node.kind = CstKind::Entry;
    const std::size_t fallback = CurrentSpan().offset;
    if (IsEntryKey())
        TakeToken(node);
    else
    {
        node.recovered = true;
        if (AtEnd() || AtText(",") || AtText("}"))
        {
            AddError(node, "expected map key, got " + TokenName(Current()), CurrentSpan());
            AddMissing(node, "map key");
        }
        else
        {
            Recover(node, RecoveryPoint::ObjectEntryBoundary, "expected map key, got " + TokenName(Current()), 0, true);
        }
        Finish(node, fallback);
        return node;
    }
    ExpectText(node, structValue ? "=" : ":");
    node.children.push_back(ParseValue(depth));
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseStructField()
{
    CstNode node;
    node.kind = CstKind::StructField;
    const std::size_t fallback = CurrentSpan().offset;
    ExpectKind(node, lexer::TokenKind::Identifier, "field name");
    bool hasType = false;
    bool hasValue = false;
    if (TakeIfText(node, ":"))
    {
        hasType = true;
        node.children.push_back(ParseTypeExpression(1));
    }
    if (TakeIfText(node, "="))
    {
        hasValue = true;
        node.children.push_back(ParseValue(0));
    }
    if (!hasType && !hasValue)
    {
        node.recovered = true;
        AddError(node, "struct field must have a type or default", CurrentSpan());
    }
    Finish(node, fallback);
    return node;
}

CstNode Parser::ParseEnumMember()
{
    CstNode node;
    node.kind = CstKind::EnumMember;
    const std::size_t fallback = CurrentSpan().offset;
    ExpectKind(node, lexer::TokenKind::Identifier, "enum member name");
    ExpectText(node, "=");
    if (AtKind(lexer::TokenKind::String) || AtKind(lexer::TokenKind::Number))
    {
        CstNode literal;
        literal.kind = CstKind::LiteralValue;
        TakeToken(literal);
        Finish(literal, CurrentSpan().offset);
        node.children.push_back(std::move(literal));
    }
    else
    {
        node.recovered = true;
        AddError(node, "expected enum string or number literal", CurrentSpan());
        if (AtEnd() || AtText(";") || AtText("}"))
            AddMissing(node, "enum literal");
        else
            Recover(node, RecoveryPoint::EnumMemberBoundary, "expected enum literal", 0, true);
    }
    Finish(node, fallback);
    return node;
}

std::size_t Parser::CurrentIndex() const
{
    std::size_t index = m_cursor;
    while (index < m_tokens.size() && lexer::IsTrivia(m_tokens[index].kind))
        ++index;
    if (index >= m_tokens.size() && !m_tokens.empty())
        return m_tokens.size() - 1;
    return index;
}

const lexer::Token& Parser::Current() const
{
    static const lexer::Token k_end{lexer::TokenKind::End, SourceSpan{}, false};
    const std::size_t index = CurrentIndex();
    return index < m_tokens.size() ? m_tokens[index] : k_end;
}

std::string_view Parser::CurrentText() const
{
    return lexer::RawText(Current(), m_source);
}

bool Parser::AtEnd() const
{
    return Current().kind == lexer::TokenKind::End;
}

bool Parser::AtText(std::string_view text) const
{
    return CurrentText() == text;
}

bool Parser::AtKind(lexer::TokenKind kind) const
{
    return Current().kind == kind;
}

bool Parser::AtDeclarationStart() const
{
    return lexer::IsDeclarationKeyword(Current().kind);
}

void Parser::TakeTrivia(CstNode& parent)
{
    while (m_cursor < m_tokens.size() && lexer::IsTrivia(m_tokens[m_cursor].kind))
    {
        CstNode leaf;
        leaf.kind = CstKind::Token;
        leaf.span = m_tokens[m_cursor].span;
        leaf.tokenIndex = m_cursor;
        parent.children.push_back(std::move(leaf));
        ++m_cursor;
    }
}

bool Parser::TakeToken(CstNode& parent)
{
    TakeTrivia(parent);
    if (m_cursor >= m_tokens.size())
        return false;
    CstNode leaf;
    leaf.kind = CstKind::Token;
    leaf.span = m_tokens[m_cursor].span;
    leaf.tokenIndex = m_cursor;
    parent.children.push_back(std::move(leaf));
    ++m_cursor;
    return true;
}

bool Parser::TakeIfText(CstNode& parent, std::string_view text)
{
    if (!AtText(text))
        return false;
    return TakeToken(parent);
}

bool Parser::TakeIfKind(CstNode& parent, lexer::TokenKind kind)
{
    if (!AtKind(kind))
        return false;
    return TakeToken(parent);
}

void Parser::ExpectText(CstNode& parent, std::string text)
{
    if (!TakeIfText(parent, text))
        AddMissing(parent, std::move(text));
}

void Parser::ExpectKind(CstNode& parent, lexer::TokenKind kind, std::string expected)
{
    if (!TakeIfKind(parent, kind))
        AddMissing(parent, std::move(expected));
}

void Parser::AddMissing(CstNode& parent, std::string expected)
{
    CstNode missing;
    missing.kind = CstKind::Missing;
    missing.span = SourceSpan{CurrentSpan().offset, 0, CurrentSpan().line, CurrentSpan().column};
    missing.expected = expected;
    parent.children.push_back(std::move(missing));
    m_budget.AddDiagnostic(
        m_result.diagnostics, Diagnostic{ErrorCode::Syntax, CurrentSpan(), "expected " + expected, {}}
    );
    parent.recovered = true;
}

void Parser::AddError(CstNode& parent, std::string message, SourceSpan span, ErrorCode code)
{
    m_budget.AddDiagnostic(m_result.diagnostics, Diagnostic{code, span, std::move(message), {}});
    parent.recovered = true;
}

void Parser::Recover(CstNode& parent, RecoveryPoint point, std::string message, char delimiter, bool requireProgress)
{
    ++m_result.recovery.calls;
    const std::size_t first = m_cursor;
    const std::size_t significant = CurrentIndex();
    const SourceSpan startSpan = significant < m_tokens.size() ? m_tokens[significant].span : CurrentSpan();
    RecoveryResult skipped = Recovery::SkipUntil(m_source, m_tokens, first, point, delimiter, requireProgress);
    CstNode error;
    error.kind = CstKind::Error;
    error.recovered = true;
    for (std::size_t index = first; index < skipped.nextToken && index < m_tokens.size(); ++index)
    {
        CstNode leaf;
        leaf.kind = CstKind::Token;
        leaf.span = m_tokens[index].span;
        leaf.tokenIndex = index;
        error.children.push_back(std::move(leaf));
    }
    m_cursor = skipped.nextToken;
    m_result.recovery.tokensConsumed += skipped.consumedTokens;
    if (skipped.consumedTokens == 0 && skipped.synchronized)
        ++m_result.recovery.synchronizedWithoutConsumption;
    else if (skipped.consumedTokens == 0)
        ++m_result.recovery.endOfInputTerminations;
    Finish(error, startSpan.offset);
    if (error.children.empty())
    {
        error.span = SourceSpan{startSpan.offset, 0, startSpan.line, startSpan.column};
    }
    parent.children.push_back(std::move(error));
    AddError(parent, std::move(message), startSpan);
}

void Parser::Finish(CstNode& node, std::size_t fallbackOffset)
{
    if (node.children.empty())
    {
        node.span = m_source.Span(fallbackOffset, 0);
        return;
    }
    std::size_t first = m_source.Text().size();
    std::size_t last = 0;
    bool found = false;
    for (const auto& child : node.children)
    {
        if (child.kind == CstKind::Token && child.tokenIndex < m_tokens.size()
            && lexer::IsTrivia(m_tokens[child.tokenIndex].kind))
            continue;
        first = std::min(first, child.span.offset);
        last = std::max(last, child.span.offset + child.span.length);
        found = true;
    }
    if (!found)
    {
        node.span = m_source.Span(fallbackOffset, 0);
        return;
    }
    node.span = m_source.Span(first, last - first);
}

SourceSpan Parser::CurrentSpan() const
{
    const auto& token = Current();
    return token.span;
}

std::string Parser::TokenName(const lexer::Token& token) const
{
    if (token.kind == lexer::TokenKind::Identifier || token.kind == lexer::TokenKind::Number
        || token.kind == lexer::TokenKind::String || token.kind == lexer::TokenKind::Punctuation
        || token.kind == lexer::TokenKind::Illegal || token.kind == lexer::TokenKind::InvalidUtf8)
    {
        return std::string(KindName(token.kind)) + " (\"" + std::string(lexer::RawText(token, m_source)) + "\")";
    }
    return std::string(KindName(token.kind));
}

bool Parser::IsValueStart() const
{
    return AtKind(lexer::TokenKind::Identifier) || AtKind(lexer::TokenKind::String) || AtKind(lexer::TokenKind::Number)
           || AtKind(lexer::TokenKind::TrueKeyword) || AtKind(lexer::TokenKind::FalseKeyword)
           || AtKind(lexer::TokenKind::NullKeyword) || AtText("[") || AtText("{");
}

bool Parser::IsTypeStart() const
{
    return AtKind(lexer::TokenKind::Identifier) || AtKind(lexer::TokenKind::NullKeyword);
}

bool Parser::IsEntryKey() const
{
    return AtKind(lexer::TokenKind::Identifier) || AtKind(lexer::TokenKind::String);
}

} // namespace tlps::detail::parser
