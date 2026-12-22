#include "spark3d/aircraft/airplane_flight.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::aircraft {

namespace {

using flight::FlightSample;
using kernel::Result;
using kernel::Vec3;

constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kGravity = 9.80665;
constexpr double kMostElevatorDeg = 25.0;

/// From the axes of the wings in mm to those of the vehicle in m.
Vec3 ToVehicle(const Vec3& v) { return {-v.x * 1.0e-3, -v.y * 1.0e-3, v.z * 1.0e-3}; }

std::string Problem(const Airplane& airplane) {
    const auto& points = airplane.air.points;
    if (points.size() < 2) {
        return "The airplane needs its airflow at two or more angles of attack";
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (points[i].controls.size() != points[0].controls.size() ||
            (i > 0 && !(points[i].angleDeg > points[i - 1].angleDeg))) {
            return "The airflow of the airplane is not complete";
        }
    }
    if (!(airplane.massKg > 0.0) || !(airplane.bodyDragMm2 >= 0.0)) {
        return "The airplane needs a mass, and its drag can't be negative";
    }
    return {};
}

/// A value between the analyzed angles.
template <typename Get>
double At(const std::vector<AeroPoint>& points, double angleDeg, Get get) {
    const auto next = std::ranges::lower_bound(points, angleDeg, {}, &AeroPoint::angleDeg);
    if (next == points.begin()) {
        return get(points.front());
    }
    if (next == points.end()) {
        return get(points.back());
    }
    const AeroPoint& a = *std::prev(next);
    return std::lerp(get(a), get(*next), (angleDeg - a.angleDeg) / (next->angleDeg - a.angleDeg));
}

/// Writes functions of the angle of attack in the language of JSBSim.
class AeroWriter {
public:
    explicit AeroWriter(const std::vector<AeroPoint>& points) : points_(points) {
        out_.imbue(std::locale::classic());
        out_.precision(12);
    }

    void Begin(const char* axis) { out_ << "<axis name=\"" << axis << "\">"; }
    void End() { out_ << "</axis>\n"; }

    /// Adds dynamic pressure * wing area * `length` * `factors` * a table. `length` and `factors` name
    /// properties, separated by spaces.
    template <typename Get>
    void Add(const std::string& name, const std::string& factors, Get get, double scale = 1.0) {
        out_ << "<function name=\"aero/spark3d/" << name << "\"><product><property>aero/qbar-psf</property>"
             << "<property>metrics/Sw-sqft</property>";
        std::istringstream words(factors);
        for (std::string word; words >> word;) {
            out_ << "<property>" << word << "</property>";
        }
        out_ << "<value>" << scale << "</value><table><independentVar lookup=\"row\">aero/alpha-deg</independentVar>"
             << "<tableData>\n";
        for (const auto& [angle, value] : get(points_)) {
            out_ << angle << ' ' << value << '\n';
        }
        out_ << "</tableData></table></product></function>";
    }

