#include "spark3d/document/parameter_table.hpp"

#include <exprtk.hpp>

#include <cmath>

namespace spark3d::document {

bool ParameterTable::SetExpression(
    std::string_view name,
    std::string_view expression,
    std::string* errorOut) {
    if (name.empty()) {
        if (errorOut) *errorOut = "Parameter name must not be empty";
        return false;
    }
    if (expression.empty()) {
        if (errorOut) *errorOut = "Parameter expression must not be empty";
        return false;
    }
    auto& entry = params_[std::string(name)];
    entry.name = std::string(name);
    entry.expression = std::string(expression);
    return EvaluateAll(errorOut);
}

bool ParameterTable::Remove(std::string_view name) {
    return params_.erase(std::string(name)) > 0;
}

bool ParameterTable::EvaluateAll(std::string* errorOut) {
    if (params_.empty()) {
        return true;
    }

    using symbol_table_t = exprtk::symbol_table<double>;
    using expression_t = exprtk::expression<double>;
    using parser_t = exprtk::parser<double>;

    // Working copy of scalar values for iterative dependency convergence
    std::map<std::string, double> values;
    for (const auto& [k, p] : params_) {
        values[k] = p.value;
    }

    const int maxPasses = static_cast<int>(params_.size()) + 2;
    bool allOk = true;
    std::string firstError;

    for (int pass = 0; pass < maxPasses; ++pass) {
        bool changed = false;
        allOk = true;
        firstError.clear();

        symbol_table_t sym;
        sym.add_constants();
        for (auto& [k, v] : values) {
            sym.add_variable(k, v);
        }

        for (auto& [k, p] : params_) {
            expression_t expr;
            expr.register_symbol_table(sym);
            parser_t parser;
            if (!parser.compile(p.expression, expr)) {
                p.valid = false;
                p.error = parser.error();
                allOk = false;
                if (firstError.empty()) {
                    firstError = p.name + ": " + p.error;
                }
                continue;
            }
            const double val = expr.value();
            if (!std::isfinite(val)) {
                p.valid = false;
                p.error = "Expression evaluated to non-finite value";
                allOk = false;
                if (firstError.empty()) {
                    firstError = p.name + ": " + p.error;
                }
                continue;
            }
            if (std::abs(val - values[k]) > 1.0e-12) {
                values[k] = val;
                changed = true;
            }
            p.value = val;
            p.valid = true;
            p.error.clear();
        }

        if (!changed && allOk) {
            break;
        }
    }

    if (!allOk && errorOut) {
        *errorOut = firstError;
    }
    return allOk;
}

std::optional<double> ParameterTable::GetValue(std::string_view name) const {
    const auto it = params_.find(std::string(name));
    if (it == params_.end() || !it->second.valid) {
        return std::nullopt;
    }
    return it->second.value;
}

std::optional<std::string> ParameterTable::GetExpression(std::string_view name) const {
    const auto it = params_.find(std::string(name));
    if (it == params_.end()) {
        return std::nullopt;
    }
    return it->second.expression;
}

std::vector<GlobalParameter> ParameterTable::List() const {
    std::vector<GlobalParameter> out;
    out.reserve(params_.size());
    for (const auto& [k, v] : params_) {
        out.push_back(v);
    }
    return out;
}

} // namespace spark3d::document
