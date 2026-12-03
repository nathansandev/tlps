#include "tlps/detail/budget.hpp"

#include <algorithm>
#include <utility>

namespace tlps::detail
{
namespace
{

constexpr std::size_t kMaximumRecursiveDepth = 128;

}

CheckedBudget::CheckedBudget(Limits configured) : limits(std::move(configured))
{
    limits.maxDepth = std::min(limits.maxDepth, kMaximumRecursiveDepth);
    limits.maxTypeDepth = std::min(limits.maxTypeDepth, kMaximumRecursiveDepth);
}

std::optional<Diagnostic>
CheckedBudget::Check(BudgetResource resource, std::size_t amount, std::string_view message, SourceSpan span) const
{
    if (amount <= LimitFor(resource, limits))
        return std::nullopt;
    Diagnostic error;
    error.code = CodeFor(resource);
    error.span = span;
    error.message.assign(message);
    error.path = path;
    return error;
}

std::optional<Diagnostic> CheckedBudget::CheckCombined(
    BudgetResource resource, std::size_t used, std::size_t amount, std::string_view message, SourceSpan span
) const
{
    const std::size_t limit = LimitFor(resource, limits);
    if (used <= limit && amount <= limit - used)
        return std::nullopt;
    Diagnostic error;
    error.code = CodeFor(resource);
    error.span = span;
    error.message.assign(message);
    error.path = path;
    return error;
}

std::optional<Diagnostic>
CheckedBudget::Charge(BudgetResource resource, std::size_t amount, std::string_view message, SourceSpan span)
{
    const std::size_t index = static_cast<std::size_t>(resource);
    if (index >= m_used.size())
        return Diagnostic{};
    const std::size_t limit = LimitFor(resource, limits);
    const std::size_t used = m_used[index];
    if (used > limit || amount > limit - used)
    {
        Diagnostic error;
        error.code = CodeFor(resource);
        error.span = span;
        error.message.assign(message);
        error.path = path;
        return error;
    }
    m_used[index] = used + amount;
    return std::nullopt;
}

std::size_t CheckedBudget::Used(BudgetResource resource) const noexcept
{
    const std::size_t index = static_cast<std::size_t>(resource);
    return index < m_used.size() ? m_used[index] : 0;
}

void CheckedBudget::AddDiagnostic(std::vector<Diagnostic>& output, Diagnostic diagnostic)
{
    const std::size_t limit = std::min(limits.maxDiagnostics, limits.maxDiagnosticRecords);
    std::size_t& count = m_used[static_cast<std::size_t>(BudgetResource::DiagnosticRecords)];
    if (count < limit)
    {
        if (diagnostic.related.size() > limits.maxRelatedSpans)
            diagnostic.related.resize(limits.maxRelatedSpans);
        ++count;
        output.push_back(std::move(diagnostic));
        return;
    }
    if (m_diagnosticLimitReported)
        return;
    Diagnostic truncated;
    truncated.code = ErrorCode::DiagnosticLimit;
    truncated.span = diagnostic.span;
    truncated.message = "maximum diagnostic count exceeded";
    truncated.path = diagnostic.path.empty() ? path : std::move(diagnostic.path);
    output.push_back(std::move(truncated));
    m_diagnosticLimitReported = true;
}

bool CheckedBudget::AppendOutput(std::string& output, std::string_view text, SourceSpan span, Diagnostic& error)
{
    const auto failure = Charge(BudgetResource::OutputBytes, text.size(), "maximum output size exceeded", span);
    if (failure)
    {
        error = *failure;
        return false;
    }
    output.append(text);
    return true;
}

std::size_t CheckedBudget::LimitFor(BudgetResource resource, const Limits& configured) noexcept
{
    switch (resource)
    {
    case BudgetResource::InputBytes:
        return configured.maxInputBytes;
    case BudgetResource::Tokens:
        return configured.maxTokens;
    case BudgetResource::Declarations:
        return configured.maxDeclarations;
    case BudgetResource::ValueNodes:
        return configured.maxValueNodes;
    case BudgetResource::TypeNodes:
        return configured.maxTypeNodes;
    case BudgetResource::ValueDepth:
        return configured.maxDepth;
    case BudgetResource::TypeDepth:
        return configured.maxTypeDepth;
    case BudgetResource::StringBytes:
        return configured.maxStringBytes;
    case BudgetResource::IdentifierBytes:
        return configured.maxIdentifierBytes;
    case BudgetResource::KeyBytes:
        return configured.maxKeyBytes;
    case BudgetResource::ArrayEntries:
        return configured.maxArrayEntries;
    case BudgetResource::TotalArrayEntries:
        return configured.maxTotalArrayEntries;
    case BudgetResource::MapEntries:
        return configured.maxMapEntries;
    case BudgetResource::TotalMapEntries:
        return configured.maxTotalMapEntries;
    case BudgetResource::StructFields:
        return configured.maxStructFields;
    case BudgetResource::TotalStructFields:
        return configured.maxTotalStructFields;
    case BudgetResource::EnumMembers:
        return configured.maxEnumMembers;
    case BudgetResource::TotalEnumMembers:
        return configured.maxTotalEnumMembers;
    case BudgetResource::UnionBranches:
        return configured.maxUnionBranches;
    case BudgetResource::TotalUnionBranches:
        return configured.maxTotalUnionBranches;
    case BudgetResource::References:
        return std::min(configured.maxConstReferenceWork, configured.maxReferenceWork);
    case BudgetResource::ValidationWork:
        return configured.maxValidationWork;
    case BudgetResource::UnionWork:
        return configured.maxUnionWork;
    case BudgetResource::DiagnosticRecords:
        return std::min(configured.maxDiagnostics, configured.maxDiagnosticRecords);
    case BudgetResource::RelatedSpans:
        return configured.maxRelatedSpans;
    case BudgetResource::ConversionNodes:
        return configured.maxConversionNodes;
    case BudgetResource::NumberDigits:
        return configured.maxNumberDigits;
    case BudgetResource::NumberExponent:
        return configured.maxNumberExponent;
    case BudgetResource::OutputBytes:
        return configured.maxOutputBytes;
    case BudgetResource::Count:
        return 0;
    }
    return 0;
}

ErrorCode CheckedBudget::CodeFor(BudgetResource resource) noexcept
{
    switch (resource)
    {
    case BudgetResource::Tokens:
        return ErrorCode::TokenLimit;
    case BudgetResource::ValueNodes:
    case BudgetResource::ValueDepth:
    case BudgetResource::ConversionNodes:
        return ErrorCode::ValueLimit;
    case BudgetResource::TypeNodes:
    case BudgetResource::TypeDepth:
        return ErrorCode::TypeLimit;
    case BudgetResource::ValidationWork:
        return ErrorCode::ValidationLimit;
    case BudgetResource::UnionBranches:
    case BudgetResource::TotalUnionBranches:
    case BudgetResource::UnionWork:
        return ErrorCode::UnionLimit;
    case BudgetResource::References:
        return ErrorCode::ReferenceLimit;
    case BudgetResource::DiagnosticRecords:
    case BudgetResource::RelatedSpans:
        return ErrorCode::DiagnosticLimit;
    case BudgetResource::OutputBytes:
        return ErrorCode::OutputLimit;
    case BudgetResource::InputBytes:
    case BudgetResource::Declarations:
    case BudgetResource::StringBytes:
    case BudgetResource::IdentifierBytes:
    case BudgetResource::KeyBytes:
    case BudgetResource::ArrayEntries:
    case BudgetResource::TotalArrayEntries:
    case BudgetResource::MapEntries:
    case BudgetResource::TotalMapEntries:
    case BudgetResource::StructFields:
    case BudgetResource::TotalStructFields:
    case BudgetResource::EnumMembers:
    case BudgetResource::TotalEnumMembers:
    case BudgetResource::NumberDigits:
    case BudgetResource::NumberExponent:
        return ErrorCode::InputLimit;
    case BudgetResource::Count:
        return ErrorCode::InputLimit;
    }
    return ErrorCode::InputLimit;
}

PathScope::PathScope(CheckedBudget& budget, std::string_view segment)
    : m_budget(budget), m_previousSize(budget.path.size())
{
    if (m_budget.path.empty())
        m_budget.path = "$";
    m_budget.path.push_back('/');
    for (const char character : segment)
    {
        if (character == '~')
            m_budget.path += "~0";
        else if (character == '/')
            m_budget.path += "~1";
        else
            m_budget.path.push_back(character);
    }
}

PathScope::~PathScope()
{
    m_budget.path.resize(m_previousSize);
}

DepthScope::DepthScope(CheckedBudget& budget, SourceSpan span, std::string_view message) : m_budget(budget)
{
    if (auto failure = m_budget.Check(BudgetResource::ValueDepth, m_budget.depth, message, span))
    {
        m_error = std::move(*failure);
        return;
    }
    ++m_budget.depth;
    m_entered = true;
}

DepthScope::~DepthScope()
{
    if (m_entered)
        --m_budget.depth;
}

bool DepthScope::Entered() const noexcept
{
    return m_entered;
}

const Diagnostic& DepthScope::Error() const noexcept
{
    return m_error;
}

} // namespace tlps::detail
