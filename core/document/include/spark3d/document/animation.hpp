#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

class ICommandSession;
struct CommandResult;

/// One thing that changes while an animation runs. Saved documents store the kind as a number, so
/// append new entries and never reorder them.
struct AnimationAction {
    enum class Kind {
        TurnView,  // Degrees around the upright axis, seen from where the animation begins
        ZoomView,  // 1 is the size at the beginning, 2 is twice as large
        Parameter, // `target` is the name of a parameter
        TurnJoint, // `target` is the ID of a joint. In degrees
        SlideJoint, // The same in mm
        ExplodeView, // In percent of the exploded view. 0 is together
    };
    Kind kind = Kind::TurnView;
    std::string target; // Empty for the view
    double from = 0.0;
    double to = 360.0;
    double start = 0.0; // In seconds
    double end = 5.0;
    bool smooth = false; // Starts and stops gently, else at a steady speed

    friend bool operator==(const AnimationAction&, const AnimationAction&) = default;
};

[[nodiscard]] constexpr bool ChangesView(AnimationAction::Kind kind) {
    return kind == AnimationAction::Kind::TurnView || kind == AnimationAction::Kind::ZoomView ||
           kind == AnimationAction::Kind::ExplodeView;
}

struct Animation {
    std::vector<AnimationAction> actions;

    friend bool operator==(const Animation&, const Animation&) = default;
};

/// In seconds, until the last action ends.
[[nodiscard]] double DurationOf(const Animation& animation);

/// What is wrong with an action, in plain words, or an empty text.
[[nodiscard]] std::string CheckAction(const AnimationAction& action);

/// The value that the animation gives a target at a time. When several actions change it, the one
/// that started last counts, and each value stays until the next one starts. Empty when no action
/// changes the target.
[[nodiscard]] std::optional<double> ValueAt(const Animation& animation, AnimationAction::Kind kind,
                                            std::string_view target, double seconds);

/// Changes a document to how it is at a time. Pass a copy, and go through the times in order: a
/// mechanism that could go two ways then goes on in the way it began.
CommandResult ShowAt(ICommandSession& copy, const Animation& animation, double seconds);

} // namespace spark3d::document
