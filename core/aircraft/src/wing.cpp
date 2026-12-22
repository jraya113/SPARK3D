#include "spark3d/aircraft/wing.hpp"

#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::aircraft {

namespace {

constexpr double kMinSize = 1.0e-3;

double Radians(double degrees) { return degrees * std::numbers::pi / 180.0; }

/// A station with its place: `out` along the span and `up` at a right angle to it.
struct PlacedStation {
    const WingStation* station = nullptr;
    double out = 0.0;
    double up = 0.0;
};

std::string Problem(const WingSpec& wing) {
    if (wing.stations.size() < 2) {
        return "A wing needs at least a root and a tip";
    }
    if (std::abs(wing.stations.front().spanMm) > kMinSize) {
        return "The first station of a wing must be its root";
    }
    if (!(wing.trailingEdgeMm > 0.0) || !std::isfinite(wing.incidenceDeg)) {
        return "The trailing edge needs a thickness";
    }
    for (std::size_t i = 0; i < wing.stations.size(); ++i) {
        const auto& s = wing.stations[i];
        const std::string which = "Station " + std::to_string(i + 1) + " of the wing";
        if (!std::isfinite(s.spanMm) || !std::isfinite(s.leadingEdgeMm) || !std::isfinite(s.twistDeg)) {
            return which + " has a value that is not a number";
        }
        if (!(s.chordMm > kMinSize) || !std::isfinite(s.chordMm)) {
            return which + " needs a chord";
        }
        if (s.airfoil.points.size() < 10) {
            return which + " needs an airfoil";
        }
        if (wing.trailingEdgeMm > 0.5 * MaxThickness(s.airfoil) * s.chordMm) {
            return which + " is too thin for this trailing edge";
        }
        if (!(std::abs(s.dihedralDeg) < 90.0)) {
            return which + " needs a dihedral below 90 degrees";
        }
        if (i > 0 && s.spanMm - wing.stations[i - 1].spanMm < kMinSize) {
            return which + " must lie further out than the one before it";
        }
    }
    return {};
}

std::vector<PlacedStation> Place(const WingSpec& wing) {
    std::vector<PlacedStation> placed{{&wing.stations[0], 0.0, 0.0}};
    for (std::size_t i = 1; i < wing.stations.size(); ++i) {
        const auto& inner = wing.stations[i - 1];
        const double length = wing.stations[i].spanMm - inner.spanMm;
        placed.push_back({&wing.stations[i], placed.back().out + length * std::cos(Radians(inner.dihedralDeg)),
                          placed.back().up + length * std::sin(Radians(inner.dihedralDeg))});
    }
    return placed;
}

/// The outline of a station in mm, turned by its twist, with a trailing edge of the given thickness.
kernel::Result<kernel::Shape> Section(const WingSpec& wing, const PlacedStation& at, double side) {
    const WingStation& s = *at.station;
    const auto& points = s.airfoil.points;
    const double open = 0.5 * (wing.trailingEdgeMm / s.chordMm - (points.front().v - points.back().v));
    const auto nose = static_cast<std::size_t>(std::distance(
        points.begin(),
        std::min_element(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.u < b.u; })));
    const double turn = Radians(s.twistDeg + wing.incidenceDeg);
    kernel::ProfileCurve skin{kernel::SketchCurveKind::Spline, {}};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const double u = (points[i].u - 0.25) * s.chordMm;
        const double v = (points[i].v + (i <= nose ? open : -open) * points[i].u) * s.chordMm;
        skin.points.push_back(
            {0.25 * s.chordMm + u * std::cos(turn) + v * std::sin(turn), v * std::cos(turn) - u * std::sin(turn)});
    }
    const kernel::ProfileCurve back{kernel::SketchCurveKind::Line, {skin.points.back(), skin.points.front()}};

    kernel::Plane3 plane;
    plane.origin = wing.rootLeadingEdge;
    plane.origin.x += s.leadingEdgeMm;
    if (wing.fin) {
        plane.origin.y += at.up;
        plane.origin.z += at.out;
        plane.normal = {0.0, 0.0, 1.0};
    } else {
        plane.origin.y += side * at.out;
        plane.origin.z += at.up;
        plane.normal = {0.0, -1.0, 0.0};
    }
    plane.xDir = {1.0, 0.0, 0.0};
    return kernel::MakeProfileFaces({skin, back}, plane);
}

