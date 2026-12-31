#pragma once

#include "spark3d/motion/study_scene.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::motion {

struct MotionResult {
    static constexpr int kPicturesPerSecond = 60;

    StudyScene model;
    std::vector<Moment> moments; // From 0 on, at steady distances
    bool isWhole = true;         // Else it was stopped before its end

    /// The one that is nearest to a time.
    [[nodiscard]] const Moment& At(double seconds) const;
};

/// Works out the whole motion. `goOn` gets how much is done, from 0 to 1, and returns false to stop.
[[nodiscard]] kernel::Result<MotionResult> RunMotion(StudyScene model, double seconds, const std::function<bool(double)>& goOn = {});

/// A value over time
struct Curve {
    enum class Of { Height, Speed, Acceleration, Turning, JointForce, JointMoment, JointTurn, JointSlide, MotorEffort, MotorPower, SpringForce };
    Of of = Of::Speed;
    std::size_t number = 0; // Of the body, the joint, the motor or the spring
    std::string name;       // "Speed of Crank"
    std::string unit;
    std::vector<double> values; // One for each moment
};
/// All that a result has to show. Without the parts and the values that stay the same.
[[nodiscard]] std::vector<Curve> CurvesOf(const MotionResult& result);

/// A table with the time and the curves, for a spreadsheet.
[[nodiscard]] std::string ToCsv(const MotionResult& result, const std::vector<Curve>& curves);

/// What the motion comes to, in whole sentences: the most that a joint carries, what the motors need, the fastest part.
[[nodiscard]] std::vector<std::string> InWords(const MotionResult& result);

} // namespace spark3d::motion
