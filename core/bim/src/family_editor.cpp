#include "spark3d/bim/family_editor.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace spark3d::bim {

using json = nlohmann::json;

double LayeredAssembly::TotalThicknessM() const noexcept {
    double t = 0.0;
    for (const auto& l : layers) t += l.thicknessM;
    return t;
}

double LayeredAssembly::TotalRValue() const noexcept {
    double r = 0.0;
    for (const auto& l : layers) r += l.thicknessM * l.rValuePerM;
    return r;
}

double LayeredAssembly::MassKgPerM2() const noexcept {
    double m = 0.0;
    for (const auto& l : layers) m += l.thicknessM * l.densityKgPerM3;
    return m;
}

double LayeredAssembly::CostPerM2() const noexcept {
    double c = 0.0;
    for (const auto& l : layers) c += l.thicknessM * l.costPerM3;
    return c;
}

namespace {

class ExprParser {
public:
    ExprParser(const std::string& s, const std::map<std::string, double>& params)
        : s_(s), params_(params) {}

    Result<double> Parse() {
        auto r = ParseAddSub();
        if (!r.ok) return r;
        SkipWs();
        if (pos_ != s_.size()) {
            return Result<double>::Failure("Unexpected token at end of expression: " + s_.substr(pos_));
        }
        return r;
    }

private:
    void SkipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    Result<double> ParseAddSub() {
        auto left = ParseMulDiv();
        if (!left.ok) return left;
        while (true) {
            SkipWs();
            if (pos_ >= s_.size()) break;
            const char op = s_[pos_];
            if (op != '+' && op != '-') break;
            ++pos_;
            auto right = ParseMulDiv();
            if (!right.ok) return right;
            left.value = (op == '+') ? (left.value + right.value) : (left.value - right.value);
        }
        return left;
    }

    Result<double> ParseMulDiv() {
        auto left = ParsePrimary();
        if (!left.ok) return left;
        while (true) {
            SkipWs();
            if (pos_ >= s_.size()) break;
            const char op = s_[pos_];
            if (op != '*' && op != '/') break;
            ++pos_;
            auto right = ParsePrimary();
            if (!right.ok) return right;
            if (op == '/') {
                if (std::abs(right.value) < 1e-12) {
                    return Result<double>::Failure("Division by zero in formula.");
                }
                left.value /= right.value;
            } else {
                left.value *= right.value;
            }
        }
        return left;
    }

    Result<double> ParsePrimary() {
        SkipWs();
        if (pos_ >= s_.size()) return Result<double>::Failure("Unexpected end of formula.");
        if (s_[pos_] == '-') {
            ++pos_;
            auto v = ParsePrimary();
            if (!v.ok) return v;
            v.value = -v.value;
            return v;
        }
        if (s_[pos_] == '(') {
            ++pos_;
            auto v = ParseAddSub();
            if (!v.ok) return v;
            SkipWs();
            if (pos_ >= s_.size() || s_[pos_] != ')') {
                return Result<double>::Failure("Missing closing parenthesis in formula.");
            }
            ++pos_;
            return v;
        }
        if (std::isdigit(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '.') {
            const std::size_t start = pos_;
            while (pos_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '.')) ++pos_;
            double value = 0.0;
            return ReadNumber(s_.data() + start, s_.data() + pos_, value) == s_.data() + pos_
                       ? Result<double>::Success(value)
                       : Result<double>::Failure("Invalid numeric literal in formula.");
        }
        if (std::isalpha(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '_') {
            const std::size_t start = pos_;
            while (pos_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '_')) ++pos_;
            const std::string ident = s_.substr(start, pos_ - start);
            SkipWs();
            if ((ident == "min" || ident == "max") && pos_ < s_.size() && s_[pos_] == '(') {
                ++pos_;
                auto a = ParseAddSub();
                if (!a.ok) return a;
                SkipWs();
                if (pos_ >= s_.size() || s_[pos_] != ',') {
                    return Result<double>::Failure("Expected comma in " + ident + "().");
                }
                ++pos_;
                auto b = ParseAddSub();
                if (!b.ok) return b;
                SkipWs();
                if (pos_ >= s_.size() || s_[pos_] != ')') {
                    return Result<double>::Failure("Expected ')' in " + ident + "().");
                }
                ++pos_;
                return Result<double>::Success(ident == "min" ? std::min(a.value, b.value) : std::max(a.value, b.value));
            }
            const auto it = params_.find(ident);
            if (it == params_.end()) {
                return Result<double>::Failure("Unknown parameter in formula: " + ident);
            }
            return Result<double>::Success(it->second);
        }
        return Result<double>::Failure("Unexpected character in formula.");
    }

