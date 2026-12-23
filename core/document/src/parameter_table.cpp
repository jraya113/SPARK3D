#include "spark3d/document/parameter_table.hpp"

#include "parameter_sheet_text.hpp"

#include <exprtk.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace spark3d::document {

namespace {

using SymbolTable = exprtk::symbol_table<double>;
using Expression = exprtk::expression<double>;
using Parser = exprtk::parser<double>;

const std::string kDependsOn = "Depends on '";

/// Parameters are plain formulas: no assignments and no loops that could hang the app.
Parser MakeParser() {
    Parser::settings_store settings;
    settings.disable_all_assignment_ops();
    settings.disable_control_structure(Parser::settings_store::e_ctrl_for_loop);
    settings.disable_control_structure(Parser::settings_store::e_ctrl_while_loop);
    settings.disable_control_structure(Parser::settings_store::e_ctrl_repeat_loop);
    return Parser(settings);
}

/// Evaluates parameters depth first, so each one runs after everything it refers to.
class Evaluator {
public:
    explicit Evaluator(std::map<std::string, GlobalParameter>& params) : params_(params) {
        symbols_.add_constants();
        for (auto& [name, param] : params_) {
            param.valid = false;
            param.error.clear();
            const std::string key = ToLower(name);
            if (!keyToName_.emplace(key, name).second) {
                param.error = "Name differs from '" + keyToName_[key] + "' only in upper and lower case";
            } else if (!symbols_.add_variable(name, values_[key])) {
                param.error = "Not a valid parameter name, or a reserved word";
                keyToName_.erase(key);
            }
        }
    }

    bool Evaluate(const std::string& name) {
        GlobalParameter& param = params_.at(name);
        if (param.valid) {
            return true;
        }
        if (!param.error.empty()) {
            return false;
        }
        const auto onPath = std::find(path_.begin(), path_.end(), name);
        if (onPath != path_.end()) {
            std::string cycle;
            for (auto it = onPath; it != path_.end(); ++it) {
                cycle += *it + " -> ";
            }
            param.error = "Circular reference: " + cycle + name;
            return false;
        }

        path_.push_back(name);
        param.valid = EvaluateExpression(param);
        path_.pop_back();
        return param.valid;
    }

private:
    bool EvaluateExpression(GlobalParameter& param) {
        Expression expression;
        expression.register_symbol_table(symbols_);
        Parser parser = MakeParser();
        parser.dec().collect_variables() = true;
        if (!parser.compile(param.expression, expression)) {
            param.error = parser.error();
            // "ERR234 - Undefined symbol" without its number
            if (const auto start = param.error.find(" - "); param.error.starts_with("ERR") && start != std::string::npos) {
                param.error.erase(0, start + 3);
            }
            return false;
        }

        std::vector<Parser::dependent_entity_collector::symbol_t> used;
        parser.dec().symbols(used);
        for (const auto& symbol : used) {
            const auto it = keyToName_.find(ToLower(symbol.first));
            if (it == keyToName_.end()) {
                continue; // a built-in constant such as pi
            }
            if (!Evaluate(it->second)) {
                if (param.error.empty()) {
                    param.error = kDependsOn + it->second + "', which is not valid: " +
                                  params_.at(it->second).error;
                }
                return false;
            }
        }

        const double value = expression.value();
        if (!std::isfinite(value)) {
            param.error = "Expression evaluated to non-finite value";
            return false;
        }
        param.value = value;
        values_[ToLower(param.name)] = value;
        return true;
    }

    std::map<std::string, GlobalParameter>& params_;
    std::map<std::string, std::string> keyToName_;
    std::map<std::string, double> values_; // node-based: the symbol table refers to its values
    SymbolTable symbols_;
    std::vector<std::string> path_;
};

} // namespace

bool ParameterTable::SetExpression(
    std::string_view name,
    std::string_view expression,
    std::string* errorOut) {
    return SetExpressions({{std::string(name), std::string(expression)}}, errorOut);
}