    [[nodiscard]] std::string Text() const { return out_.str(); }

private:
    const std::vector<AeroPoint>& points_;
    std::ostringstream out_;
};

using Table = std::vector<std::pair<double, double>>;

/// How far past the last analyzed angle the wing has stalled completely.
constexpr double kStallDeg = 6.0;

/// Lift, drag or pitch over all angles. `plate` gives the value for a flat plate across the air, which
/// a stalled wing resembles.
template <typename Get, typename Plate>
auto Curve(Get get, Plate plate) {
    return [get, plate](const std::vector<AeroPoint>& points) {
        Table out;
        const double low = points.front().angleDeg - kStallDeg;
        const double high = points.back().angleDeg + kStallDeg;
        for (double a = -180.0; a < low - 1.0; a += 10.0) {
            out.emplace_back(a, plate(a * kRadians));
        }
        out.emplace_back(low, plate(low * kRadians));
        for (const auto& p : points) {
            out.emplace_back(p.angleDeg, get(p));
        }
        out.emplace_back(high, plate(high * kRadians));
        for (double a = 180.0; a > high + 1.0; a -= 10.0) {
            out.emplace_back(a, plate(a * kRadians));
        }
        std::ranges::sort(out);
        return out;
    };
}

/// An effect that gets weaker in the stall, such as that of an aileron.
template <typename Get>
auto Effect(Get get) {
    return [get](const std::vector<AeroPoint>& points) {
        Table out{{points.front().angleDeg - kStallDeg, 0.4 * get(points.front())}};
        for (const auto& p : points) {
            out.emplace_back(p.angleDeg, get(p));
        }
        out.emplace_back(points.back().angleDeg + kStallDeg, 0.4 * get(points.back()));
        return out;
    };
}

std::string ControlName(std::size_t index) { return "controls/surface-" + std::to_string(index) + "-deg"; }

/// The analysis measures roll and yaw around the direction of the air, but JSBSim expects them around
/// the axes of the airplane. These turn them by the angle of attack.
struct Turned {
    explicit Turned(const AeroPoint& p) : c(std::cos(p.angleDeg * kRadians)), s(std::sin(p.angleDeg * kRadians)) {}
    [[nodiscard]] double Roll(double roll, double yaw) const { return roll * c - yaw * s; }
    [[nodiscard]] double Yaw(double roll, double yaw) const { return roll * s + yaw * c; }
    /// For a change by the rate around the airplane's X or Z axis
    [[nodiscard]] double ByRoll(double byRoll, double byYaw) const { return byRoll * c - byYaw * s; }
    [[nodiscard]] double ByYaw(double byRoll, double byYaw) const { return byRoll * s + byYaw * c; }
    double c;
    double s;
};

std::string DescribeAir(const Airplane& airplane) {
    using P = AeroPoint;
    AeroWriter w(airplane.air.points);
    const std::string span = "metrics/bw-ft ";
    const std::string chord = "metrics/cbarw-ft ";
    const std::string slip = "aero/beta-rad";
    const std::string rollRate = "velocities/p-aero-rad_sec aero/bi2vel";
    const std::string pitchRate = "velocities/q-aero-rad_sec aero/ci2vel";
    const std::string yawRate = "velocities/r-aero-rad_sec aero/bi2vel";
    const std::size_t controls = airplane.air.points[0].controls.size();
    const double bodyDrag = airplane.bodyDragMm2 / airplane.air.areaMm2;
    const auto forEachControl = [&](const std::string& name, const std::string& factors, auto get) {
        for (std::size_t i = 0; i < controls; ++i) {
            w.Add(name + std::to_string(i), factors + ControlName(i),
                  Effect([i, get](const P& p) { return get(p, p.controls[i]); }), kRadians);
        }
    };

    w.Begin("LIFT");
    w.Add("lift", "", Curve([](const P& p) { return p.lift; }, [](double a) { return std::sin(2.0 * a); }));
    w.Add("lift-q", pitchRate, Effect([](const P& p) { return p.liftByPitchRate; }));
    forEachControl("lift-c", "", [](const P&, const ControlEffect& c) { return c.lift; });
    w.End();

    w.Begin("DRAG");
    w.Add("drag", "",
          Curve([bodyDrag](const P& p) { return p.drag + bodyDrag; },
                [bodyDrag](double a) { return bodyDrag + 0.05 + 1.8 * std::sin(a) * std::sin(a); }));
    w.End();

    w.Begin("SIDE");
    w.Add("side-b", slip, Effect([](const P& p) { return p.sideBySlip; }));
    w.Add("side-p", rollRate, Effect([](const P& p) { return Turned(p).ByRoll(p.sideByRollRate, p.sideByYawRate); }));
    w.Add("side-r", yawRate, Effect([](const P& p) { return Turned(p).ByYaw(p.sideByRollRate, p.sideByYawRate); }));
    forEachControl("side-c", "", [](const P&, const ControlEffect& c) { return c.side; });
    w.End();

    w.Begin("ROLL");
    w.Add("roll-b", span + slip, Effect([](const P& p) { return Turned(p).Roll(p.rollBySlip, p.yawBySlip); }));
    w.Add("roll-p", span + rollRate, Effect([](const P& p) {
              const Turned t(p);
              return t.ByRoll(t.Roll(p.rollByRollRate, p.yawByRollRate), t.Roll(p.rollByYawRate, p.yawByYawRate));
          }));
    w.Add("roll-r", span + yawRate, Effect([](const P& p) {
              const Turned t(p);
              return t.ByYaw(t.Roll(p.rollByRollRate, p.yawByRollRate), t.Roll(p.rollByYawRate, p.yawByYawRate));
          }));
    forEachControl("roll-c", span, [](const P& p, const ControlEffect& c) { return Turned(p).Roll(c.roll, c.yaw); });
    w.End();

    w.Begin("PITCH");
    // A stalled airplane drops its nose.
    w.Add("pitch", chord, Curve([](const P& p) { return p.pitch; }, [](double a) { return -0.5 * std::sin(a); }));
    w.Add("pitch-q", chord + pitchRate, Effect([](const P& p) { return p.pitchByPitchRate; }));
    forEachControl("pitch-c", chord, [](const P&, const ControlEffect& c) { return c.pitch; });
    w.End();

    w.Begin("YAW");
    w.Add("yaw-b", span + slip, Effect([](const P& p) { return Turned(p).Yaw(p.rollBySlip, p.yawBySlip); }));
    w.Add("yaw-p", span + rollRate, Effect([](const P& p) {
              const Turned t(p);
              return t.ByRoll(t.Yaw(p.rollByRollRate, p.yawByRollRate), t.Yaw(p.rollByYawRate, p.yawByYawRate));
          }));
    w.Add("yaw-r", span + yawRate, Effect([](const P& p) {
              const Turned t(p);
              return t.ByYaw(t.Yaw(p.rollByRollRate, p.yawByRollRate), t.Yaw(p.rollByYawRate, p.yawByYawRate));
          }));
    forEachControl("yaw-c", span, [](const P& p, const ControlEffect& c) { return Turned(p).Yaw(c.roll, c.yaw); });
    w.End();
    return w.Text();
}

/// Finds x between low and high where a growing function reaches 0.
template <typename F>
double FindZero(double low, double high, F f) {
    for (int i = 0; i < 60; ++i) {
        const double middle = 0.5 * (low + high);
        (f(middle) < 0.0 ? low : high) = middle;
    }
    return 0.5 * (low + high);
}

} // namespace

