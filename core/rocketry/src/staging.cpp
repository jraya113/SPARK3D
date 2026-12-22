#include "spark3d/rocketry/staging.hpp"

#include <algorithm>
#include <limits>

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
        const Motor& motor = plan.Of(i);
        const MotorMount mount = design.MountOf(i);
        stages_.push_back({motor, mount.count, mount.aftPosition - 0.5 * motor.length,
                           times[static_cast<std::size_t>(i)], StageMass(design, i)});
    }

    for (std::size_t i = 0; i < design.sides.size(); ++i) {
        const SideGroup& group = design.sides[i];
        const StageTimes& carrier = Times(group.stage);
        const double leaves = group.stage > 0 ? carrier.drop : std::numeric_limits<double>::infinity();
        const SideMotors motors = i < plan.sides.size() ? plan.sides[i] : SideMotors{};
        const MotorMount mount = group.design.MountOf(0);
        Side side;
        side.motor = motors.motor;
        side.stage = group.stage;
        side.count = group.count * mount.count;
        side.times.ignition = carrier.ignition + std::max(0.0, motors.lightDelay);
        side.times.burnout = side.times.ignition + (side.motor ? side.motor->BurnTime() : 0.0);
        side.times.drop = group.dropsOff && side.motor ? std::min(leaves, side.times.burnout + std::max(0.0, motors.dropDelay)) : leaves;
        if (group.dropsOff) {
            side.empty = SideMass(group);
        }
        if (side.motor) {
            const Motor& motor = *side.motor;
            const double start = mount.aftPosition - motor.length;
            const double each = 0.5 * (motor.totalMass + motor.Mass(motor.BurnTime()));
            side.motorCenter = group.position + start + 0.5 * motor.length;
            side.motorInertia = AroundRocket(
                group, CylinderMass(mount.count * each, start, motor.length, 0.5 * motor.diameter));
        }
        sides_.push_back(std::move(side));
    }

    std::vector<double> starts{0.0};
    for (int i = 1; i < StageCount(); ++i) {
        starts.push_back(Times(i).drop);
    }
    for (const Side& side : sides_) {
        starts.push_back(side.times.drop);
    }
    std::ranges::sort(starts);
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    std::erase(starts, std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < starts.size(); ++i) {
        const int last = LastStage(starts[i]);
        RocketDesign kept = design.UpTo(last);
        kept.sides.clear();
        for (std::size_t k = 0; k < design.sides.size(); ++k) {
            if (HasSide(static_cast<int>(k), starts[i])) {
                kept.sides.push_back(design.sides[k]);
            }
        }
        phases_.push_back({starts[i], i + 1 < starts.size() ? starts[i + 1] : std::numeric_limits<double>::infinity(),
                           last, RocketAerodynamics(kept)});
    }
}

bool StagedRocket::HasSide(int side, double time) const {
    return SideAt(side).stage <= LastStage(time) && time < SideAt(side).times.drop;
}

double StagedRocket::FirstBurnout() const {
    double burnout = Times(StageCount() - 1).burnout;
    for (const Side& side : sides_) {
        if (side.stage == StageCount() - 1) {
            burnout = std::max(burnout, std::min(side.times.burnout, side.times.drop));
        }
    }
    return burnout;
}

double StagedRocket::LastBurnout() const {
    double burnout = Times(0).burnout;
    for (const Side& side : sides_) {
        burnout = std::max(burnout, std::min(side.times.burnout, side.times.drop));
    }
    return burnout;
}

std::size_t StagedRocket::PhaseAt(double time) const {
    std::size_t phase = 0;
    while (phase + 1 < phases_.size() && time >= phases_[phase + 1].start) {
        ++phase;
    }
    return phase;
}

double StagedRocket::PhaseMargin(std::size_t phase) const {
    return StabilityMargin(phases_[phase].aerodynamics, CenterOfGravity(phases_[phase].start));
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
    for (int i = 0; i < SideCount(); ++i) {
        const Side& side = SideAt(i);
        const double since = time - side.times.ignition;
        thrust += side.motor && since >= 0.0 && HasSide(i, time) ? side.count * side.motor->Thrust(since) : 0.0;
    }
    return thrust;
}

double StagedRocket::MotorMass(int stage, double time) const {
    if (stage > LastStage(time)) {
        return 0.0;
    }
    return At(stage).count * At(stage).motor.Mass(std::max(0.0, time - At(stage).times.ignition));
}

double StagedRocket::SideMotorMass(int side, double time) const {
    const Side& s = SideAt(side);
    return s.motor && HasSide(side, time) ? s.count * s.motor->Mass(std::max(0.0, time - s.times.ignition)) : 0.0;
}

double StagedRocket::Mass(double time) const {
    double mass = 0.0;
    for (int i = LastStage(time); i >= 0; --i) {
        mass += At(i).empty.mass + MotorMass(i, time);
    }
    for (int i = 0; i < SideCount(); ++i) {
        mass += HasSide(i, time) ? SideAt(i).empty.mass + SideMotorMass(i, time) : 0.0;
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
    for (int i = 0; i < SideCount(); ++i) {
        if (HasSide(i, time)) {
            const Side& side = SideAt(i);
            const double motors = SideMotorMass(i, time);
            mass += side.empty.mass + motors;
            moment += side.empty.mass * side.empty.centerOfGravity + motors * side.motorCenter;
        }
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
    return PhaseMargin(PhaseAt(from));
}

} // namespace spark3d::rocketry
