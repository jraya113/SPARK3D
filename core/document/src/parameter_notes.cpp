#include "spark3d/document/parameter_notes.hpp"

#include "parameter_counts.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/document/space_sketch.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <set>
#include <utility>

namespace spark3d::document {

using nlohmann::json;

namespace {

struct Size {
    std::string_view parameter;
    const char* label;
    ValueKind kind = ValueKind::Length;
};

constexpr auto kAngle = ValueKind::Angle;
constexpr auto kNumber = ValueKind::Number;

/// The parameters of features that are sizes, in the order in which a list shows them.
constexpr std::array kSizes{
    Size{param::kDx, "X"},
    Size{param::kDy, "Y"},
    Size{param::kDz, "Z"},
    Size{param::kDistance, "Distance"},
    Size{param::kDistance2, "Second distance"},
    Size{param::kDiameter, "Diameter"},
    Size{param::kRadius, "Radius"},
    Size{param::kRadius2, "Radius at the end"},
    Size{param::kMiddleRadius, "Radius in the middle"},
    Size{param::kSetRadius[0], "Radius of set 2"},
    Size{param::kSetRadius[1], "Radius of set 3"},
    Size{param::kSetRadius[2], "Radius of set 4"},
    Size{param::kRadiusBottom, "Radius at the bottom"},
    Size{param::kRadiusTop, "Radius at the top"},
    Size{param::kMajorRadius, "Ring radius"},
    Size{param::kMinorRadius, "Tube radius"},
    Size{param::kWidth, "Width"},
    Size{param::kLength, "Length"},
    Size{param::kArcLength, "Arc length"},
    Size{param::kHeight, "Height"},
    Size{param::kHeight2, "Second height"},
    Size{param::kDepth, "Depth"},
    Size{param::kThickness, "Thickness"},
    Size{param::kThickness2, "Outer thickness"},
    Size{param::kOtherThickness, "Other thickness"},
    Size{param::kHeadDiameter, "Head diameter"},
    Size{param::kHeadDepth, "Head depth"},
    Size{param::kThreadDepth, "Thread depth"},
    Size{param::kOffset, "Offset"},
    Size{param::kOffset2, "Second offset"},
    Size{param::kExtendBy, "Extended by"},
    Size{param::kPlaceU, "Position across"},
    Size{param::kPlaceV, "Position along"},
    Size{param::kPlaceDeg, "Angle", kAngle},
    Size{param::kOffsetU, "Position across"},
    Size{param::kOffsetV, "Position along"},
    Size{param::kEdgeDistance1, "Distance from edge 1"},
    Size{param::kEdgeDistance2, "Distance from edge 2"},
    Size{param::kPartLength, "Partial length"},
    Size{param::kPartStart, "Partial start"},
    Size{param::kStartOffset, "Offset at the start"},
    Size{param::kEndOffset, "Offset at the end"},
    Size{param::kBendRadius, "Bend radius"},
    Size{param::kReliefWidth, "Relief width"},
    Size{param::kReliefDepth, "Relief depth"},
    Size{param::kCornerSize, "Corner size"},
    Size{param::kMiterGap, "Miter gap"},
    Size{param::kGap, "Gap"},
    Size{param::kLimit, "Limit"},
    Size{param::kPitch, "Pitch"},
    Size{param::kRise, "Rise"},
    Size{param::kSpacing, "Spacing"},
    Size{param::kSpacingX, "Spacing 1"},
    Size{param::kSpacingY, "Spacing 2"},
    Size{param::kFrameWidth, "Frame width"},
    Size{param::kFrameHeight, "Frame height"},
    Size{param::kModule, "Module"},
    Size{param::kMatingDiameter, "Second diameter"},
    Size{param::kRiseDeg, "Rise", kAngle},
    Size{param::kHoldDeg, "Rest at the top", kAngle},
    Size{param::kFallDeg, "Fall", kAngle},
    Size{param::kBore, "Bore"},
    Size{param::kBore2, "Second bore"},
    Size{param::kHubDiameter, "Hub diameter"},
    Size{param::kHubLength, "Hub length"},
    Size{param::kHubDiameter2, "Second hub diameter"},
    Size{param::kHubLength2, "Second hub length"},
    Size{param::kWire, "Wire diameter"},
    Size{param::kOuterDiameter, "Outer diameter"},
    Size{param::kInnerDiameter, "Inner diameter"},
    Size{param::kClearance, "Clearance"},
    Size{param::kReach, "Reach"},
    Size{param::kLanding, "Landing"},
    Size{param::kLeg, "Leg"},
    Size{param::kLeg2, "Second leg"},
    Size{param::kAngleDeg, "Angle", kAngle},
    Size{param::kAngle2Deg, "Second angle", kAngle},
    Size{param::kTaperDeg, "Taper", kAngle},
    Size{param::kTwistDeg, "Twist", kAngle},
    Size{param::kTurnDeg, "Turn", kAngle},
    Size{param::kHeadAngleDeg, "Head angle", kAngle},
    Size{param::kPointAngleDeg, "Drill point angle", kAngle},
    Size{param::kPressureAngleDeg, "Pressure angle", kAngle},
    Size{param::kHelixAngleDeg, "Helix angle", kAngle},
    Size{param::kCount, "Count", kNumber},
    Size{param::kCountX, "Count 1", kNumber},
    Size{param::kCountY, "Count 2", kNumber},
    Size{param::kTurns, "Turns", kNumber},
    Size{param::kTeeth, "Teeth", kNumber},
    Size{param::kTeeth2, "Second teeth", kNumber},
    Size{param::kFactor, "Factor", kNumber},
    Size{param::kKFactor, "K-factor", kNumber},
};

const char* LabelOf(SketchConstraintKind kind) {
    switch (kind) {
    case SketchConstraintKind::Angle: return "Angle";
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::LineDiameter: return "Diameter";
    case SketchConstraintKind::Radius: return "Radius";
    case SketchConstraintKind::HorizontalDistance: return "Horizontal distance";
    case SketchConstraintKind::VerticalDistance: return "Vertical distance";
    default: return "Distance";
    }
}

constexpr std::array kKindNames{std::pair{ValueKind::Length, "length"}, std::pair{ValueKind::Angle, "angle"}, std::pair{ValueKind::Number, "number"}};

std::optional<ValueKind> KindNamed(const std::string& name) {
    const auto found = std::find_if(kKindNames.begin(), kKindNames.end(), [&](const auto& each) { return each.second == name; });
    return found == kKindNames.end() ? std::nullopt : std::optional(found->first);
}

bool Uses(std::string_view formula, std::string_view name) {
    return RenameInFormula(formula, name, "?") != formula;
}

} // namespace

ParameterNotes ParseParameterNotes(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    try {
        ParameterNotes notes;
        const json all = json::parse(text);
        for (const auto& [name, j] : all.items()) {
            notes[name] = {j.value("comment", std::string()), j.value("key", false), j.value("exported", false),
                           j.value("choices", std::vector<std::string>()), KindNamed(j.value("kind", std::string()))};
        }
        return notes;
    } catch (const json::exception&) {
        return {};
    }
}

std::string ParameterNotesText(const ParameterNotes& notes) {
    json all = json::object();
    for (const auto& [name, note] : notes) {
        if (note == ParameterNote{}) {
            continue;
        }
        json j = json::object();
        if (!note.comment.empty()) {
            j["comment"] = note.comment;
        }
        if (note.isKey) {
            j["key"] = true;
        }
        if (note.isExported) {
            j["exported"] = true;
        }
        if (!note.choices.empty()) {
            j["choices"] = note.choices;
        }
        if (note.kind) {
            j["kind"] = std::find_if(kKindNames.begin(), kKindNames.end(), [&](const auto& each) { return each.first == *note.kind; })->second;
        }
        all[name] = std::move(j);
    }
    return all.empty() ? std::string() : all.dump(-1, ' ', false, json::error_handler_t::replace);
}

ParameterNotes ReadParameterNotes(const ICommandSession& session) {
    auto notes = ParseParameterNotes(session.Record(kParameterNotesRecord));
    if (!notes.empty()) {
        std::set<std::string> names;
        for (const auto& p : session.ListGlobalParameters()) {
            names.insert(p.name);
        }
        std::erase_if(notes, [&](const auto& entry) { return !names.contains(entry.first); });
    }
    return notes;
}

CommandResult StoreParameterNotes(ICommandSession& session, const ParameterNotes& notes) {
    return session.SetRecord(kParameterNotesRecord, ParameterNotesText(notes));
}

std::vector<std::string> ExportedNames(const ParameterNotes& notes) {
    std::vector<std::string> out;
    for (const auto& [name, note] : notes) {
        if (note.isExported) {
            out.push_back(name);
        }
    }
    return out;
}

std::vector<ModelValue> ModelValues(const ICommandSession& session) {
    std::vector<ModelValue> out;
    for (const auto& f : session.ListFeatures()) {
        const std::string name = f.name.empty() ? f.id : f.name;
        for (const auto& size : kSizes) {
            const auto value = f.parameters.find(std::string(size.parameter));
            if (value == f.parameters.end()) {
                continue;
            }
            const auto formula = f.formulas.find(value->first);
            out.push_back({f.id, name, value->first, size.label, size.kind, value->second,
                           formula == f.formulas.end() ? std::string() : formula->second});
        }
        if (!f.sketch || IsDerived(f)) {
            continue;
        }
        for (const auto& c : f.sketch->constraints) {
            if (IsDimension(c.kind) && !c.driven) {
                out.push_back({f.id, name, kDimensionPrefix + std::to_string(c.id), LabelOf(c.kind),
                               c.kind == SketchConstraintKind::Angle ? ValueKind::Angle : ValueKind::Length, c.value, c.formula});
            }
        }
    }
    return out;
}

CommandResult NameModelValue(ICommandSession& session, const ModelValue& value, const std::string& name) {
    const auto parameters = session.ListGlobalParameters();
    if (std::any_of(parameters.begin(), parameters.end(), [&](const auto& p) { return p.name == name; })) {
        return CommandResult::Failure("NameModelValue", "There is already a parameter '" + name + "'");
    }
    std::string formula = value.formula;
    if (formula.empty()) {
        char text[64];
        std::snprintf(text, sizeof text, "%.12g", value.value);
        formula = text;
        std::replace(formula.begin(), formula.end(), ',', '.');
    }
    return session.ChangeParameters({{{name, formula}}, {}, {{value.featureId, value.parameter, name}}});
}

std::vector<std::string> UsesOf(const ICommandSession& session, std::string_view parameter) {
    std::vector<std::string> out;
    for (const auto& p : session.ListGlobalParameters()) {
        if (Uses(p.expression, parameter)) {
            out.push_back(p.name);
        }
    }
    for (const auto& value : ModelValues(session)) {
        if (Uses(value.formula, parameter)) {
            out.push_back(value.featureName + ": " + value.label);
        }
    }
    for (const auto& rule : session.Rules()) {
        if (Uses(rule.text, parameter)) {
            out.push_back(rule.name);
        }
    }
    return out;
}

std::map<std::string, ValueKind> KindsOfParameters(const ICommandSession& session) {
    const auto parameters = session.ListGlobalParameters();
    if (parameters.empty()) {
        return {};
    }
    const auto notes = ReadParameterNotes(session);
    std::vector<std::pair<std::string, ValueKind>> known; // Formulas and what they give
    for (const auto& value : ModelValues(session)) {
        if (!value.formula.empty()) {
            known.emplace_back(value.formula, value.kind);
        }
    }
    const auto sizes = known;
    std::set<std::string> settled; // What the user says, and what is a size itself
    std::map<std::string, std::string> expressions;
    std::map<std::string, ValueKind> out;
    for (const auto& p : parameters) {
        expressions[p.name] = p.expression;
        if (std::any_of(sizes.begin(), sizes.end(), [&](const auto& size) { return size.first == p.name; })) {
            settled.insert(p.name);
        }
        if (const auto note = notes.find(p.name); note != notes.end() && note->second.kind) {
            out[p.name] = *note->second.kind;
            settled.insert(p.name);
            known.emplace_back(p.expression, *note->second.kind);
        }
    }
    const auto kindOf = [&](const std::string& name) -> std::optional<ValueKind> {
        std::set<ValueKind> kinds;
        for (const auto& [formula, kind] : known) {
            if (formula == name) {
                return kind; // The size is the parameter.
            }
            if (Uses(formula, name)) {
                kinds.insert(kind);
            }
        }
        return kinds.empty() ? std::nullopt : std::optional(kinds.contains(ValueKind::Length) ? ValueKind::Length : *kinds.begin());
    };
    // What is known about a parameter tells about those in its formula.
    for (bool goesOn = true; goesOn;) {
        goesOn = false;
        for (const auto& p : parameters) {
            if (out.contains(p.name)) {
                continue;
            }
            if (const auto kind = kindOf(p.name)) {
                out[p.name] = *kind;
                known.emplace_back(p.expression, *kind);
                goesOn = true;
            }
        }
    }
    for (const auto& p : parameters) {
        out.emplace(p.name, ValueKind::Length);
    }
    FindCounts(out, sizes, expressions, settled);
    return out;
}

} // namespace spark3d::document
