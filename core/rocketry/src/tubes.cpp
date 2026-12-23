#include "spark3d/rocketry/tubes.hpp"

#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::rocketry {

namespace {

bool IsTube(const BodySection& section) { return section.foreRadius == section.aftRadius; }

/// What moves the rocket at one moment.
struct Loads {
    double push = 0.0;     ///< What a kilogram presses on the parts behind it, in newton.
    double drag = 0.0;     ///< Without the low pressure behind the tail, which pulls.
    double pressure = 0.0; ///< Dynamic pressure times the reference area and the tilt.
};

/// The rocket between two drops, cut across its axis.
class Beam {
public:
    Beam(std::vector<PlacedMass> parts, std::vector<NormalForce> air) : parts_(std::move(parts)), air_(std::move(air)) {
        for (const PlacedMass& part : parts_) {
            mass_ += part.mass.mass;
            center_ += part.mass.mass * part.mass.centerOfGravity;
        }
        center_ /= std::max(mass_, 1.0e-12);
        double inertia = 0.0;
        double turn = 0.0;
        double side = 0.0;
        for (const PlacedMass& part : parts_) {
            const double arm = part.mass.centerOfGravity - center_;
            inertia += part.mass.mass * (arm * arm + Spread(part.back - part.front));
        }
        for (const NormalForce& force : air_) {
            side += force.slope;
            turn += force.slope * (center_ - force.centerOfPressure);
        }
        sideways_ = side / std::max(mass_, 1.0e-12);
        turning_ = turn / std::max(inertia, 1.0e-12);
    }

    /// The share of the strength that is used where the tube is cut at `x`.
    [[nodiscard]] double Share(double x, const Loads& loads, const TubeStrength& strength) const {
        double front = 0.0;
        double moment = 0.0;
        for (const NormalForce& force : air_) {
            moment += force.slope * std::max(0.0, x - force.centerOfPressure);
        }
        for (const PlacedMass& part : parts_) {
            if (part.front >= x) {
                continue;
            }
            double mass = part.mass.mass;
            double center = part.mass.centerOfGravity;
            double length = part.back - part.front;
            if (part.back > x) { // Cut through, as if its weight were spread evenly
                mass *= (x - part.front) / length;
                length = x - part.front;
                center = part.front + 0.5 * length;
            }
            front += mass;
            // Each piece resists being moved sideways and turned.
            moment -= mass * ((sideways_ + turning_ * (center_ - center)) * (x - center) + turning_ * Spread(length));
        }
        const double force = std::max(0.0, loads.drag + front * loads.push);
        return force / strength.force + std::abs(moment) * loads.pressure / strength.moment;
    }

private:
    static double Spread(double length) { return length * length / 12.0; }

    std::vector<PlacedMass> parts_;
    std::vector<NormalForce> air_;
    double mass_ = 0.0;
    double center_ = 0.0;
    double sideways_ = 0.0; ///< Acceleration for each newton of pressure
    double turning_ = 0.0;
};

} // namespace

std::optional<TubeStrength> StrengthOf(const BodySection& tube) {
    const double wall = std::min(tube.wallThickness, tube.foreRadius);
    if (!IsTube(tube) || tube.youngsModulus <= 0.0 || tube.crushStrength <= 0.0 || wall <= 0.0) {
        return std::nullopt;
    }
    const double radius = tube.foreRadius - 0.5 * wall; // To the middle of the wall
    const double phi = std::sqrt(radius / wall) / 16.0;
    const double perfect = 0.605 * tube.youngsModulus * wall / radius;
    const auto stress = [&](double scatter) {
        return std::min(tube.crushStrength, perfect * (1.0 - scatter * (1.0 - std::exp(-phi))));
    };
    return TubeStrength{2.0 * std::numbers::pi * radius * wall * stress(0.901),
                        std::numbers::pi * radius * radius * wall * stress(0.731)};
}