    const std::string& s_;
    const std::map<std::string, double>& params_;
    std::size_t pos_ = 0;
};

} // namespace

Result<double> BimFamilyEditor::EvaluateFormula(
    const std::string& expr,
    const std::map<std::string, double>& params) {
    ExprParser parser(expr, params);
    return parser.Parse();
}

Result<std::map<std::string, double>> BimFamilyEditor::FlexParameters(
    const FamilyDefinition& def) {
    std::map<std::string, double> out = def.parameters;
    std::map<std::string, std::string> pending = def.formulas;
    std::string lastErr;
    while (!pending.empty()) {
        bool progressed = false;
        for (auto it = pending.begin(); it != pending.end();) {
            const auto val = EvaluateFormula(it->second, out);
            if (val.ok) {
                out[it->first] = val.value;
                it = pending.erase(it);
                progressed = true;
            } else {
                lastErr = it->first + ": " + val.error;
                ++it;
            }
        }
        if (!progressed) {
            return Result<std::map<std::string, double>>::Failure(lastErr);
        }
    }
    return Result<std::map<std::string, double>>::Success(std::move(out));
}

LayeredAssembly BimFamilyEditor::BuildDefaultExteriorWallAssembly() {
    LayeredAssembly a;
    a.name = "Brick Veneer on CMU (Insulated)";
    a.layers = {
        {"Face Brick",       0.090, 2.2,  1920.0, 420.0},
        {"Air Cavity",       0.025, 4.0,  1.2,    0.0},
        {"Rigid Insulation", 0.050, 35.0, 32.0,   280.0},
        {"CMU 200mm",        0.200, 4.5,  1400.0, 240.0},
    };
    return a;
}

std::string BimFamilyEditor::SerializeFamilyJson(const FamilyDefinition& def) {
    json j;
    j["familyId"] = def.familyId;
    j["familyName"] = def.familyName;
    j["category"] = static_cast<int>(def.category);
    j["parameters"] = def.parameters;
    j["formulas"] = def.formulas;
    json aj;
    aj["name"] = def.assembly.name;
    aj["layers"] = json::array();
    for (const auto& l : def.assembly.layers) {
        aj["layers"].push_back({
            {"materialName", l.materialName},
            {"thicknessM", l.thicknessM},
            {"rValuePerM", l.rValuePerM},
            {"densityKgPerM3", l.densityKgPerM3},
            {"costPerM3", l.costPerM3},
        });
    }
    j["assembly"] = aj;
    return j.dump(2);
}

Result<FamilyDefinition> BimFamilyEditor::ParseFamilyJson(const std::string& jsonText) {
    try {
        const json j = json::parse(jsonText);
        FamilyDefinition d;
        d.familyId = j.value("familyId", "");
        d.familyName = j.value("familyName", "");
        d.category = static_cast<IfcElementType>(j.value("category", 0));
        if (j.contains("parameters")) {
            for (const auto& [k, v] : j["parameters"].items()) d.parameters[k] = v.get<double>();
        }
        if (j.contains("formulas")) {
            for (const auto& [k, v] : j["formulas"].items()) d.formulas[k] = v.get<std::string>();
        }
        if (j.contains("assembly")) {
            const auto& aj = j["assembly"];
            d.assembly.name = aj.value("name", "");
            if (aj.contains("layers")) {
                for (const auto& l : aj["layers"]) {
                    d.assembly.layers.push_back({
                        l.value("materialName", ""),
                        l.value("thicknessM", 0.0),
                        l.value("rValuePerM", 0.0),
                        l.value("densityKgPerM3", 0.0),
                        l.value("costPerM3", 0.0),
                    });
                }
            }
        }
        return Result<FamilyDefinition>::Success(std::move(d));
    } catch (const std::exception& ex) {
        return Result<FamilyDefinition>::Failure(std::string("Family JSON parse error: ") + ex.what());
    }
}

Result<bool> BimFamilyEditor::SaveFamilyFile(
    const FamilyDefinition& def,
    const std::filesystem::path& path) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) return Result<bool>::Failure("Failed to open family file: " + PathText(path));
    f << SerializeFamilyJson(def);
    return f.good() ? Result<bool>::Success(true) : Result<bool>::Failure("Write failed.");
}

Result<FamilyDefinition> BimFamilyEditor::LoadFamilyFile(
    const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return Result<FamilyDefinition>::Failure("Failed to open family file: " + PathText(path));
    std::ostringstream ss;
    ss << f.rdbuf();
    return ParseFamilyJson(ss.str());
}

} // namespace spark3d::bim
