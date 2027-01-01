#include "spark3d/rocketry/rocket_flight.hpp"

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/flight/flight_engine.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/staging.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::rocketry {

namespace {

using flight::FlightSample;
using flight::Quaternion;
using kernel::Vec3;

constexpr double kDegrees = std::numbers::pi / 180.0;
constexpr double kLongestStep = 0.002;
constexpr double kShortestStep = 0.0002;
constexpr double kSampleTime = 0.02;
/// The turning of a rocket under its parachute dies out within about this many seconds.
constexpr double kSwingTime = 0.5;
/// Below this airspeed the angle to the air says little, as at the top of the flight.
constexpr double kFlyingSpeed = 15.0;

double Length(const Vec3& v) {
    return std::hypot(v.x, v.y, v.z);
}

/// A horizontal direction in the world: X north, Y west, Z up.
Vec3 Compass(double degrees) {
    return {std::cos(degrees * kDegrees), -std::sin(degrees * kDegrees), 0.0};
}

double Gravity(double altitude) {
    return constants::kStandardGravity * std::pow(constants::kEarthRadius / (constants::kEarthRadius + altitude), 2);
}

/// Moments of inertia of what is left at this time. The propellant counts half.
struct Inertias {
    double roll = 0.0;
    double pitch = 0.0;
};
Inertias InertiasOf(const StagedRocket& rocket, double time) {
    MassProperties all;
    for (int i = 0; i <= rocket.LastStage(time); ++i) {
        all.Add(rocket.Empty(i));
        all.Add(rocket.MotorInertia(i));
    }
    for (int i = 0; i < rocket.SideCount(); ++i) {
        if (rocket.HasSide(i, time)) {
            all.Add(rocket.SideEmpty(i));
            all.Add(rocket.SideMotorInertia(i));
        }
    }
    return {all.rollInertia, all.pitchInertia};
}

/// A fast rocket swings quickly, and needs short steps to be followed. Always a fraction of
/// `kSampleTime`.
double StepFor(const StagedRocket& rocket, const VerticalFlight& straight) {
    double swing = 1.0; // Radians per second
    const auto& phases = rocket.Phases();
    for (std::size_t i = 0; i < phases.size(); ++i) {
        // At burnout it is fast and its center of gravity lies the farthest forward.
        const RocketAerodynamics& aerodynamics = phases[i].aerodynamics;
        const double end = std::max(phases[i].start, std::min(phases[i].end, rocket.LastBurnout()) - 1e-6);
        const double balance = rocket.CenterOfGravity(end);
        const NormalForce normal = aerodynamics.Normal(straight.maxMach);
        const double stiffness = straight.highestPressures[i] * aerodynamics.ReferenceArea() * normal.slope
                                 * std::abs(normal.centerOfPressure - balance);
        swing = std::max(swing, std::sqrt(std::abs(stiffness) / InertiasOf(rocket, end).pitch));
    }
    const double step = std::clamp(0.12 / swing, kShortestStep, kLongestStep);
    return kSampleTime / std::ceil(kSampleTime / step - 1e-9);
}

/// The point masses that stand for the motors and for the stages that drop off. JSBSim only lets
/// point masses change during a flight, and they have no inertia of their own, so each stage is
/// two of them, as far apart as gives its inertia.
std::vector<flight::PointMass> MovingMasses(const StagedRocket& rocket, double time) {
    std::vector<flight::PointMass> masses;
    const int last = rocket.LastStage(time);
    for (int i = 0; i < rocket.StageCount(); ++i) {
        masses.push_back({rocket.MotorMass(i, time), {-rocket.MotorCenter(i), 0.0, 0.0}});
        if (i == 0) {
            continue;
        }
        const MassProperties& empty = rocket.Empty(i);
        const double inertia = empty.pitchInertia + rocket.MotorInertia(i).pitchInertia;
        const double away = empty.mass > 0.0 ? std::sqrt(inertia / empty.mass) : 0.0;
        for (const double side : {-1.0, 1.0}) {
            masses.push_back({i <= last ? 0.5 * empty.mass : 0.0, {-empty.centerOfGravity + side * away, 0.0, 0.0}});
        }
    }
    // Side boosters also have a large inertia around the long axis: four masses in a cross, two of
    // them in front and two behind.
    for (int i = 0; i < rocket.SideCount(); ++i) {
        masses.push_back({rocket.SideMotorMass(i, time), {-rocket.SideMotorCenter(i), 0.0, 0.0}});
        const MassProperties& empty = rocket.SideEmpty(i);
        if (empty.mass <= 0.0) {
            continue; // Pods that stay on
        }
        const double roll = empty.rollInertia + rocket.SideMotorInertia(i).rollInertia;
        const double pitch = empty.pitchInertia + rocket.SideMotorInertia(i).pitchInertia;
        const double out = std::sqrt(roll / empty.mass);
        const double along = std::sqrt(std::max(0.0, pitch - 0.5 * roll) / empty.mass);
        const double each = rocket.HasSide(i, time) ? 0.25 * empty.mass : 0.0;
        for (const double side : {-1.0, 1.0}) {
            masses.push_back({each, {-empty.centerOfGravity + along, side * out, 0.0}});
            masses.push_back({each, {-empty.centerOfGravity - along, 0.0, side * out}});
        }
    }
    return masses;
}

bool CanBeUsed(const Parachute& parachute) {
    return parachute.dragArea >= 0.0 && std::isfinite(parachute.dragArea) && std::isfinite(parachute.height) &&
           parachute.delay >= 0.0;
}

/// Opens the parachutes of a launch during its flight.
class Recovery {
public:
    Recovery(const RocketLaunch& launch, double burnout) : launch_(launch), burnout_(burnout), due_(launch.parachutes.size()) {}

    /// Opens those whose time has come.
    void Update(const RocketFlight::Opening& now, bool isDescending, std::vector<std::optional<RocketFlight::Opening>>& openings) {
        for (std::size_t i = 0; i < due_.size(); ++i) {
            const Parachute& parachute = launch_.parachutes[i];
            if (!due_[i] && IsCalled(parachute, now, isDescending)) {
                due_[i] = now.time + parachute.delay;
            }
            if (due_[i] && !openings[i] && now.time >= *due_[i]) {
                openings[i] = now;
                dragArea_ += parachute.dragArea;
            }
        }
    }

    /// Of all that are open.
    [[nodiscard]] double DragArea() const { return dragArea_; }

private:
    [[nodiscard]] bool IsCalled(const Parachute& parachute, const RocketFlight::Opening& now, bool isDescending) const {
        switch (parachute.opening) {
        case ParachuteOpening::Charge: return launch_.ejectionDelay ? now.time >= burnout_ + *launch_.ejectionDelay : isDescending;
        case ParachuteOpening::Height: return isDescending && now.height <= parachute.height;
        case ParachuteOpening::Top: break;
        }
        return isDescending;
    }

    const RocketLaunch& launch_;
    double burnout_;
    double dragArea_ = 0.0;
    std::vector<std::optional<double>> due_; // When each opens, as soon as that is known
};

struct RailExit {
    double time = 0.0;
    double speed = 0.0;
    std::vector<std::pair<double, double>> travel; // Time and distance along the rail
    std::vector<double> speeds;
};

} // namespace

double RocketFlight::LandingDistance() const {
    return std::hypot(landingNorth, landingEast);
}

bool RocketFlight::HaveAllOpened() const {
    return !openings.empty() && std::ranges::all_of(openings, [](const auto& opening) { return opening.has_value(); });
}

kernel::Result<RocketFlight> FlyRocket(const RocketDesign& design, const MotorPlan& motors, const RocketLaunch& launch) {
    using Out = kernel::Result<RocketFlight>;
    if (launch.railTilt < 0.0 || launch.railTilt >= 80.0 || launch.site.railLength <= 0.0 || launch.windSpeed < 0.0 ||
        !(launch.dragFactor >= 0.0) || !std::ranges::all_of(launch.parachutes, CanBeUsed)) {
        return Out::Failure("The launch settings can't be used");
    }
    const StagedRocket rocket(design, motors);
    const auto airAt = [&](double height) {
        return StandardAir(launch.site.siteHeight + height, launch.site.temperature, launch.site.pressure);
    };

    RocketFlight flight;
    flight.burnoutTime = rocket.Times(0).burnout;
    flight.drops.resize(static_cast<std::size_t>(rocket.StageCount()));
    flight.sideDrops.resize(static_cast<std::size_t>(rocket.SideCount()));
    const double firstBurnout = rocket.FirstBurnout();
    const double stepTime = StepFor(rocket, EstimateVerticalFlight(design, motors, launch.site));

    // On the rail, the rocket can only slide.
    const double lean = std::cos(launch.railTilt * kDegrees);
    RailExit rail;
    double distance = 0.0;
    double speed = 0.0;
    double time = 0.0;
    for (long step = 0; distance < launch.site.railLength; ++step) {
        if (time > firstBurnout && speed <= 0.0) {
            return Out::Success(std::move(flight)); // Too weak
        }
        if (step % std::lround(kSampleTime / stepTime) == 0) {
            rail.travel.emplace_back(time, distance);
            rail.speeds.push_back(speed);
        }
        const double middle = time + 0.5 * stepTime;
        const RocketAerodynamics& aerodynamics = rocket.Aerodynamics(middle);
        const double drag = 0.5 * airAt(distance * lean).density * speed * speed * aerodynamics.ReferenceArea()
                            * launch.dragFactor * aerodynamics.Drag(speed, airAt(distance * lean)).Total();
        const double pull = (rocket.Thrust(middle) - drag) / rocket.Mass(middle)
                            - Gravity(launch.site.siteHeight) * lean;
        const double next = std::max(0.0, speed + pull * stepTime); // The pad holds it up.
        const double way = 0.5 * (speed + next) * stepTime;
        // The last step ends where the rail does.
        const double share = distance + way > launch.site.railLength ? (launch.site.railLength - distance) / way : 1.0;
        distance = share < 1.0 ? launch.site.railLength : distance + way;
        speed += share * (next - speed);
        time += share * stepTime;
    }
    flight.liftsOff = true;
    rail.time = time;
    rail.speed = speed;
    flight.railExitTime = time;
    flight.railExitSpeed = speed;

    flight::Vehicle vehicle;
    vehicle.name = "rocket";
    const RocketAerodynamics& whole = rocket.Aerodynamics(0.0);
    const MassProperties& top = rocket.Empty(0);
    const MassProperties topMotors = rocket.MotorInertia(0);
    vehicle.wingAreaM2 = whole.ReferenceArea();
    vehicle.wingSpanM = vehicle.chordM = whole.ReferenceDiameter();
    vehicle.massKg = top.mass;
    vehicle.centerOfGravity = {-top.centerOfGravity, 0.0, 0.0};
    vehicle.aerodynamicCenter = vehicle.centerOfGravity;
    vehicle.inertia = {top.rollInertia + topMotors.rollInertia, top.pitchInertia + topMotors.pitchInertia,
                       top.pitchInertia + topMotors.pitchInertia, 0.0};
    vehicle.pointMasses = MovingMasses(rocket, rail.time);
    auto engine = flight::FlightEngine::Load(vehicle, stepTime);
    if (!engine) {
        return Out::Failure(engine.error);
    }

    const Vec3 leaning = Compass(launch.railDirection);
    const double across = std::sin(launch.railTilt * kDegrees);
    const Vec3 up{across * leaning.x, across * leaning.y, lean}; // Along the rail
    const Vec3 towards = Compass(launch.windFrom + 180.0);
    const Vec3 wind{launch.windSpeed * towards.x, launch.windSpeed * towards.y, 0.0};

    // The rocket stands with its tail on the ground.
    const double standing = (design.Tail() - rocket.CenterOfGravity(0.0)) * lean;
    flight::FlightStart start;
    start.heightM = standing + distance * lean;
    start.headingDeg = launch.railDirection;
    start.pitchDeg = 90.0 - launch.railTilt;
    start.velocity = {speed * up.x, speed * up.y, speed * up.z};
    start.wind = wind;
    start.groundHeightM = launch.site.siteHeight;

    int last = rocket.StageCount() - 1;
    bool isDescending = false;
    flight.openings.resize(launch.parachutes.size());
    Recovery recovery(launch, flight.burnoutTime);
    const auto control = [&](flight::FlightEngine& engineNow, const FlightSample& now) {
        const double at = rail.time + now.time;
        if (now.heightAboveGround <= 0.0) {
            return false;
        }
        const Vec3 relative{now.velocity.x - wind.x, now.velocity.y - wind.y, now.velocity.z - wind.z};
        const Quaternion back{now.attitude.w, -now.attitude.x, -now.attitude.y, -now.attitude.z};
        Vec3 v = flight::Rotate(back, relative);
        // The force acts for the whole step that follows, so it is the one of a moment later. A
        // force that lags behind the turning would make a fast rocket swing more and more.
        const Vec3 turning = now.turnRate;
        v.y -= stepTime * (turning.z * v.x - turning.x * v.z);
        v.z -= stepTime * (turning.x * v.y - turning.y * v.x);
        const double airspeed = Length(v);
        const Air air = airAt(now.heightAboveGround - standing);
        const double mach = airspeed / air.soundSpeed;
        const double height = now.heightAboveGround - standing;
        for (; last > rocket.LastStage(at); --last) {
            flight.drops[static_cast<std::size_t>(last)] = {at, height};
        }
        for (int i = 0; i < rocket.SideCount(); ++i) {
            auto& drop = flight.sideDrops[static_cast<std::size_t>(i)];
            if (!drop && !rocket.HasSide(i, at)) {
                drop = {at, height};
            }
        }
        const RocketAerodynamics& aerodynamics = rocket.Aerodynamics(at);
        const double area = aerodynamics.ReferenceArea();
        const double balance = rocket.CenterOfGravity(at);
        const double sideways = std::hypot(v.y, v.z);
        const double tilt = std::atan2(sideways, v.x);

        const double ground = Length(now.velocity);
        if (!isDescending) {
            if (ground > flight.maxSpeed) {
                flight.maxSpeed = ground;
                flight.maxMach = mach;
            }
            if (airspeed > kFlyingSpeed) {
                flight.maxAngleOfAttack = std::max(flight.maxAngleOfAttack, tilt / kDegrees);
            }
            if (height > flight.apogee) {
                flight.apogeeTime = at;
                flight.apogee = height;
            }
            // Whatever happens before, the parachute waits in the top stage until its motor is lit.
            isDescending = now.velocity.z <= 0.0 && at >= rocket.Times(0).ignition;
        }
        recovery.Update({at, height, airspeed}, isDescending, flight.openings);

        const auto masses = MovingMasses(rocket, at);
        for (std::size_t i = 0; i < masses.size(); ++i) {
            engineNow.SetPointMass(i, masses[i]);
        }
        const double middle = at + 0.5 * stepTime;
        Vec3 force{rocket.Thrust(middle), 0.0, 0.0};
        Vec3 moment{};
        double acts = balance;
        if (recovery.DragArea() > 0.0) {
            const Inertias inertias = InertiasOf(rocket, at);
            const double drag = 0.5 * air.density * recovery.DragArea() * airspeed;
            force = {force.x - drag * v.x, -drag * v.y, -drag * v.z};
            moment = {-inertias.roll / kSwingTime * now.turnRate.x, -inertias.pitch / kSwingTime * now.turnRate.y,
                      -inertias.pitch / kSwingTime * now.turnRate.z};
        } else if (airspeed > 0.01) {
            const double push = 0.5 * air.density * airspeed * airspeed * area;
            force.x -= push * launch.dragFactor * aerodynamics.Drag(airspeed, air).Total() * std::cos(tilt);
            const NormalForce normal = aerodynamics.Normal(mach, tilt);
            if (sideways > 1e-9) {
                const double side = push * normal.slope * std::min(tilt, std::numbers::pi - tilt) / sideways;
                force.y = -side * v.y;
                force.z = -side * v.z;
            }
            acts = normal.centerOfPressure;
            // Turning moves the fins through the air sideways, which slows the turning.
            const double damping = push / airspeed * aerodynamics.TurnDamping(mach, balance);
            moment.y = -damping * now.turnRate.y;
            moment.z = -damping * now.turnRate.z;
        }
        engineNow.SetOutsideForce(force, {-acts, 0.0, 0.0}, moment);
        return true;
    };
    auto flown = flight::Fly(engine.value, start, launch.longestTime, kSampleTime, control);
    if (!flown) {
        return Out::Failure(flown.error);
    }
    auto& record = flown.value.record;
    if (record.empty()) {
        return Out::Failure("The flight has no result");
    }

    // The time on the rail goes in front of what JSBSim calculated.
    const FlightSample first = record.front();
    for (std::size_t i = 0; i < rail.travel.size(); ++i) {
        FlightSample sample;
        const auto [at, way] = rail.travel[i];
        sample.time = at;
        sample.position = {way * up.x, way * up.y, standing + way * up.z};
        sample.attitude = first.attitude;
        sample.velocity = {rail.speeds[i] * up.x, rail.speeds[i] * up.y, rail.speeds[i] * up.z};
        sample.heightAboveGround = sample.position.z;
        sample.airspeed = Length({sample.velocity.x - wind.x, sample.velocity.y - wind.y, sample.velocity.z});
        sample.massKg = rocket.Mass(at);
        flight.record.push_back(sample);
    }
    const Vec3 shift{distance * up.x, distance * up.y, 0.0};
    for (auto& sample : record) {
        sample.time += rail.time;
        sample.position.x += shift.x;
        sample.position.y += shift.y;
        flight.record.push_back(sample);
    }
    const FlightSample& landed = flight.record.back();
    flight.problem = flown.value.problem;
    if (landed.heightAboveGround <= 0.0) {
        flight.landingTime = landed.time;
        flight.landingSpeed = Length(landed.velocity);
        flight.landingNorth = landed.position.x;
        flight.landingEast = -landed.position.y;
    } else if (flight.problem.empty()) {
        flight.problem = "The rocket was still in the air when the calculation ended.";
    }
    return Out::Success(std::move(flight));
}

} // namespace spark3d::rocketry
