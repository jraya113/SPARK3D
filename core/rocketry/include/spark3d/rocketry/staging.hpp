#pragma once

#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <vector>

namespace spark3d::rocketry {

/// The motor of a stage that drops off, and what happens after its burnout.
struct Booster {
    Motor motor;
    double dropDelay = 0.0;  ///< From burnout until it drops off, in seconds.
    double lightDelay = 0.0; ///< From there until the stage in front lights its motor.
};

/// The motors of all stages. Each stage lights its motors together.
struct MotorPlan {
    MotorPlan() = default;
    MotorPlan(Motor only) : top(std::move(only)) {} // NOLINT: a rocket with one stage needs only a motor

    Motor top;
    /// From the front to the back. The last one lights first.
    std::vector<Booster> boosters;

    /// Counts from the nose, as in `RocketDesign`.
    [[nodiscard]] const Motor& Of(int stage) const;
    [[nodiscard]] int StageCount() const { return static_cast<int>(boosters.size()) + 1; }
};

/// In seconds after the first motor lights.
struct StageTimes {
    double ignition = 0.0;
    double burnout = 0.0;
    double drop = 0.0; ///< The top stage never drops, so this is its burnout there.
};
/// Counts from the nose.
[[nodiscard]] std::vector<StageTimes> TimesOf(const MotorPlan& plan);

/// A rocket with its motors at any moment of its flight, as it burns and drops its stages.
class StagedRocket {
public:
    /// The design must have no `Problems()`, and as many stages as the plan.
    StagedRocket(const RocketDesign& design, const MotorPlan& plan);

    [[nodiscard]] int StageCount() const { return static_cast<int>(stages_.size()); }
    [[nodiscard]] const StageTimes& Times(int stage) const { return At(stage).times; }
    /// The stage at the back at this time.
    [[nodiscard]] int LastStage(double time) const;

    [[nodiscard]] double Thrust(double time) const;
    [[nodiscard]] double Mass(double time) const;
    /// From the nose tip.
    [[nodiscard]] double CenterOfGravity(double time) const;
    /// Of the rocket with this stage at the back.
    [[nodiscard]] const RocketAerodynamics& Aerodynamics(int lastStage) const { return At(lastStage).aerodynamics; }
    /// The parts of one stage alone, without its motors.
    [[nodiscard]] const MassProperties& Empty(int stage) const { return At(stage).empty; }
    /// All motors of a stage.
    [[nodiscard]] double MotorMass(int stage, double time) const;
    [[nodiscard]] double MotorCenter(int stage) const { return At(stage).motorCenter; }
    /// Moments of inertia of the motors of a stage about their own center, with half of the propellant.
    [[nodiscard]] MassProperties MotorInertia(int stage) const;
    /// Body diameters between the balance and pressure points when this stage has come to the back.
    [[nodiscard]] double Margin(int lastStage) const;

private:
    struct Stage {
        Motor motor;
        int count = 1;
        double motorCenter = 0.0;
        StageTimes times;
        MassProperties empty;
        RocketAerodynamics aerodynamics;
    };
    [[nodiscard]] const Stage& At(int stage) const { return stages_[static_cast<std::size_t>(stage)]; }

    std::vector<Stage> stages_;
};

} // namespace spark3d::rocketry
