#include "spark3d/document/sketch_sizes.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <locale>
#include <set>
#include <sstream>
#include <vector>

namespace spark3d::document {

namespace {

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

/// The names in a formula, in lower case.
std::set<std::string> NamesIn(std::string_view formula) {
    const auto isPart = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '.'; };
    std::set<std::string> out;
    for (std::size_t i = 0; i < formula.size();) {
        std::size_t end = i;
        while (end < formula.size() && isPart(formula[end])) {
            ++end;
        }
        if (end > i && std::isdigit(static_cast<unsigned char>(formula[i])) == 0) {
            out.insert(Lower(formula.substr(i, end - i)));
        }
        i = std::max(end, i + 1);
    }
    return out;
}

std::string NumberText(double value, int digits) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(digits);
    out << value;
    return out.str();
}

bool HasFormula(const SketchConstraint& c) {
    return !c.formula.empty() && !c.driven;
}

/// The parameters of the document, and beside them the dimensions that the sketch and `extra` use.
kernel::Result<ParameterTable> WithSizes(const SketchData& sketch, const ParameterTable& parameters, std::string_view extra) {
    std::set<std::string> taken;
    for (const auto& parameter : parameters.List()) {
        taken.insert(Lower(parameter.name));
    }
    std::set<std::string> used = NamesIn(extra);
    for (const auto& c : sketch.constraints) {
        if (HasFormula(c)) {
            used.merge(NamesIn(c.formula));
        }
    }
    std::vector<ParameterInput> inputs;
    for (const auto& c : sketch.constraints) {
        const std::string name = SizeName(c);
        if (IsDimension(c.kind) && used.contains(name) && !taken.contains(name)) {
            inputs.push_back({name, HasFormula(c) ? c.formula : NumberText(c.value, 17)});
        }
    }
    ParameterTable out = parameters;
    std::string error;
    if (!inputs.empty() && !out.SetExpressions(inputs, &error)) {
        return kernel::Result<ParameterTable>::Failure(error);
    }
    return kernel::Result<ParameterTable>::Success(std::move(out));
}

} // namespace

std::string SizeName(const SketchConstraint& dimension) {
    return "d" + std::to_string(dimension.id);
}

bool HasLinkedSizes(const SketchData& sketch) {
    std::set<std::string> used;
    for (const auto& c : sketch.constraints) {
        if (HasFormula(c)) {
            used.merge(NamesIn(c.formula));
        }
    }
    return !used.empty() && std::any_of(sketch.constraints.begin(), sketch.constraints.end(), [&](const auto& c) {
        return IsDimension(c.kind) && used.contains(SizeName(c));
    });
}

kernel::Result<double> EvaluateInSketch(const SketchData& sketch, const ParameterTable& parameters, std::string_view formula) {
    const auto known = WithSizes(sketch, parameters, formula);
    return known ? known.value.Evaluate(formula) : kernel::Result<double>::Failure(known.error);
}

std::string UpdateSizes(SketchData& sketch, const ParameterTable& parameters, bool& changed) {
    if (std::none_of(sketch.constraints.begin(), sketch.constraints.end(), HasFormula)) {
        return {};
    }
    const bool isLinked = HasLinkedSizes(sketch);
    const auto known = isLinked ? WithSizes(sketch, parameters, {}) : kernel::Result<ParameterTable>::Success(parameters);
    if (!known) {
        return "The dimensions have no value. " + known.error;
    }
    for (auto& c : sketch.constraints) {
        if (!HasFormula(c)) {
            continue;
        }
        const auto value = known.value.Evaluate(c.formula);
        if (!value) {
            return value.error;
        }
        // A size that is measured comes back from the solver with tiny differences.
        const double tolerance = isLinked ? 1.0e-9 * std::max(1.0, std::abs(value.value)) : 0.0;
        if (std::abs(c.value - value.value) > tolerance) {
            c.value = value.value;
            changed = true;
        }
    }
    return {};
}

void ReplaceMissingSizes(SketchData& sketch, const SketchData& before) {
    if (!HasLinkedSizes(before)) {
        return;
    }
    for (const auto& old : before.constraints) {
        const bool isGone = IsDimension(old.kind) && std::none_of(sketch.constraints.begin(), sketch.constraints.end(),
                                                                  [&](const auto& c) { return c.id == old.id; });
        if (!isGone) {
            continue;
        }
        const std::string name = SizeName(old);
        for (auto& c : sketch.constraints) {
            if (HasFormula(c) && NamesIn(c.formula).contains(name)) {
                c.formula = RenameInFormula(c.formula, name, NumberText(old.value, 12));
            }
        }
    }
}

} // namespace spark3d::document
