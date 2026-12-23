#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

struct GlobalParameter {
    std::string name;
    std::string expression; // e.g. "100.0" or "Width * 0.1"
    double value = 0.0;
    bool valid = false;
    std::string error;
};

/// A parameter as someone wants it.
struct ParameterInput {
    std::string name;
    std::string expression;

    bool operator==(const ParameterInput&) const = default;
};

/// The formula with every use of parameter `from` replaced by `to`. Ignores upper and lower case.
[[nodiscard]] std::string RenameInFormula(std::string_view formula, std::string_view from, std::string_view to);

/// Central ExprTk-backed fx Parameter Table supporting user-defined algebraic
/// equations and cross-feature parametric propagation (e.g., WallThickness = Width * 0.1).
/// Zero Qt dependencies.
class ParameterTable {
public:
    ParameterTable() = default;

    /// Adds or updates a named expression and re-evaluates dependent equations.
    /// On failure the table is left exactly as it was.
    bool SetExpression(std::string_view name, std::string_view expression, std::string* errorOut = nullptr);

    /// The same for several at once, which may refer to each other in any order.
    bool SetExpressions(const std::vector<ParameterInput>& inputs, std::string* errorOut = nullptr);

    /// Removes a parameter by name.
    bool Remove(std::string_view name);

    /// The value of a formula that may use every parameter in the table.
    [[nodiscard]] kernel::Result<double> Evaluate(std::string_view formula) const;

    /// The value of a formula for each value of `variable`, which hides a parameter of that name.
    [[nodiscard]] kernel::Result<std::vector<double>> EvaluateOver(
        std::string_view formula, const std::string& variable, const std::vector<double>& values) const;

    /// Re-evaluates every expression after the ones it depends on. Fails on unknown names
    /// and circular references. Names are case-insensitive inside expressions.
    bool EvaluateAll(std::string* errorOut = nullptr);

    [[nodiscard]] std::optional<double> GetValue(std::string_view name) const;
    [[nodiscard]] std::optional<std::string> GetExpression(std::string_view name) const;
    [[nodiscard]] std::vector<GlobalParameter> List() const;
    [[nodiscard]] std::size_t Size() const noexcept { return params_.size(); }
    void Clear() { params_.clear(); }

private:
    std::map<std::string, GlobalParameter> params_;
};

} // namespace spark3d::document
