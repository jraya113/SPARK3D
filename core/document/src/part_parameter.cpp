#include "spark3d/document/part_parameter.hpp"

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/parameter_notes.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>

namespace spark3d::document {

namespace {

bool IsStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }
bool IsDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string NumberText(double value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.12g", value);
    std::string out = text;
    std::replace(out.begin(), out.end(), ',', '.');
    return out;
}

} // namespace

std::string NameForFormula(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (IsStart(c) || IsDigit(c)) {
            out += c;
        } else if (!out.empty() && out.back() != '_') {
            out += '_';
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.empty()) {
        return "part";
    }
    return IsDigit(out.front()) ? "p" + out : out;
}

std::vector<std::string> NamesInFormula(std::string_view formula) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < formula.size();) {
        if (!IsStart(formula[i]) && !IsDigit(formula[i]) && formula[i] != '.') {
            ++i;
            continue;
        }
        std::size_t end = i; // A whole name or number, so that "2e3" does not contain an "e3"
        while (end < formula.size() && (IsStart(formula[end]) || IsDigit(formula[end]) || formula[end] == '.')) {
            ++end;
        }
        const auto next = formula.find_first_not_of(" \t", end);
        if (IsStart(formula[i]) && (next == std::string_view::npos || formula[next] != '(')) {
            out.push_back(Lower(std::string(formula.substr(i, end - i))));
        }
        i = end;
    }
    return out;
}

std::vector<PartParameter> ParametersOfPart(const ICommandSession& part) {
    std::vector<PartParameter> out;
    std::set<std::string> names;
    std::set<std::string> fromElsewhere;
    for (const auto& f : part.ListFeatures()) {
        for (const auto& [name, source] : f.derivedParameters) {
            fromElsewhere.insert(name);
        }
    }
    const auto kinds = KindsOfParameters(part);
    for (const auto& p : part.ListGlobalParameters()) {
        const auto kind = kinds.find(p.name);
        out.push_back({p.name, {}, p.name, p.expression, p.value, kind == kinds.end() ? ValueKind::Length : kind->second, fromElsewhere.contains(p.name)});
        names.insert(Lower(p.name));
    }
    const std::set<std::string> ofUser = names;
    for (const auto& size : ModelValues(part)) {
        if (ofUser.contains(Lower(size.formula))) {
            continue; // Its parameter is in the list.
        }
        const std::string wanted = NameForFormula(size.featureName + "_" + size.label);
        std::string name = wanted;
        for (int number = 2; !names.insert(Lower(name)).second; ++number) {
            name = wanted + std::to_string(number);
        }
        out.push_back({name, size.featureId, size.parameter, size.formula.empty() ? NumberText(size.value) : size.formula, size.value, size.kind, false});
    }
    return out;
}

} // namespace spark3d::document
