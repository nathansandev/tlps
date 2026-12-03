#ifndef TLPS_DETAIL_BUDGET_HPP
#define TLPS_DETAIL_BUDGET_HPP

#include "tlps/document.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace tlps::detail
{

enum class BudgetResource
{
    InputBytes,
    Tokens,
    Declarations,
    ValueNodes,
    TypeNodes,
    ValueDepth,
    TypeDepth,
    StringBytes,
    IdentifierBytes,
    KeyBytes,
    ArrayEntries,
    TotalArrayEntries,
    MapEntries,
    TotalMapEntries,
    StructFields,
    TotalStructFields,
    EnumMembers,
    TotalEnumMembers,
    UnionBranches,
    TotalUnionBranches,
    References,
    ValidationWork,
    UnionWork,
    DiagnosticRecords,
    RelatedSpans,
    ConversionNodes,
    NumberDigits,
    NumberExponent,
    OutputBytes,
    Count
};

class CheckedBudget
{
public:
    explicit CheckedBudget(Limits configured = {});

    std::optional<Diagnostic>
    Check(BudgetResource resource, std::size_t amount, std::string_view message, SourceSpan span = {}) const;
    std::optional<Diagnostic> CheckCombined(
        BudgetResource resource, std::size_t used, std::size_t amount, std::string_view message, SourceSpan span = {}
    ) const;
    std::optional<Diagnostic>
    Charge(BudgetResource resource, std::size_t amount, std::string_view message, SourceSpan span = {});
    std::size_t Used(BudgetResource resource) const noexcept;
    void AddDiagnostic(std::vector<Diagnostic>& output, Diagnostic diagnostic);
    bool AppendOutput(std::string& output, std::string_view text, SourceSpan span, Diagnostic& error);

    Limits limits;
    std::string path = "$";
    std::size_t depth = 0;

private:
    static constexpr std::size_t k_resourceCount = static_cast<std::size_t>(BudgetResource::Count);
    static std::size_t LimitFor(BudgetResource resource, const Limits& limits) noexcept;
    static ErrorCode CodeFor(BudgetResource resource) noexcept;

    std::array<std::size_t, k_resourceCount> m_used{};
    bool m_diagnosticLimitReported = false;
};

class PathScope
{
public:
    PathScope(CheckedBudget& budget, std::string_view segment);
    ~PathScope();

    PathScope(const PathScope&) = delete;
    PathScope& operator=(const PathScope&) = delete;

private:
    CheckedBudget& m_budget;
    std::size_t m_previousSize;
};

class DepthScope
{
public:
    DepthScope(CheckedBudget& budget, SourceSpan span, std::string_view message);
    ~DepthScope();

    bool Entered() const noexcept;
    const Diagnostic& Error() const noexcept;

    DepthScope(const DepthScope&) = delete;
    DepthScope& operator=(const DepthScope&) = delete;

private:
    CheckedBudget& m_budget;
    Diagnostic m_error;
    bool m_entered = false;
};

} // namespace tlps::detail

#endif
