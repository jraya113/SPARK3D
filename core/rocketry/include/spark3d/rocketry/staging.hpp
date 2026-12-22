#pragma once

#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <optional>
#include <vector>

namespace spark3d::rocketry {

/// The motor of a stage that drops off, and what happens after its burnout.
struct Booster {
    Motor motor;
    double dropDelay = 0.0;  ///< From burnout until it drops off, in seconds.
    double lightDelay = 0.0; ///< From there until the stage in front lights its motor.
};

/// The motors of a group beside the rocket. Each of them has the same ones.
struct SideMotors {
    std::optional<Motor> motor; ///< Side boosters without one stay on.
    double dropDelay = 0.0;     ///< From burnout until the boosters drop off, in seconds.
    double lightDelay = 0.0;    ///< From the moment when the stage that carries them lights.
};

/// The motors of all stages. Each stage lights its motors together.
struct MotorPlan {
    MotorPlan() = default;
    MotorPlan(Motor only) : top(std::move(only)) {} // NOLINT: a rocket with one stage needs only a motor

    Motor top;
    /// From the front to the back. The last one lights first.
    std::vector<Booster> boosters;
    /// One for each entry of `RocketDesign::sides`.
    std::vector<SideMotors> sides;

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
    /// The design must have no `Problems()`, and as many stages and sides as the plan.
    StagedRocket(const RocketDesign& design, const MotorPlan& plan);

    [[nodiscard]] int StageCount() const { return static_cast<int>(stages_.size()); }
    [[nodiscard]] const StageTimes& Times(int stage) const { return At(stage).times; }
    /// The stage at the back at this time.
    [[nodiscard]] int LastStage(double time) const;

    [[nodiscard]] int SideCount() const { return static_cast<int>(sides_.size()); }
    /// What stays on drops with the stage that carries it, or never.
    [[nodiscard]] const StageTimes& SideTimes(int side) const { return SideAt(side).times; }
    [[nodiscard]] bool HasSide(int side, double time) const;
    /// When everything that lights on the pad has burnt out.
    [[nodiscard]] double FirstBurnout() const;
    /// When the last motor of all has burnt out.
    [[nodiscard]] double LastBurnout() const;

    /// The times between two drops, in which the rocket keeps its shape.
    struct Phase {
        double start = 0.0;
        double end = 0.0; ///< Infinite for the last one.
        int lastStage = 0;
        RocketAerodynamics aerodynamics;
    };
    /// In the order of the flight.
    [[nodiscard]] const std::vector<Phase>& Phases() const { return phases_; }
    [[nodiscard]] std::size_t PhaseAt(double time) const;
    /// Body diameters between the balance and pressure points when this phase starts.
    [[nodiscard]] double PhaseMargin(std::size_t phase) const;

    [[nodiscard]] double Thrust(double time) const;
    [[nodiscard]] double Mass(double time) const;
    /// From the nose tip.
    [[nodiscard]] double CenterOfGravity(double time) const;
    [[nodiscard]] const RocketAerodynamics& Aerodynamics(double time) const { return phases_[PhaseAt(time)].aerodynamics; }
    /// The parts of one stage alone, without its motors.
    [[nodiscard]] const MassProperties& Empty(int stage) const { return At(stage).empty; }
    /// All motors of a stage.
    [[nodiscard]] double MotorMass(int stage, double time) const;
    [[nodiscard]] double MotorCenter(int stage) const { return At(stage).motorCenter; }
    /// Moments of inertia of the motors of a stage about their own center, with half of the propellant.
    [[nodiscard]] MassProperties MotorInertia(int stage) const;
    /// A group of side boosters that drops off, without its motors. Pods count with their stage.
    [[nodiscard]] const MassProperties& SideEmpty(int side) const { return SideAt(side).empty; }
    [[nodiscard]] double SideMotorMass(int side, double time) const;
    [[nodiscard]] double SideMotorCenter(int side) const { return SideAt(side).motorCenter; }
    [[nodiscard]] const MassProperties& SideMotorInertia(int side) const { return SideAt(side).motorInertia; }
    /// Body diameters between the balance and pressure points when this stage has come to the back.
    [[nodiscard]] double Margin(int lastStage) const;

private:
    struct Stage {
        Motor motor;
        int count = 1;
        double motorCenter = 0.0;
        StageTimes times;
        MassProperties empty;
    };
    struct Side {
        std::optional<Motor> motor;
        int count = 1; ///< Motors in all of them together
        int stage = 0;
        double motorCenter = 0.0;
        StageTimes times;
        MassProperties empty;
        MassProperties motorInertia;
    };
    [[nodiscard]] const Stage& At(int stage) const { return stages_[static_cast<std::size_t>(stage)]; }

    [[nodiscard]] const Side& SideAt(int side) const { return sides_[static_cast<std::size_t>(side)]; }

    std::vector<Stage> stages_;
    std::vector<Side> sides_;
    std::vector<Phase> phases_;
};

} // namespace spark3d::rocketry
