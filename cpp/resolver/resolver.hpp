#ifndef TLPS_CPP_RESOLVER_RESOLVER_HPP
#define TLPS_CPP_RESOLVER_RESOLVER_HPP

#include "ast/ast.hpp"
#include "internal/storage.hpp"
#include "tlps/detail/budget.hpp"
#include "tlps/document.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace tlps::detail::resolver
{

struct ResolveResult
{
    std::shared_ptr<const Storage> storage;
    std::vector<Diagnostic> diagnostics;
};

ResolveResult
Resolve(const std::vector<ast::Declaration>& declarations, std::string_view source, CheckedBudget& budget);

} // namespace tlps::detail::resolver

#endif