/// Lift per radian for a wing of this aspect ratio at low speed (Helmbold).
double LiftSlope(double aspectRatio) {
    return 2.0 * std::numbers::pi * aspectRatio / (2.0 + std::sqrt(aspectRatio * aspectRatio + 4.0));
}

} // namespace

kernel::Result<WingFigures> MeasureWing(const WingSpec& wing) {
    using Out = kernel::Result<WingFigures>;
    if (const auto problem = Problem(wing); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto placed = Place(wing);
    double area = 0.0;
    double chordSquared = 0.0;
    double back = 0.0;
    double height = 0.0;
    double outwards = 0.0;
    for (std::size_t i = 1; i < placed.size(); ++i) {
        const auto& a = placed[i - 1];
        const auto& b = placed[i];
        const double width = b.out - a.out;
        const double c0 = a.station->chordMm;
        const double c1 = b.station->chordMm;
        // Integral over the piece of the chord times another value, which both change evenly.
        const auto weighted = [&](double v0, double v1) {
            return width / 6.0 * (2.0 * c0 * v0 + c0 * v1 + c1 * v0 + 2.0 * c1 * v1);
        };
        area += 0.5 * width * (c0 + c1);
        chordSquared += weighted(c0, c1);
        back += weighted(a.station->leadingEdgeMm + 0.25 * c0, b.station->leadingEdgeMm + 0.25 * c1);
        height += weighted(a.up, b.up);
        outwards += weighted(a.out, b.out);
    }
    const bool bothSides = wing.mirrored && !wing.fin;
    WingFigures figures;
    figures.areaMm2 = bothSides ? 2.0 * area : area;
    figures.spanMm = bothSides ? 2.0 * placed.back().out : placed.back().out;
    figures.aspectRatio = figures.spanMm * figures.spanMm / figures.areaMm2;
    figures.meanChordMm = chordSquared / area;
    figures.quarterChord = wing.rootLeadingEdge;
    figures.quarterChord.x += back / area;
    figures.quarterChord.y += wing.fin ? height / area : bothSides ? 0.0 : outwards / area;
    figures.quarterChord.z += wing.fin ? outwards / area : height / area;
    return Out::Success(figures);
}

kernel::Result<kernel::Shape> MakeWing(const WingSpec& wing) {
    using Out = kernel::Result<kernel::Shape>;
    if (const auto problem = Problem(wing); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto placed = Place(wing);
    std::vector<kernel::Shape> sections;
    const auto add = [&](const PlacedStation& at, double side) -> std::string {
        auto section = Section(wing, at, side);
        if (section) {
            sections.push_back(std::move(section.value));
        }
        return section.error;
    };
    if (wing.mirrored && !wing.fin) {
        for (std::size_t i = placed.size() - 1; i > 0; --i) {
            if (const auto error = add(placed[i], -1.0); !error.empty()) {
                return Out::Failure(error);
            }
        }
    }
    for (const auto& at : placed) {
        if (const auto error = add(at, 1.0); !error.empty()) {
            return Out::Failure(error);
        }
    }
    return kernel::LoftSections(sections, true);
}

kernel::Result<Balance> EstimateBalance(const WingSpec& wing, const WingSpec& tail, double centerOfGravityMm) {
    using Out = kernel::Result<Balance>;
    if (wing.fin || tail.fin) {
        return Out::Failure("A fin does not lift the airplane");
    }
    const auto front = MeasureWing(wing);
    if (!front) {
        return Out::Failure(front.error);
    }
    const auto rear = MeasureWing(tail);
    if (!rear) {
        return Out::Failure("The tail: " + rear.error);
    }
    const double wingX = front.value.quarterChord.x;
    const double tailX = rear.value.quarterChord.x;
    if (tailX <= wingX) {
        return Out::Failure("The tail must lie behind the wing");
    }
    const double wingSlope = LiftSlope(front.value.aspectRatio);
    // The wing turns the air down, so the tail meets a smaller change of angle.
    const double downwash = 2.0 * wingSlope / (std::numbers::pi * front.value.aspectRatio);
    const double tailSlope =
        LiftSlope(rear.value.aspectRatio) * std::max(0.0, 1.0 - downwash) * rear.value.areaMm2 / front.value.areaMm2;
    Balance balance;
    balance.neutralPointMm = (wingSlope * wingX + tailSlope * tailX) / (wingSlope + tailSlope);
    balance.staticMargin = (balance.neutralPointMm - centerOfGravityMm) / front.value.meanChordMm;
    return Out::Success(balance);
}

} // namespace spark3d::aircraft
