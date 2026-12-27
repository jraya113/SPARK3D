#include "spark3d/document/animation.hpp"

#include "animation_json.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <set>

namespace spark3d::document {

namespace {

constexpr double kLongest = 3600.0; // Seconds
constexpr double kSmallestZoom = 0.01;

std::string AsFormula(double value) {
    char text[40];
    std::snprintf(text, sizeof(text), "%.12g", value);
    // The decimal sign follows the language of the computer, but a formula always has a point.
    std::string formula = text;
    std::replace(formula.begin(), formula.end(), ',', '.');
    return formula;
}

double ValueOf(const AnimationAction& action, double seconds) {
    if (seconds >= action.end) {
        return action.to;
    }
    double part = std::clamp((seconds - action.start) / (action.end - action.start), 0.0, 1.0);
    if (action.smooth) {
        part = part * part * (3.0 - 2.0 * part);
    }
    return action.from + part * (action.to - action.from);
}

} // namespace

double DurationOf(const Animation& animation) {
    double end = 0.0;
    for (const auto& action : animation.actions) {
        end = std::max(end, action.end);
    }
    return end;
}

std::string CheckAction(const AnimationAction& action) {
    for (const double value : {action.from, action.to, action.start, action.end}) {
        if (!std::isfinite(value)) {
            return "Every value must be a number";
        }
    }
    if (action.start < 0.0 || action.end <= action.start || action.end > kLongest) {
        return "An action must end after it starts, and within an hour";
    }
    if (action.kind == AnimationAction::Kind::ZoomView && std::min(action.from, action.to) < kSmallestZoom) {
        return "A zoom must be larger than 0";
    }
    if (action.kind == AnimationAction::Kind::ExplodeView && std::min(action.from, action.to) < 0.0) {
        return "The exploded view starts at 0 %, where the parts are together";
    }
    if (action.kind == AnimationAction::Kind::ShowPart && (std::min(action.from, action.to) < 0.0 || std::max(action.from, action.to) > 100.0)) {
        return "A part is hidden at 0 % and solid at 100 %";
    }
    if (HasAxis(action.kind) && (action.axis < 0 || action.axis > 2)) {
        return "A part moves along X, Y or Z";
    }
    if (ChangesPart(action.kind) && action.target.empty()) {
        return "An action needs a part";
    }
    if (!ChangesView(action.kind) && action.target.empty()) {
        return "An action needs a parameter or a joint";
    }
    return {};
}

std::optional<double> ValueAt(const Animation& animation, AnimationAction::Kind kind, std::string_view target, double seconds, int axis) {
    const AnimationAction* current = nullptr;
    const AnimationAction* first = nullptr;
    for (const auto& action : animation.actions) {
        if (action.kind != kind || action.target != target || (HasAxis(kind) && action.axis != axis)) {
            continue;
        }
        if (!first || action.start < first->start) {
            first = &action;
        }
        if (action.start <= seconds && (!current || action.start >= current->start)) {
            current = &action;
        }
    }
    if (!first) {
        return std::nullopt;
    }
    return ValueOf(current ? *current : *first, seconds);
}

std::optional<kernel::Plane3> PartMotionAt(const Animation& animation, std::string_view bodyId, const kernel::Vec3& middle, double seconds) {
    std::array<std::array<double, 3>, 3> columns{{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}}; // Where X, Y and Z point
    std::array<double, 3> move{};
    bool moves = false;
    for (int axis = 0; axis < 3; ++axis) {
        const auto index = static_cast<std::size_t>(axis);
        if (const auto way = ValueAt(animation, AnimationAction::Kind::MovePart, bodyId, seconds, axis)) {
            move[index] = *way;
            moves = true;
        }
        if (const auto turn = ValueAt(animation, AnimationAction::Kind::TurnPart, bodyId, seconds, axis)) {
            const double angle = *turn * std::numbers::pi / 180.0;
            const auto first = (index + 1) % 3;
            const auto second = (index + 2) % 3;
            for (auto& column : columns) {
                const double a = column[first];
                const double b = column[second];
                column[first] = a * std::cos(angle) - b * std::sin(angle);
                column[second] = a * std::sin(angle) + b * std::cos(angle);
            }
            moves = true;
        }
    }
    if (!moves) {
        return std::nullopt;
    }
    const std::array<double, 3> center{middle.x, middle.y, middle.z};
    std::array<double, 3> origin{};
    for (std::size_t i = 0; i < 3; ++i) {
        origin[i] = center[i] + move[i] - columns[0][i] * center[0] - columns[1][i] * center[1] - columns[2][i] * center[2];
    }
    const auto vec = [](const std::array<double, 3>& v) { return kernel::Vec3{v[0], v[1], v[2]}; };
    return kernel::Plane3{vec(origin), vec(columns[2]), vec(columns[0])};
}

CommandResult ShowAt(ICommandSession& copy, const Animation& animation, double seconds) {
    using Kind = AnimationAction::Kind;
    std::map<std::string, double> parameters;
    std::set<std::string> joints;
    for (const auto& action : animation.actions) {
        if (action.kind == Kind::Parameter) {
            parameters[action.target] = *ValueAt(animation, action.kind, action.target, seconds);
        } else if (!ChangesView(action.kind)) {
            joints.insert(action.target);
        }
    }
    if (!parameters.empty()) {
        const auto known = copy.ListGlobalParameters();
        std::vector<ParameterInput> inputs;
        for (const auto& [name, value] : parameters) {
            if (std::none_of(known.begin(), known.end(), [&](const auto& p) { return p.name == name; })) {
                return CommandResult::Failure("Animation", "There is no parameter '" + name + "'", false);
            }
            inputs.push_back({name, AsFormula(value)});
        }
        if (auto result = copy.SetGlobalParameters(inputs); !result.ok) {
            return result;
        }
    }
    for (const auto& id : joints) {
        auto joint = copy.GetFeature(id);
        if (!joint || joint->type != FeatureType::Constraint) {
            return CommandResult::Failure("Animation", "A joint that the animation moves was deleted", false);
        }
        joint->parameters[param::kDriven] = 1.0;
        const auto set = [&](Kind kind, const char* name) {
            if (const auto value = ValueAt(animation, kind, id, seconds)) {
                joint->parameters[name] = *value;
                joint->formulas.erase(name);
            }
        };
        set(Kind::TurnJoint, param::kAngleDeg);
        set(Kind::SlideJoint, param::kOffset);
        if (auto result = copy.UpdateFeature(*joint, LaterFailures::Keep); !result.ok) {
            return result;
        }
        if (const auto moved = copy.GetFeature(id); !moved->error.empty()) {
            return CommandResult::Failure("Animation", "'" + moved->name + "': " + moved->error, false);
        }
    }
    return CommandResult::Success("Animation");
}

nlohmann::json AnimationToJson(const Animation& animation) {
    auto actions = nlohmann::json::array();
    for (const auto& action : animation.actions) {
        actions.push_back({{"kind", static_cast<int>(action.kind)},
                           {"target", action.target},
                           {"from", action.from},
                           {"to", action.to},
                           {"start", action.start},
                           {"end", action.end},
                           {"smooth", action.smooth}});
        if (HasAxis(action.kind)) {
            actions.back()["axis"] = action.axis;
        }
    }
    return actions;
}

Animation AnimationFromJson(const nlohmann::json& actions) {
    Animation animation;
    for (const auto& action : actions) {
        const int kind = package::WholeNumber(action.at("kind"));
        if (kind < 0 || kind > static_cast<int>(AnimationAction::Kind::ShowPart)) {
            continue; // From a newer version
        }
        animation.actions.push_back({static_cast<AnimationAction::Kind>(kind), action.at("target").get<std::string>(),
                                     action.at("from").get<double>(), action.at("to").get<double>(),
                                     action.at("start").get<double>(), action.at("end").get<double>(),
                                     action.at("smooth").get<bool>(), package::WholeNumber(action, "axis", 2)});
    }
    return animation;
}

} // namespace spark3d::document
