#include "spark3d/document/animation.hpp"

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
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
    if (!ChangesView(action.kind) && action.target.empty()) {
        return "An action needs a parameter or a joint";
    }
    return {};
}

std::optional<double> ValueAt(const Animation& animation, AnimationAction::Kind kind, std::string_view target, double seconds) {
    const AnimationAction* current = nullptr;
    const AnimationAction* first = nullptr;
    for (const auto& action : animation.actions) {
        if (action.kind != kind || action.target != target) {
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

} // namespace spark3d::document
