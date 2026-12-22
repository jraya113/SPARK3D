#include "spark3d/rocketry/staging.hpp"

#include <algorithm>

namespace spark3d::rocketry {

const Motor& MotorPlan::Of(int stage) const {
    return stage <= 0 ? top : boosters[static_cast<std::size_t>(stage) - 1].motor;
}

std::vector<StageTimes> TimesOf(const MotorPlan& plan) {
    std::vector<StageTimes> times(static_cast<std::size_t>(plan.StageCount()));
    double ignition = 0.0;
    for (std::size_t i = times.size(); i-- > 0;) {
        StageTimes& t = times[i];
        t.ignition = ignition;
        t.burnout = ignition + plan.Of(static_cast<int>(i)).BurnTime();
        t.drop = t.burnout;
        if (i > 0) {
            const Booster& booster = plan.boosters[i - 1];
            t.drop += std::max(0.0, booster.dropDelay);
            ignition = t.drop + std::max(0.0, booster.lightDelay);
        }
    }
    return times;
}

StagedRocket::StagedRocket(const RocketDesign& design, const MotorPlan& plan) {
    const auto times = TimesOf(plan);
    stages_.reserve(times.size());
    for (int i = 0; i < plan.StageCount(); ++i) {
        const RocketDesign kept = design.UpTo(i);
        const Motor& motor = plan.Of(i);
        const MotorMount mount = design.MountOf(i);
        stages_.push_back({motor, mount.count, mount.aftPosition - 0.5 * motor.length,
                           times[static_cast<std::size_t>(i)], StageMass(design, i), RocketAerodynamics(kept)});
    }
}

int StagedRocket::LastStage(double time) const {
    int stage = StageCount() - 1;
    while (stage > 0 && time >= At(stage).times.drop) {
        --stage;
    }
    return stage;
}

double StagedRocket::Thrust(double time) const {
    double thrust = 0.0;
    for (int i = LastStage(time); i >= 0; --i) {
        const double since = time - At(i).times.ignition;
        thrust += since >= 0.0 ? At(i).count * At(i).motor.Thrust(since) : 0.0;
    }
    return thrust;
}

double StagedRocket::MotorMass(int stage, double time) const {
    if (stage > LastStage(time)) {
        return 0.0;
    }
    return At(stage).count * At(stage).motor.Mass(std::max(0.0, time - At(stage).times.ignition));
}

double StagedRocket::Mass(double time) const {
    double mass = 0.0;
    for (int i = LastStage(time); i >= 0; --i) {
        mass += At(i).empty.mass + MotorMass(i, time);
    }
    return mass;
}

double StagedRocket::CenterOfGravity(double time) const {
    double mass = 0.0;
    double moment = 0.0;
    for (int i = LastStage(time); i >= 0; --i) {
        const double motors = MotorMass(i, time);
        mass += At(i).empty.mass + motors;
        moment += At(i).empty.mass * At(i).empty.centerOfGravity + motors * At(i).motorCenter;
    }
    return mass > 0.0 ? moment / mass : 0.0;
}

MassProperties StagedRocket::MotorInertia(int stage) const {
    const Stage& s = At(stage);
    const double each = 0.5 * (s.motor.totalMass + s.motor.Mass(s.motor.BurnTime()));
    return CylinderMass(s.count * each, s.motorCenter - 0.5 * s.motor.length, s.motor.length, 0.5 * s.motor.diameter);
}

double StagedRocket::Margin(int lastStage) const {
    const double from = lastStage + 1 < StageCount() ? Times(lastStage + 1).drop : 0.0;
    return StabilityMargin(Aerodynamics(lastStage), CenterOfGravity(from));
}

} // namespace spark3d::rocketry
