#include "spark3d/document/sheet_metal_style.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/parameter_table.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::document {

namespace {

constexpr const char* kRecord = "sheetMetalRule";

SheetMetalStyle Style(std::string name, std::string material, std::string kFactor, std::string radius = kSheetThickness) {
    return {std::move(name),
            std::move(material),
            {{kSheetThickness, "2"},
             {kSheetBendRadius, std::move(radius)},
             {kSheetKFactor, std::move(kFactor)},
             {kSheetReliefWidth, "SheetThickness"},
             {kSheetReliefDepth, "SheetThickness * 1.5"},
             {kSheetCornerSize, "SheetThickness * 4"},
             {kSheetGap, "0.5"}}};
}

nlohmann::json ToJson(const SheetMetalStyle& s) {
    return {{"name", s.name}, {"material", s.material}, {"values", s.values}, {"relief", s.relief}, {"cornerRelief", s.cornerRelief}};
}

std::optional<SheetMetalStyle> FromJson(const nlohmann::json& j) {
    try {
        SheetMetalStyle s;
        j.at("name").get_to(s.name);
        j.at("material").get_to(s.material);
        j.at("values").get_to(s.values);
        j.at("relief").get_to(s.relief);
        j.at("cornerRelief").get_to(s.cornerRelief);
        const bool isComplete = std::all_of(kSheetMetalParameters.begin(), kSheetMetalParameters.end(),
                                            [&](const char* name) { return s.values.contains(name); });
        const bool isKnown = s.relief >= 0 && s.relief <= static_cast<int>(sheetmetal::BendReliefType::Round) &&
                             s.cornerRelief >= 0 && s.cornerRelief <= static_cast<int>(sheetmetal::CornerRelief::Square);
        return !s.name.empty() && isComplete && isKnown ? std::optional(std::move(s)) : std::nullopt;
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
}

bool Follows(const FeatureNode& f) {
    const auto it = f.formulas.find(param::kThickness);
    return it != f.formulas.end() && it->second.find(kSheetThickness) != std::string::npos;
}

SheetValue ValueOf(const FeatureNode& f, const char* name, double fallback) {
    const auto value = f.parameters.find(name);
    const auto formula = f.formulas.find(name);
    return {formula == f.formulas.end() ? std::string() : formula->second, value == f.parameters.end() ? fallback : value->second};
}

SheetValue ThicknessOf(const FeatureNode& f) {
    return ValueOf(f, param::kThickness, 2.0);
}

bool IsFold(FeatureType type) {
    return type == FeatureType::SheetMetalFlange || type == FeatureType::SheetMetalFold || type == FeatureType::SheetMetalJoin ||
           type == FeatureType::SheetMetalHem || type == FeatureType::SheetMetalMark;
}

/// Adds the value when the feature has the one that belonged to the sheet as it was.
void Follow(std::vector<SheetFollower>& out, const FeatureNode& f, const char* name, const std::optional<SheetValue>& was,
            const std::optional<SheetValue>& now) {
    if (was && now && f.parameters.contains(name) && IsSameSheetValue(ValueOf(f, name, 0.0), *was) && !IsSameSheetValue(*was, *now)) {
        out.push_back({f.id, name, *now});
    }
}

} // namespace

bool MakesSheet(const FeatureNode& f) {
    switch (f.type) {
    case FeatureType::SheetMetalFace: return f.targetBodyId.empty(); // Otherwise a tab, which is as thick as its sheet
    case FeatureType::SheetMetalContour:
    case FeatureType::SheetMetalRoll:
    case FeatureType::SheetMetalLoft:
    case FeatureType::SheetMetalConvert: return true;
    default: return false;
    }
}

bool IsSameSheetValue(const SheetValue& a, const SheetValue& b) {
    constexpr double kRounding = 1.0e-3; // Panels round what they show.
    return a.formula == b.formula && (!a.formula.empty() || std::abs(a.value - b.value) < kRounding);
}

SheetRule SheetRuleFor(const ICommandSession& session, std::string_view material) {
    if (auto own = SheetMetalStyleOf(session)) {
        return {std::move(*own), true};
    }
    auto common = CommonSheetMetalStyles();
    const auto it = std::find_if(common.begin(), common.end(), [&](const auto& s) { return !s.material.empty() && s.material == material; });
    return {it == common.end() ? common.front() : *it, false};
}

std::optional<SheetValue> SheetValueFor(const SheetRule& rule, const char* parameter, const SheetValue& thickness,
                                        const FormulaValue& evaluate) {
    const auto& style = rule.style;
    const auto start = style.values.find(parameter);
    if (start == style.values.end()) {
        return std::nullopt;
    }
    // Only the thickness is left in the formula after this. The rule has no circles, or it would have no values.
    std::string formula = start->second;
    for (std::size_t i = 0; i < kSheetMetalParameters.size(); ++i) {
        for (const auto& [name, text] : style.values) {
            if (name != kSheetThickness) {
                formula = RenameInFormula(formula, name, "(" + text + ")");
            }
        }
    }
    std::ostringstream number;
    number.imbue(std::locale::classic());
    number << std::setprecision(12) << thickness.value;
    const std::string typed = RenameInFormula(formula, kSheetThickness, "(" + (thickness.formula.empty() ? number.str() : thickness.formula) + ")");
    const auto value = evaluate(typed);
    const bool isFixed = RenameInFormula(formula, kSheetThickness, "") == formula;
    if (rule.isOfDocument && (isFixed || thickness.formula == kSheetThickness)) {
        return SheetValue{parameter, value.value_or(0.0)}; // The document may only get the parameters now.
    }
    return value ? std::optional(SheetValue{isFixed || thickness.formula.empty() ? std::string() : typed, *value}) : std::nullopt;
}

std::vector<SheetFollower> SheetValuesThatFollow(const FeatureNode& before, const FeatureNode& after, const SheetRule& rule,
                                                 const FormulaValue& evaluate) {
    std::vector<SheetFollower> out;
    for (const auto& [name, parameter] : {std::pair{param::kBendRadius, kSheetBendRadius}, std::pair{param::kKFactor, kSheetKFactor}}) {
        Follow(out, after, name, SheetValueFor(rule, parameter, ThicknessOf(before), evaluate),
               SheetValueFor(rule, parameter, ThicknessOf(after), evaluate));
    }
    return out;
}

std::vector<SheetFollower> FoldsThatFollow(const std::vector<FeatureNode>& features, const FeatureNode& before, const FeatureNode& after,
                                           const SheetRule& was, const SheetRule& now, const FormulaValue& evaluate) {
    std::vector<SheetFollower> out;
    const auto oldThickness = ThicknessOf(before);
    const auto newThickness = ThicknessOf(after);
    for (const auto& f : features) {
        const auto* maker = IsFold(f.type) ? SheetMakerOf(features, f.targetBodyId) : nullptr;
        if (!maker || maker->id != before.id) {
            continue;
        }
        Follow(out, f, param::kBendRadius, ValueOf(before, param::kBendRadius, oldThickness.value), ValueOf(after, param::kBendRadius, newThickness.value));
        if (f.type == FeatureType::SheetMetalHem) {
            Follow(out, f, param::kRadius, oldThickness, newThickness);
        }
        for (const auto& [name, parameter] : {std::pair{param::kReliefWidth, kSheetReliefWidth}, std::pair{param::kReliefDepth, kSheetReliefDepth},
                                              std::pair{param::kCornerSize, kSheetCornerSize}, std::pair{param::kMiterGap, kSheetGap}}) {
            Follow(out, f, name, SheetValueFor(was, parameter, oldThickness, evaluate), SheetValueFor(now, parameter, newThickness, evaluate));
        }
    }
    return out;
}

std::vector<SheetMetalStyle> CommonSheetMetalStyles() {
    return {Style("Default", "", "0.44"),
            Style("Soft steel", "Steel S235JR", "0.41"),
            Style("Cold rolled steel", "", "0.45"),
            Style("Aluminum", "Aluminum 5754", "0.41", "SheetThickness * (SheetThickness > 6 ? 2 : 1)"),
            Style("Soft copper", "Copper C11000, Annealed", "0.35"),
            Style("Soft brass", "", "0.35"),
            Style("Hard brass", "", "0.41"),
            Style("Bronze", "", "0.45")};
}

std::optional<SheetMetalStyle> SheetMetalStyleOf(const ICommandSession& session) {
    const auto text = session.Record(kRecord);
    if (text.empty()) {
        return std::nullopt;
    }
    auto style = FromJson(nlohmann::json::parse(text, nullptr, false));
    if (!style) {
        return std::nullopt;
    }
    // The user can have changed the parameters since.
    const auto parameters = session.ListGlobalParameters();
    for (const char* name : kSheetMetalParameters) {
        const auto it = std::find_if(parameters.begin(), parameters.end(), [&](const auto& p) { return p.name == name; });
        if (it == parameters.end()) {
            return std::nullopt;
        }
        style->values[name] = it->expression;
    }
    return style;
}

CommandResult UseSheetMetalStyle(ICommandSession& session, const SheetMetalStyle& style, bool allSheets) {
    if (!FromJson(ToJson(style))) {
        return CommandResult::Failure("SheetMetalRule", "The sheet metal rule needs a name and all of its values");
    }
    ParameterChange change;
    for (const char* name : kSheetMetalParameters) {
        change.parameters.push_back({name, style.values.at(name)});
    }
    change.records[kRecord] = ToJson(style).dump();
    if (allSheets) {
        // Their folds take the values of the sheet, unless they have some of their own.
        const auto features = session.ListFeatures();
        const auto old = SheetRuleFor(session);
        const auto evaluate = [&](const std::string& formula) -> std::optional<double> {
            const auto result = session.EvaluateFormula(formula);
            return result ? std::optional(result.value) : std::nullopt;
        };
        for (const auto& f : SheetsWithoutStyle(session)) {
            auto linked = f;
            for (const auto& [name, parameter] : {std::pair{param::kThickness, kSheetThickness}, std::pair{param::kBendRadius, kSheetBendRadius},
                                                  std::pair{param::kKFactor, kSheetKFactor}}) {
                change.links.push_back({f.id, name, parameter});
                linked.formulas[name] = parameter;
            }
            for (const auto& fold : FoldsThatFollow(features, f, linked, old, {style, true}, evaluate)) {
                change.links.push_back({fold.featureId, fold.parameter, fold.value.formula});
            }
        }
    }
    return session.ChangeParameters(change);
}

std::vector<FeatureNode> SheetsWithoutStyle(const ICommandSession& session) {
    auto features = session.ListFeatures();
    std::erase_if(features, [](const FeatureNode& f) { return !MakesSheet(f) || Follows(f); });
    return features;
}

bool FollowsSheetMetalStyle(const std::vector<FeatureNode>& features, std::string_view bodyId) {
    const auto* maker = SheetMakerOf(features, bodyId);
    return maker && Follows(*maker);
}

std::string WriteSheetMetalStyles(const std::vector<SheetMetalStyle>& styles) {
    auto all = nlohmann::json::array();
    for (const auto& style : styles) {
        all.push_back(ToJson(style));
    }
    return all.dump();
}

std::vector<SheetMetalStyle> ReadSheetMetalStyles(std::string_view text) {
    std::vector<SheetMetalStyle> out;
    for (const auto& j : nlohmann::json::parse(text, nullptr, false)) {
        if (auto style = FromJson(j)) {
            out.push_back(std::move(*style));
        }
    }
    return out;
}

} // namespace spark3d::document
