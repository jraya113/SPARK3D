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

namespace {

/// Follows a rocket from the rail to the ground
class FlightOfRocket {
public:
    FlightOfRocket(const RocketDesign& design, const MotorPlan& motors, const RocketLaunch& launch)
        : design_(design), motors_(motors), launch_(launch) {}

    kernel::Result<RocketFlight> Run();

private:
    using Out = kernel::Result<RocketFlight>;

    Air AirAt(double height);
    std::optional<kernel::Result<RocketFlight>> LeaveRail();
    std::string MakeVehicle();
    bool Control(flight::FlightEngine& engineNow, const FlightSample& now);
    kernel::Result<RocketFlight> RecordFlight();

    const RocketDesign& design_;
    const MotorPlan& motors_;
    const RocketLaunch& launch_;
    std::optional<StagedRocket> rocket_;
    RocketFlight flight_;
    double firstBurnout_ = 0.0;
    double stepTime_ = 0.0;
    double lean_ = 0.0;
    RailExit rail_;
    double distance_ = 0.0;
    double speed_ = 0.0;
    kernel::Result<flight::FlightEngine> engine_;
    Vec3 up_;
    Vec3 wind_;
    double standing_ = 0.0;
    int last_ = 0;
    bool isDescending_ = false;
    std::optional<Recovery> recovery_;
    kernel::Result<flight::Flight> flown_;
    flight::FlightRecord* record_ = nullptr;
    FlightSample first_;
};

kernel::Result<RocketFlight> FlightOfRocket::Run() {
    if (launch_.railTilt < 0.0 || launch_.railTilt >= 80.0 || launch_.site.railLength <= 0.0 || launch_.windSpeed < 0.0 ||
        !(launch_.dragFactor >= 0.0) || !std::ranges::all_of(launch_.parachutes, CanBeUsed)) {
        return Out::Failure("The launch settings can't be used");
    }
    rocket_.emplace(design_, motors_);

    flight_.burnoutTime = rocket_->Times(0).burnout;
    flight_.drops.resize(static_cast<std::size_t>(rocket_->StageCount()));
    flight_.sideDrops.resize(static_cast<std::size_t>(rocket_->SideCount()));
    firstBurnout_ = rocket_->FirstBurnout();
    stepTime_ = StepFor((*rocket_), EstimateVerticalFlight(design_, motors_, launch_.site));

    if (auto early = LeaveRail()) {
        return std::move(*early);
    }

    if (const std::string problem = MakeVehicle(); !problem.empty()) {
        return Out::Failure(problem);
    }

    const Vec3 leaning = Compass(launch_.railDirection);
    const double across = std::sin(launch_.railTilt * kDegrees);
    up_ = Vec3{across * leaning.x, across * leaning.y, lean_}; // Along the rail
    const Vec3 towards = Compass(launch_.windFrom + 180.0);
    wind_ = Vec3{launch_.windSpeed * towards.x, launch_.windSpeed * towards.y, 0.0};

    // The rocket stands with its tail on the ground.
    standing_ = (design_.Tail() - rocket_->CenterOfGravity(0.0)) * lean_;
    flight::FlightStart start;
    start.heightM = standing_ + distance_ * lean_;
    start.headingDeg = launch_.railDirection;
    start.pitchDeg = 90.0 - launch_.railTilt;
    start.velocity = {speed_ * up_.x, speed_ * up_.y, speed_ * up_.z};
    start.wind = wind_;
    start.groundHeightM = launch_.site.siteHeight;

    last_ = rocket_->StageCount() - 1;
    flight_.openings.resize(launch_.parachutes.size());
    recovery_.emplace(launch_, flight_.burnoutTime);
    flown_ = flight::Fly(engine_.value, start, launch_.longestTime, kSampleTime,
                         [this](flight::FlightEngine& engineNow, const FlightSample& now) { return Control(engineNow, now); });
    if (!flown_) {
        return Out::Failure(flown_.error);
    }
    record_ = &flown_.value.record;
    if (record_->empty()) {
        return Out::Failure("The flight has no result");
    }

    // The time on the rail goes in front of what JSBSim calculated.
    first_ = record_->front();
    return RecordFlight();
}

Air FlightOfRocket::AirAt(double height) {
    return StandardAir(launch_.site.siteHeight + height, launch_.site.temperature, launch_.site.pressure);
}

std::optional<kernel::Result<RocketFlight>> FlightOfRocket::LeaveRail() {
    // On the rail, the rocket can only slide.
    lean_ = std::cos(launch_.railTilt * kDegrees);
    double time = 0.0;
    for (long step = 0; distance_ < launch_.site.railLength; ++step) {
        if (time > firstBurnout_ && speed_ <= 0.0) {
            return Out::Success(std::move(flight_)); // Too weak
        }
        if (step % std::lround(kSampleTime / stepTime_) == 0) {
            rail_.travel.emplace_back(time, distance_);
            rail_.speeds.push_back(speed_);
        }
        const double middle = time + 0.5 * stepTime_;
        const RocketAerodynamics& aerodynamics = rocket_->Aerodynamics(middle);
        const double drag = 0.5 * AirAt(distance_ * lean_).density * speed_ * speed_ * aerodynamics.ReferenceArea() *
                            launch_.dragFactor * aerodynamics.Drag(speed_, AirAt(distance_ * lean_)).Total();
        const double pull = (rocket_->Thrust(middle) - drag) / rocket_->Mass(middle) - Gravity(launch_.site.siteHeight) * lean_;
        const double next = std::max(0.0, speed_ + pull * stepTime_); // The pad holds it up.
        const double way = 0.5 * (speed_ + next) * stepTime_;
        // The last step ends where the rail does.
        const double share = distance_ + way > launch_.site.railLength ? (launch_.site.railLength - distance_) / way : 1.0;
        distance_ = share < 1.0 ? launch_.site.railLength : distance_ + way;
        speed_ += share * (next - speed_);
        time += share * stepTime_;
    }
    flight_.liftsOff = true;
    rail_.time = time;
    rail_.speed = speed_;
    flight_.railExitTime = time;
    flight_.railExitSpeed = speed_;
    return std::nullopt;
}

std::string FlightOfRocket::MakeVehicle() {
    flight::Vehicle vehicle;
    vehicle.name = "rocket";
    const RocketAerodynamics& whole = rocket_->Aerodynamics(0.0);
    const MassProperties& top = rocket_->Empty(0);
    const MassProperties topMotors = rocket_->MotorInertia(0);
    vehicle.wingAreaM2 = whole.ReferenceArea();
    vehicle.wingSpanM = vehicle.chordM = whole.ReferenceDiameter();
    vehicle.massKg = top.mass;
    vehicle.centerOfGravity = {-top.centerOfGravity, 0.0, 0.0};
    vehicle.aerodynamicCenter = vehicle.centerOfGravity;
    vehicle.inertia = {top.rollInertia + topMotors.rollInertia, top.pitchInertia + topMotors.pitchInertia,
                       top.pitchInertia + topMotors.pitchInertia, 0.0};
    vehicle.pointMasses = MovingMasses((*rocket_), rail_.time);
    engine_ = flight::FlightEngine::Load(vehicle, stepTime_);
    if (!engine_) {
        return engine_.error;
    }
    return {};
}

bool FlightOfRocket::Control(flight::FlightEngine& engineNow, const FlightSample& now) {
    const double at = rail_.time + now.time;
    if (now.heightAboveGround <= 0.0) {
        return false;
    }
    const Vec3 relative{now.velocity.x - wind_.x, now.velocity.y - wind_.y, now.velocity.z - wind_.z};
    const Quaternion back{now.attitude.w, -now.attitude.x, -now.attitude.y, -now.attitude.z};
    Vec3 v = flight::Rotate(back, relative);
    // The force acts for the whole step that follows, so it is the one of a moment later. A
    // force that lags behind the turning would make a fast rocket swing more and more.
    const Vec3 turning = now.turnRate;
    v.y -= stepTime_ * (turning.z * v.x - turning.x * v.z);
    v.z -= stepTime_ * (turning.x * v.y - turning.y * v.x);
    const double airspeed = Length(v);
    const Air air = AirAt(now.heightAboveGround - standing_);
    const double mach = airspeed / air.soundSpeed;
    const double height = now.heightAboveGround - standing_;
    for (; last_ > rocket_->LastStage(at); --last_) {
        flight_.drops[static_cast<std::size_t>(last_)] = {at, height};
    }
    for (int i = 0; i < rocket_->SideCount(); ++i) {
        auto& drop = flight_.sideDrops[static_cast<std::size_t>(i)];
        if (!drop && !rocket_->HasSide(i, at)) {
            drop = {at, height};
        }
    }
    const RocketAerodynamics& aerodynamics = rocket_->Aerodynamics(at);
    const double area = aerodynamics.ReferenceArea();
    const double balance = rocket_->CenterOfGravity(at);
    const double sideways = std::hypot(v.y, v.z);
    const double tilt = std::atan2(sideways, v.x);

    const double ground = Length(now.velocity);
    if (!isDescending_) {
        if (ground > flight_.maxSpeed) {
            flight_.maxSpeed = ground;
            flight_.maxMach = mach;
        }
        if (airspeed > kFlyingSpeed) {
            flight_.maxAngleOfAttack = std::max(flight_.maxAngleOfAttack, tilt / kDegrees);
        }
        if (height > flight_.apogee) {
            flight_.apogeeTime = at;
            flight_.apogee = height;
        }
        // Whatever happens before, the parachute waits in the top stage until its motor is lit.
        isDescending_ = now.velocity.z <= 0.0 && at >= rocket_->Times(0).ignition;
    }
    recovery_->Update({at, height, airspeed}, isDescending_, flight_.openings);

    const auto masses = MovingMasses((*rocket_), at);
    for (std::size_t i = 0; i < masses.size(); ++i) {
        engineNow.SetPointMass(i, masses[i]);
    }
    const double middle = at + 0.5 * stepTime_;
    Vec3 force{rocket_->Thrust(middle), 0.0, 0.0};
    Vec3 moment{};
    double acts = balance;
    if (recovery_->DragArea() > 0.0) {
        const Inertias inertias = InertiasOf((*rocket_), at);
        const double drag = 0.5 * air.density * recovery_->DragArea() * airspeed;
        force = {force.x - drag * v.x, -drag * v.y, -drag * v.z};
        moment = {-inertias.roll / kSwingTime * now.turnRate.x, -inertias.pitch / kSwingTime * now.turnRate.y,
                  -inertias.pitch / kSwingTime * now.turnRate.z};
    } else if (airspeed > 0.01) {
        const double push = 0.5 * air.density * airspeed * airspeed * area;
        force.x -= push * launch_.dragFactor * aerodynamics.Drag(airspeed, air).Total() * std::cos(tilt);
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
}

kernel::Result<RocketFlight> FlightOfRocket::RecordFlight() {
    for (std::size_t i = 0; i < rail_.travel.size(); ++i) {
        FlightSample sample;
        const auto [at, way] = rail_.travel[i];
        sample.time = at;
        sample.position = {way * up_.x, way * up_.y, standing_ + way * up_.z};
        sample.attitude = first_.attitude;
        sample.velocity = {rail_.speeds[i] * up_.x, rail_.speeds[i] * up_.y, rail_.speeds[i] * up_.z};
        sample.heightAboveGround = sample.position.z;
        sample.airspeed = Length({sample.velocity.x - wind_.x, sample.velocity.y - wind_.y, sample.velocity.z});
        sample.massKg = rocket_->Mass(at);
        flight_.record.push_back(sample);
    }
    const Vec3 shift{distance_ * up_.x, distance_ * up_.y, 0.0};
    for (auto& sample : (*record_)) {
        sample.time += rail_.time;
        sample.position.x += shift.x;
        sample.position.y += shift.y;
        flight_.record.push_back(sample);
    }
    const FlightSample& landed = flight_.record.back();
    flight_.problem = flown_.value.problem;
    if (landed.heightAboveGround <= 0.0) {
        flight_.landingTime = landed.time;
        flight_.landingSpeed = Length(landed.velocity);
        flight_.landingNorth = landed.position.x;
        flight_.landingEast = -landed.position.y;
    } else if (flight_.problem.empty()) {
        flight_.problem = "The rocket was still in the air when the calculation ended.";
    }
    return Out::Success(std::move(flight_));
}

} // namespace

kernel::Result<RocketFlight> FlyRocket(const RocketDesign& design, const MotorPlan& motors, const RocketLaunch& launch) {
    return FlightOfRocket(design, motors, launch).Run();
}

} // namespace spark3d::rocketry
