#include "spark3d/document/sheet_metal_style.hpp"

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::document {

namespace {

constexpr const char* kRecord = "sheetMetalRule";

SheetMetalStyle Style(std::string name, std::string material, std::string kFactor) {
    return {std::move(name),
            std::move(material),
            {{kSheetThickness, "2"},
             {kSheetBendRadius, "SheetThickness"},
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

bool Follows(const FeatureNode& f) {
    const auto it = f.formulas.find(param::kThickness);
    return it != f.formulas.end() && it->second.find(kSheetThickness) != std::string::npos;
}

} // namespace

std::vector<SheetMetalStyle> CommonSheetMetalStyles() {
    return {Style("Default", "", "0.44"),
            Style("Soft steel", "Steel S235JR", "0.41"),
            Style("Cold rolled steel", "", "0.45"),
            Style("Aluminum", "Aluminum 5754", "0.41"),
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
        for (const auto& f : SheetsWithoutStyle(session)) {
            change.links.push_back({f.id, param::kThickness, kSheetThickness});
            change.links.push_back({f.id, param::kBendRadius, kSheetBendRadius});
            change.links.push_back({f.id, param::kKFactor, kSheetKFactor});
        }
        // Their folds take the radius of the sheet, unless they have one of their own.
        const auto features = session.ListFeatures();
        for (const auto& f : features) {
            if (f.type != FeatureType::SheetMetalFlange && f.type != FeatureType::SheetMetalFold && f.type != FeatureType::SheetMetalJoin) {
                continue;
            }
            const auto rule = FindSheetMetalRule(features, f.targetBodyId);
            const auto radius = f.parameters.find(param::kBendRadius);
            if (rule && radius != f.parameters.end() && !f.formulas.contains(param::kBendRadius) &&
                std::abs(radius->second - rule->bendRadiusMm) < 1.0e-9) {
                change.links.push_back({f.id, param::kBendRadius, kSheetBendRadius});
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