bool ParameterTable::SetExpressions(const std::vector<ParameterInput>& inputs, std::string* errorOut) {
    ParameterTable updated = *this;
    for (const auto& input : inputs) {
        if (input.name.empty() || input.expression.empty()) {
            if (errorOut) {
                *errorOut = input.name.empty() ? "Parameter name must not be empty" : "Parameter expression must not be empty";
            }
            return false;
        }
        auto& entry = updated.params_[input.name];
        entry.name = input.name;
        entry.expression = input.expression;
    }
    if (!updated.EvaluateAll(errorOut)) {
        return false;
    }
    *this = std::move(updated);
    return true;
}

kernel::Result<double> ParameterTable::Evaluate(std::string_view formula) const {
    std::string name = "result";
    while (std::any_of(params_.begin(), params_.end(),
                       [&](const auto& entry) { return ToLower(entry.first) == name; })) {
        name += "x";
    }
    ParameterTable scratch = *this;
    std::string error;
    if (!scratch.SetExpression(name, formula, &error)) {
        if (error.starts_with(name + ": ")) {
            error.erase(0, name.size() + 2);
        }
        return kernel::Result<double>::Failure("The formula '" + std::string(formula) + "' has no value: " + error);
    }
    return kernel::Result<double>::Success(scratch.params_.at(name).value);
}

kernel::Result<std::vector<double>> ParameterTable::EvaluateOver(
    std::string_view formula, const std::string& variable, const std::vector<double>& values) const {
    using Out = kernel::Result<std::vector<double>>;
    ParameterTable known = *this;
    std::string error;
    if (!known.EvaluateAll(&error)) {
        return Out::Failure(error);
    }
    SymbolTable symbols;
    symbols.add_constants();
    double at = 0.0;
    symbols.add_variable(variable, at);
    for (auto& [name, param] : known.params_) {
        if (ToLower(name) != ToLower(variable)) {
            symbols.add_variable(name, param.value);
        }
    }
    Expression expression;
    expression.register_symbol_table(symbols);
    Parser parser = MakeParser();
    if (!parser.compile(std::string(formula), expression)) {
        error = parser.error();
        if (const auto start = error.find(" - "); start != std::string::npos) {
            error.erase(0, start + 3);
        }
        return Out::Failure("The formula '" + std::string(formula) + "' has no value: " + error);
    }
    std::vector<double> out;
    out.reserve(values.size());
    for (const double value : values) {
        at = value;
        out.push_back(expression.value());
        if (!std::isfinite(out.back())) {
            return Out::Failure("The formula '" + std::string(formula) + "' has no value at " + variable + " = " +
                                std::to_string(value));
        }
    }
    return Out::Success(std::move(out));
}

std::string RenameInFormula(std::string_view formula, std::string_view from, std::string_view to) {
    const auto isStart = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    const auto isPart = [&](char c) {
        return isStart(c) || std::isdigit(static_cast<unsigned char>(c)) != 0 || c == '.';
    };
    const std::string wanted = ToLower(std::string(from));
    std::string out;
    for (std::size_t i = 0; i < formula.size();) {
        std::size_t end = i + 1;
        if (isPart(formula[i])) { // A whole name or number, so that "2e3" does not contain an "e3"
            while (end < formula.size() && isPart(formula[end])) {
                ++end;
            }
        }
        const std::string word(formula.substr(i, end - i));
        out += isStart(word.front()) && ToLower(word) == wanted ? std::string(to) : word;
        i = end;
    }
    return out;
}

bool ParameterTable::Remove(std::string_view name) {
    return params_.erase(std::string(name)) > 0;
}

bool ParameterTable::EvaluateAll(std::string* errorOut) {
    Evaluator evaluator(params_);
    std::string firstError;
    bool isCause = false; // The parameter that is wrong says more than one that only uses it.
    for (const auto& [name, param] : params_) {
        if (!evaluator.Evaluate(name) && !isCause) {
            isCause = !param.error.starts_with(kDependsOn);
            if (isCause || firstError.empty()) {
                firstError = name + ": " + param.error;
            }
        }
    }
    if (!firstError.empty() && errorOut) {
        *errorOut = firstError;
    }
    return firstError.empty();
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