Result<Trim> FindTrim(const Airplane& airplane, double speedMs, double airDensity) {
    using Out = Result<Trim>;
    if (const auto problem = Problem(airplane); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (!(speedMs > 0.0) || !(airDensity > 0.0)) {
        return Out::Failure("Steady flight needs a speed and air");
    }
    const auto& points = airplane.air.points;
    if (airplane.pitchControl >= points[0].controls.size()) {
        return Out::Failure("The airplane has no elevator");
    }
    const double pressure = 0.5 * airDensity * speedMs * speedMs;
    const double force = pressure * airplane.air.areaMm2 * 1.0e-6; // For a coefficient of 1
    const double chord = airplane.air.chordMm * 1.0e-3;
    const double weight = airplane.massKg * kGravity;
    const Vec3 center = ToVehicle(airplane.centerOfGravity);
    const Vec3 airAt = ToVehicle(airplane.air.centerOfGravity);
    const Vec3 propeller = ToVehicle(airplane.propeller);

    // For an angle of attack, thrust balances drag and the elevator balances the pitching moment. What
    // is left of the lift says whether the angle must grow. The elevator changes the lift a little, so
    // both are solved together.
    struct Balance {
        double thrust = 0.0;
        double elevator = 0.0; // Radians
        double lift = 0.0;     // More than the weight
    };
    const auto balance = [&](double angleDeg) {
        const double c = std::cos(angleDeg * kRadians);
        const double s = std::sin(angleDeg * kRadians);
        const auto at = [&](auto get) { return At(points, angleDeg, get); };
        const auto elevatorAt = [&](auto member) {
            return at([&](const AeroPoint& p) { return p.controls[airplane.pitchControl].*member; });
        };
        const double drag =
            force * at([](const AeroPoint& p) { return p.drag; }) + pressure * airplane.bodyDragMm2 * 1.0e-6;
        const double lift = force * at([](const AeroPoint& p) { return p.lift; });
        const double liftByElevator = force * elevatorAt(&ControlEffect::lift);
        Balance out;
        out.thrust = drag / c;
        // Forces along the vehicle's X (forward) and Z (up), turned by the angle of attack
        const auto noseUp = [&](double wholeLift) {
            const double forward = wholeLift * s - drag * c;
            const double up = wholeLift * c + drag * s;
            return up * (airAt.x - center.x) - forward * (airAt.z - center.z) - out.thrust * (propeller.z - center.z);
        };
        const double moment = force * chord * at([](const AeroPoint& p) { return p.pitch; }) + noseUp(lift);
        const double byElevator =
            force * chord * elevatorAt(&ControlEffect::pitch) + noseUp(liftByElevator) - noseUp(0.0);
        out.elevator = -moment / byElevator;
        out.lift = lift + liftByElevator * out.elevator + out.thrust * s - weight;
        return out;
    };
    const double low = points.front().angleDeg;
    const double high = points.back().angleDeg;
    if (!(balance(high).lift >= 0.0)) {
        return Out::Failure("The airplane is too slow to stay in the air at this speed");
    }
    if (!(balance(low).lift <= 0.0)) {
        return Out::Failure("At this speed the airplane needs a smaller angle of attack than was analyzed");
    }
    Trim trim;
    trim.angleOfAttackDeg = FindZero(low, high, [&](double a) { return balance(a).lift; });
    const Balance found = balance(trim.angleOfAttackDeg);
    trim.elevatorDeg = found.elevator / kRadians;
    trim.thrustN = found.thrust;
    if (!(std::abs(trim.elevatorDeg) <= kMostElevatorDeg)) {
        return Out::Failure("The elevator is too weak for this speed. Move the center of gravity or enlarge the tail");
    }

    const double alongShaft = speedMs * std::cos(trim.angleOfAttackDeg * kRadians);
    const auto full = RunDrive(airplane.drive, 1.0, alongShaft, airDensity);
    if (!full) {
        return Out::Failure(full.error);
    }
    if (full.value.thrustN < trim.thrustN) {
        return Out::Failure("The motor is too weak for this speed");
    }
    trim.throttle = FindZero(0.0, 1.0, [&](double throttle) {
        const auto state = RunDrive(airplane.drive, throttle, alongShaft, airDensity);
        return state ? state.value.thrustN - trim.thrustN : -1.0;
    });
    const auto state = RunDrive(airplane.drive, trim.throttle, alongShaft, airDensity);
    if (!state) {
        return Out::Failure(state.error);
    }
    trim.drive = state.value;
    return Out::Success(trim);
}

Result<flight::Vehicle> MakeVehicle(const Airplane& airplane) {
    using Out = Result<flight::Vehicle>;
    if (const auto problem = Problem(airplane); !problem.empty()) {
        return Out::Failure(problem);
    }
    flight::Vehicle out;
    out.name = "airplane";
    out.wingAreaM2 = airplane.air.areaMm2 * 1.0e-6;
    out.wingSpanM = airplane.air.spanMm * 1.0e-3;
    out.chordM = airplane.air.chordMm * 1.0e-3;
    out.aerodynamicCenter = ToVehicle(airplane.air.centerOfGravity);
    out.massKg = airplane.massKg;
    out.centerOfGravity = ToVehicle(airplane.centerOfGravity);
    out.inertia = airplane.inertia;
    for (std::size_t i = 0; i < airplane.air.points[0].controls.size(); ++i) {
        out.flightControl += "<property value=\"0\">" + ControlName(i) + "</property>";
    }
    out.aerodynamics = DescribeAir(airplane);
    return Out::Success(std::move(out));
}

Result<flight::Flight> FlyAirplane(const Airplane& airplane, const flight::FlightStart& start, double seconds,
                                   const Trim& trim, const Pilot& pilot) {
    using Out = Result<flight::Flight>;
    const auto vehicle = MakeVehicle(airplane);
    if (!vehicle) {
        return Out::Failure(vehicle.error);
    }
    auto engine = flight::FlightEngine::Load(vehicle.value);
    if (!engine) {
        return Out::Failure(engine.error);
    }
    const std::size_t surfaces = airplane.air.points[0].controls.size();
    AirplaneControls steady{trim.throttle, std::vector<double>(surfaces, 0.0)};
    if (airplane.pitchControl < surfaces) {
        steady.surfacesDeg[airplane.pitchControl] = trim.elevatorDeg;
    }
    const Vec3 propeller = ToVehicle(airplane.propeller);
    double leftMah = airplane.drive.battery.capacityMah * airplane.drive.battery.usablePart;
    std::string problem;
    const auto control = [&](flight::FlightEngine& jsbsim, const FlightSample& now) {
        const AirplaneControls wanted = pilot ? pilot(now) : steady;
        for (std::size_t i = 0; i < surfaces; ++i) {
            jsbsim.SetProperty(ControlName(i), i < wanted.surfacesDeg.size() ? wanted.surfacesDeg[i] : 0.0);
        }
        double thrust = 0.0;
        if (leftMah > 0.0 && wanted.throttle > 0.0) {
            const double density = jsbsim.Property("atmosphere/rho-slugs_ft3").value * 515.378818;
            const double speed = now.airspeed * std::cos(now.angleOfAttack) * std::cos(now.sideslip);
            const auto state = RunDrive(airplane.drive, std::min(wanted.throttle, 1.0), std::max(speed, 0.0), density);
            if (!state) {
                problem = state.error;
                return false;
            }
            thrust = state.value.thrustN;
            leftMah -= state.value.batteryCurrentA * jsbsim.StepSeconds() / 3.6;
        }
        jsbsim.SetOutsideForce({thrust, 0.0, 0.0}, propeller);
        return true;
    };
    auto flight = Fly(engine.value, start, seconds, 0.02, control);
    if (flight && !problem.empty()) {
        flight.value.problem = problem;
    }
    return flight;
}

} // namespace spark3d::aircraft