std::vector<TubeCheck> CheckTubes(const RocketDesign& design) {
    std::vector<TubeCheck> checks;
    const auto add = [&](const RocketDesign& one) {
        for (const BodySection& section : one.body) {
            if (IsTube(section)) {
                checks.push_back({section.name, StrengthOf(section), 0.0});
            }
        }
    };
    add(design);
    for (const SideGroup& side : design.sides) {
        add(side.design);
    }
    return checks;
}

std::vector<TubeCheck> CheckTubes(const RocketDesign& design,
                                  const MotorPlan& motors,
                                  const VerticalFlight& flight,
                                  const LaunchConditions& conditions) {
    constexpr int kPieces = 8;
    auto checks = CheckTubes(design);
    const StagedRocket rocket(design, motors);
    std::vector<std::vector<PlacedMass>> stages;
    for (int i = 0; i < design.StageCount(); ++i) {
        stages.push_back(PartsOf(design, i));
    }

    for (const VerticalFlight::Moment& now : flight.moments) {
        const StagedRocket::Phase& phase = rocket.Phases()[rocket.PhaseAt(now.time)];
        std::vector<PlacedMass> parts;
        const auto addMotors = [&](double mass, double center, double length) {
            if (mass > 0.0) {
                parts.push_back({center - 0.5 * length, center + 0.5 * length, {mass, center}});
            }
        };
        for (int i = 0; i <= phase.lastStage; ++i) {
            const auto& own = stages[static_cast<std::size_t>(i)];
            parts.insert(parts.end(), own.begin(), own.end());
            addMotors(rocket.MotorMass(i, now.time), rocket.MotorCenter(i), motors.Of(i).length);
        }
        for (int i = 0; i < rocket.SideCount(); ++i) {
            const SideGroup& side = design.sides[static_cast<std::size_t>(i)];
            if (!rocket.HasSide(i, now.time)) {
                continue;
            }
            if (side.dropsOff) {
                parts.push_back({side.position, side.position + side.design.BodyLength(), rocket.SideEmpty(i)});
            }
            if (const double mass = rocket.SideMotorMass(i, now.time); mass > 0.0) {
                addMotors(mass, rocket.SideMotorCenter(i), motors.sides[static_cast<std::size_t>(i)].motor->length);
            }
        }

        const Air air = StandardAir(conditions.siteHeight + now.height, conditions.temperature, conditions.pressure);
        const DragCoefficients drag = phase.aerodynamics.Drag(now.speed, air);
        const double area = 0.5 * air.density * now.speed * now.speed * phase.aerodynamics.ReferenceArea();
        const Loads loads{(rocket.Thrust(now.time) - area * drag.Total()) / rocket.Mass(now.time),
                          area * (drag.friction + drag.pressure), area * kTubeLoadAngle * std::numbers::pi / 180.0};
        const Beam beam(std::move(parts), phase.aerodynamics.NormalParts(now.speed / air.soundSpeed));
        std::size_t next = 0;
        double start = 0.0;
        for (const BodySection& section : design.body) {
            if (section.stage > phase.lastStage) {
                break;
            }
            if (IsTube(section)) {
                TubeCheck& check = checks[next++];
                for (int i = 0; check.strength && i <= kPieces; ++i) {
                    check.share = std::max(check.share, beam.Share(start + section.length * i / kPieces, loads, *check.strength));
                }
            }
            start += section.length;
        }
    }

    std::size_t next = static_cast<std::size_t>(std::ranges::count_if(design.body, IsTube));
    for (std::size_t i = 0; i < design.sides.size(); ++i) {
        const auto* motor = i < motors.sides.size() && motors.sides[i].motor ? &*motors.sides[i].motor : nullptr;
        const double thrust = motor && flight.liftsOff ? design.sides[i].design.MountOf(0).count * motor->PeakThrust() : 0.0;
        for (const BodySection& section : design.sides[i].design.body) {
            if (IsTube(section)) {
                TubeCheck& check = checks[next++];
                check.share = check.strength ? thrust / check.strength->force : 0.0;
            }
        }
    }
    return checks;
}

} // namespace spark3d::rocketry
