#include "spark3d/aircraft/aerodynamics.hpp"

#include "spark3d/process/process_runner.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <system_error>
#include <utility>

namespace spark3d::aircraft {

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr double kMetersPerMm = 1.0e-3;
constexpr double kSamePlaceMm = 1.0e-3;

/// The height of one side of an airfoil at `u`. `from` and `to` are the ends of that side.
double HeightAt(const std::vector<kernel::Vec2>& points, std::size_t from, std::size_t to, double u) {
    for (std::size_t i = from; i < to; ++i) {
        const auto& a = points[i];
        const auto& b = points[i + 1];
        if (std::min(a.u, b.u) <= u && u <= std::max(a.u, b.u)) {
            return std::abs(b.u - a.u) < 1.0e-12 ? a.v : a.v + (b.v - a.v) * (u - a.u) / (b.u - a.u);
        }
    }
    const auto& nearest = std::abs(points[from].u - u) < std::abs(points[to].u - u) ? points[from] : points[to];
    return nearest.v;
}

/// The cross section between two others, as straight lines from one to the other make it.
Airfoil Between(const Airfoil& a, const Airfoil& b, double part) {
    const auto same = [](const kernel::Vec2& p, const kernel::Vec2& q) { return p.u == q.u && p.v == q.v; };
    if (std::ranges::equal(a.points, b.points, same)) {
        return a;
    }
    const auto nose = [](const Airfoil& foil) {
        const auto it = std::ranges::min_element(foil.points, {}, &kernel::Vec2::u);
        return static_cast<std::size_t>(std::distance(foil.points.begin(), it));
    };
    constexpr int kPerSide = 60;
    Airfoil out;
    for (int i = -kPerSide; i <= kPerSide; ++i) {
        const double u = 0.5 * (1.0 - std::cos(std::numbers::pi * std::abs(i) / kPerSide));
        const auto height = [&](const Airfoil& foil) {
            return i <= 0 ? HeightAt(foil.points, 0, nose(foil), u)
                          : HeightAt(foil.points, nose(foil), foil.points.size() - 1, u);
        };
        out.points.push_back({u, (1.0 - part) * height(a) + part * height(b)});
    }
    return out;
}

/// Adds a station at this place if there is none yet, without changing the shape of the wing.
void SplitAt(WingSpec& wing, double spanMm) {
    auto& stations = wing.stations;
    const auto next =
        std::ranges::find_if(stations, [&](const WingStation& s) { return s.spanMm > spanMm - kSamePlaceMm; });
    if (next == stations.end() || next == stations.begin() || std::abs(next->spanMm - spanMm) <= kSamePlaceMm) {
        return;
    }
    const WingStation& a = *std::prev(next);
    const WingStation& b = *next;
    const double part = (spanMm - a.spanMm) / (b.spanMm - a.spanMm);
    WingStation middle;
    middle.spanMm = spanMm;
    middle.chordMm = std::lerp(a.chordMm, b.chordMm, part);
    middle.leadingEdgeMm = std::lerp(a.leadingEdgeMm, b.leadingEdgeMm, part);
    middle.twistDeg = std::lerp(a.twistDeg, b.twistDeg, part);
    middle.dihedralDeg = a.dihedralDeg;
    middle.airfoil = Between(a.airfoil, b.airfoil, part);
    stations.insert(next, std::move(middle));
}

bool Covers(const ControlSurface& control, const WingStation& station) {
    return station.spanMm >= control.fromMm - kSamePlaceMm && station.spanMm <= control.toMm + kSamePlaceMm;
}

std::string Problem(const ControlSurface& control, const std::vector<WingSpec>& wings) {
    const std::string which = "The control surface \"" + control.name + "\"";
    if (control.wing >= wings.size()) {
        return which + " is on a wing that does not exist";
    }
    const double tip = wings[control.wing].stations.back().spanMm;
    if (!(control.fromMm >= 0.0) || !(control.toMm - control.fromMm > 1.0) || control.toMm > tip + kSamePlaceMm) {
        return which + " does not fit on its wing";
    }
    if (!(control.hinge >= 0.3 && control.hinge <= 0.95)) {
        return which + " needs its hinge between 30% and 95% of the chord";
    }
    if (control.sides == ControlSurface::Sides::Opposite && wings[control.wing].fin) {
        return which + " needs a wing with two sides";
    }
    return {};
}

/// The job for the program, in meters and degrees. Empty when `problem` says what is wrong.
json MakeJob(const AirplaneShape& airplane, const WingFigures& size, const kernel::Vec3& center, const Airflow& airflow,
             std::string& problem) {
    std::vector<WingSpec> wings = airplane.wings;
    for (const auto& control : airplane.controls) {
        if (problem = Problem(control, wings); !problem.empty()) {
            return {};
        }
        SplitAt(wings[control.wing], control.fromMm);
        SplitAt(wings[control.wing], control.toMm);
    }
    json job{{"area", size.areaMm2 * kMetersPerMm * kMetersPerMm},
             {"span", size.spanMm * kMetersPerMm},
             {"chord", size.meanChordMm * kMetersPerMm},
             {"center", {center.x * kMetersPerMm, center.y * kMetersPerMm, center.z * kMetersPerMm}},
             {"speed", airflow.speedMs},
             {"density", airflow.density},
             {"viscosity", airflow.kinematicViscosity},
             {"angles", airflow.anglesDeg},
             {"controls", json::array()},
             {"wings", json::array()}};
    for (const auto& control : airplane.controls) {
        job["controls"].push_back(control.name);
    }
    for (std::size_t w = 0; w < wings.size(); ++w) {
        const WingSpec& wing = wings[w];
        const auto& at = wing.rootLeadingEdge;
        json out{{"at", {at.x * kMetersPerMm, at.y * kMetersPerMm, at.z * kMetersPerMm}},
                 {"fin", wing.fin},
                 {"stations", json::array()}};
        for (std::size_t i = 0; i < wing.stations.size(); ++i) {
            const WingStation& s = wing.stations[i];
            double hinge = 0.0; // None
            json right = json::array();
            json left = json::array();
            for (const auto& control : airplane.controls) {
                if (control.wing == w && Covers(control, s)) {
                    if (hinge > 0.0 && std::abs(hinge - control.hinge) > 1.0e-6) {
                        problem = "The control surface \"" + control.name +
                                  "\" touches another one with its hinge at a different place";
                        return {};
                    }
                    hinge = control.hinge;
                }
                // Of the piece from here to the next station
                const bool moves = control.wing == w && i + 1 < wing.stations.size() && Covers(control, s) &&
                                   Covers(control, wing.stations[i + 1]);
                right.push_back(moves ? 1.0 : 0.0);
                left.push_back(!moves ? 0.0 : control.sides == ControlSurface::Sides::Opposite ? -1.0 : 1.0);
            }
            json points = json::array();
            for (const auto& p : s.airfoil.points) {
                points.push_back({p.u, p.v});
            }
            out["stations"].push_back({{"span", s.spanMm * kMetersPerMm},
                                       {"chord", s.chordMm * kMetersPerMm},
                                       {"leadingEdge", s.leadingEdgeMm * kMetersPerMm},
                                       {"twist", s.twistDeg + wing.incidenceDeg},
                                       {"dihedral", s.dihedralDeg},
                                       {"hinge", hinge},
                                       {"right", std::move(right)},
                                       {"left", std::move(left)},
                                       {"airfoil", std::move(points)}});
        }
        job["wings"].push_back(std::move(out));
    }
    return job;
}

AeroPoint ReadPoint(const json& j) {
    AeroPoint p;
    const auto get = [&j](const char* name, double& value) { j.at(name).get_to(value); };
    get("angle", p.angleDeg);
    get("lift", p.lift);
    get("drag", p.drag);
    get("inducedDrag", p.inducedDrag);
    get("pitch", p.pitch);
    get("liftByAngle", p.liftByAngle);
    get("pitchByAngle", p.pitchByAngle);
    get("sideBySlip", p.sideBySlip);
    get("rollBySlip", p.rollBySlip);
    get("yawBySlip", p.yawBySlip);
    get("liftByPitchRate", p.liftByPitchRate);
    get("pitchByPitchRate", p.pitchByPitchRate);
    get("sideByRollRate", p.sideByRollRate);
    get("rollByRollRate", p.rollByRollRate);
    get("yawByRollRate", p.yawByRollRate);
    get("sideByYawRate", p.sideByYawRate);
    get("rollByYawRate", p.rollByYawRate);
    get("yawByYawRate", p.yawByYawRate);
    get("neutralPoint", p.neutralPointMm);
    p.neutralPointMm /= kMetersPerMm;
    for (const auto& c : j.at("controls")) {
        p.controls.push_back({c.at("name").get<std::string>(), c.at("lift").get<double>(), c.at("side").get<double>(),
                              c.at("roll").get<double>(), c.at("pitch").get<double>(), c.at("yaw").get<double>()});
    }
    return p;
}

} // namespace

kernel::Result<Aerodynamics> AnalyzeAirplane(const fs::path& program, const AirplaneShape& airplane,
                                             const kernel::Vec3& centerOfGravity, const Airflow& airflow,
                                             std::chrono::milliseconds timeLimit) {
    using Out = kernel::Result<Aerodynamics>;
    if (airplane.wings.empty() || airplane.wings.front().fin) {
        return Out::Failure("An airplane needs a main wing");
    }
    for (const auto& wing : airplane.wings) {
        if (const auto figures = MeasureWing(wing); !figures) {
            return Out::Failure(figures.error);
        }
        if (!wing.mirrored && !wing.fin) {
            return Out::Failure("A wing on one side only cannot be analyzed");
        }
    }
    if (!(airflow.speedMs > 0.0) || !(airflow.density > 0.0) || !(airflow.kinematicViscosity > 0.0) ||
        airflow.anglesDeg.empty() ||
        !std::ranges::all_of(airflow.anglesDeg, [](double a) { return std::abs(a) <= 30.0; }) ||
        !std::isfinite(centerOfGravity.x + centerOfGravity.y + centerOfGravity.z)) {
        return Out::Failure("The analysis needs a speed, air, and angles of attack of up to 30 degrees");
    }
    const auto size = MeasureWing(airplane.wings.front());
    std::string problem;
    const json job = MakeJob(airplane, size.value, centerOfGravity, airflow, problem);
    if (!problem.empty()) {
        return Out::Failure(problem);
    }

    std::error_code ec;
    const fs::path executable = fs::absolute(program, ec);
    if (ec || !fs::is_regular_file(executable, ec)) {
        return Out::Failure("The program that calculates the airflow is missing. Install Spark Designer again");
    }
    const process::TemporaryFolder folder("spark3d_air_");
    if (folder.Path().empty()) {
        return Out::Failure("No temporary folder could be created");
    }
    const fs::path jobFile = folder.Path() / "job.json";
    const fs::path resultFile = folder.Path() / "result.json";
    {
        std::ofstream out(jobFile, std::ios::binary);
        out << job.dump(-1, ' ', false, json::error_handler_t::replace);
        out.close();
        if (!out) {
            return Out::Failure("The airplane could not be written to the temporary folder");
        }
    }
    const int code = process::RunProcess(
        {process::PathToUtf8(executable), process::PathToUtf8(jobFile), process::PathToUtf8(resultFile)},
        {timeLimit, folder.Path()});
    if (code == process::kTimedOut) {
        return Out::Failure("The airflow was not calculated in time. Try fewer angles");
    }
    std::ifstream in(resultFile, std::ios::binary);
    if (!in) {
        return Out::Failure("The calculation stopped without a result (exit code " + std::to_string(code) + ")");
    }
    try {
        const json result = json::parse(in);
        if (const auto error = result.find("error"); error != result.end()) {
            return Out::Failure("The airflow could not be calculated: " + error->get<std::string>());
        }
        Aerodynamics out;
        out.areaMm2 = size.value.areaMm2;
        out.spanMm = size.value.spanMm;
        out.chordMm = size.value.meanChordMm;
        out.centerOfGravity = centerOfGravity;
        for (const auto& point : result.at("points")) {
            out.points.push_back(ReadPoint(point));
        }
        if (out.points.empty()) {
            return Out::Failure(
                "The air does not follow the wing at any of these angles. Try smaller angles or "
                "a higher speed");
        }
        std::ranges::sort(out.points, {}, &AeroPoint::angleDeg);
        return Out::Success(std::move(out));
    } catch (const json::exception&) {
        return Out::Failure("The result of the calculation is not complete");
    }
}

} // namespace spark3d::aircraft
