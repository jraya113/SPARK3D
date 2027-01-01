#include "route_network.hpp"

#include "spark3d/kernel/tube_sweep.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <string>
#include <utility>

namespace spark3d::generators {

namespace {

using namespace route;
using kernel::CubicCurve;
using kernel::Result;
using kernel::Vec3;
using Curves = std::vector<CubicCurve>;

struct Way {
    Curves curves; // Between the straight ends
    double length = 0.0;
    double tightest = std::numeric_limits<double>::max();
};

Way Measure(Curves curves) {
    constexpr int kSteps = 200;
    Way way;
    for (const auto& c : curves) {
        const Vec3 a = Minus(c[1], c[0]);
        const Vec3 b = Minus(c[2], c[1]);
        const Vec3 d = Minus(c[3], c[2]);
        for (int i = 0; i <= kSteps; ++i) {
            const double t = static_cast<double>(i) / kSteps;
            const double s = 1.0 - t;
            const Vec3 first = Add(Add(Add({}, a, 3.0 * s * s), b, 6.0 * s * t), d, 3.0 * t * t);
            const Vec3 second = Add(Add({}, Minus(b, a), 6.0 * s), Minus(d, b), 6.0 * t);
            const double speed = Norm(first);
            const double turn = Norm(Cross(first, second));
            const double weight = i == 0 || i == kSteps ? 1.0 : i % 2 == 1 ? 4.0 : 2.0; // Simpson's rule
            way.length += weight * speed / (3.0 * kSteps);
            if (turn > 1.0e-9) {
                way.tightest = std::min(way.tightest, speed * speed * speed / turn);
            }
        }
    }
    way.curves = std::move(curves);
    return way;
}

/// The smoothest curves through the points: a cubic spline that starts along `start` and ends along `end`.
Curves Through(const std::vector<Vec3>& points, const Vec3& start, const Vec3& end) {
    const std::size_t n = points.size() - 1;
    std::vector<double> h;
    for (std::size_t i = 0; i < n; ++i) {
        h.push_back(Norm(Minus(points[i + 1], points[i])));
    }
    std::vector<Vec3> slope(n + 1);
    slope[0] = start;
    slope[n] = end;
    std::vector<double> above(n + 1, 0.0);
    for (std::size_t i = 1; i < n; ++i) { // Forward through the three diagonals
        const Vec3 right = Add(Add({}, Minus(points[i], points[i - 1]), 3.0 * h[i] / h[i - 1]),
                               Minus(points[i + 1], points[i]), 3.0 * h[i - 1] / h[i]);
        const double pivot = 2.0 * (h[i - 1] + h[i]) - h[i] * above[i - 1];
        above[i] = h[i - 1] / pivot;
        slope[i] = Add({}, Add(right, slope[i - 1], -h[i]), 1.0 / pivot);
    }
    for (std::size_t i = n - 1; i > 0; --i) {
        slope[i] = Add(slope[i], slope[i + 1], -above[i]);
    }
    Curves curves;
    for (std::size_t i = 0; i < n; ++i) {
        curves.push_back({points[i], Add(points[i], slope[i], h[i] / 3.0), Add(points[i + 1], slope[i + 1], -h[i] / 3.0),
                          points[i + 1]});
    }
    return curves;
}

/// The corners of the drawn lines, from one end to the other.
Result<std::vector<Vec3>> CornersOf(const std::vector<FrameLine>& lines) {
    using Out = Result<std::vector<Vec3>>;
    if (lines.empty()) {
        return Out::Success({});
    }
    const auto runs = Runs(Connect(lines), false);
    if (runs.size() != 1 || runs.front().closed) {
        return Out::Failure("A hose follows one row of lines, without branches or gaps");
    }
    std::vector<Vec3> points{runs.front().lines.front().from};
    for (const auto& line : runs.front().lines) {
        if (line.arc) {
            const Vec3 out = Unit(Minus(Add(line.from, line.to), Add(line.center, line.center)));
            const double side = ArcAngle(line) > std::numbers::pi ? -1.0 : 1.0;
            if (Norm(out) > 0.5) {
                points.push_back(Add(line.center, out, side * Norm(Minus(line.from, line.center))));
            }
        }
        points.push_back(line.to);
    }
    return Out::Success(std::move(points));
}

struct Course {
    RoutePort start;
    RoutePort end;
    double straight = 0.0;
    Way way;
};

/// The shortest way between two places whose bends are wide enough
void RunFreely(const HoseSpec& spec, Course& course, const Vec3& from, const Vec3& to, double distance) {
    // Longer handles make wider bends and a longer hose, so the first that is wide enough is the shortest.
    for (double handle = 0.15 * distance; handle < 6.0 * distance; handle *= 1.04) {
        Way way = Measure({{from, Add(from, course.start.out, handle), Add(to, course.end.out, handle), to}});
        const bool better = course.way.curves.empty() || way.tightest > course.way.tightest;
        const bool enough = way.tightest >= 1.02 * spec.minRadius;
        if (better) {
            course.way = std::move(way);
        }
        if (enough) {
            break;
        }
    }
}

/// The way of a hose with a given length. Returns the problem, if it is too short.
std::string HangDown(const HoseSpec& spec, Course& course, const Vec3& from, const Vec3& to, const Vec3& arriving, double distance) {
    // A hose with length to spare hangs down in the middle.
    const Vec3 along = Unit(Minus(to, from));
    const Vec3 down = Minus({}, spec.up);
    Vec3 aside = Add(down, along, -Dot(down, along));
    aside = Norm(aside) > 0.1 ? Unit(aside) : AnyAcross(along);
    const Way direct = Measure({{from, Add(from, course.start.out, distance / 3.0), Add(to, course.end.out, distance / 3.0), to}});
    const auto& c = direct.curves.front();
    const Vec3 middleOfWay = Add(Add(Add(Add({}, c[0], 0.125), c[1], 0.375), c[2], 0.375), c[3], 0.125);
    const auto hang = [&](double handle, double sag) {
        return Measure(Through({from, Add(middleOfWay, aside, sag), to}, Add({}, course.start.out, handle), Add({}, arriving, handle)));
    };
    const double wanted = spec.length - 2.0 * course.straight;
    double shortest = std::numeric_limits<double>::max();
    // It can take up the length at its ends or in the middle. Of these shapes, the one with the widest bends.
    for (double handle = 0.5; handle < 4.1; handle += 0.25) {
        const double without = hang(handle, 0.0).length;
        shortest = std::min(shortest, without);
        if (wanted < without - 0.05) {
            continue;
        }
        double least = 0.0;
        double most = spec.length;
        for (int i = 0; i < 40; ++i) {
            const double half = 0.5 * (least + most);
            (hang(handle, half).length < wanted ? least : most) = half;
        }
        Way way = hang(handle, 0.5 * (least + most));
        if (course.way.curves.empty() || way.tightest > course.way.tightest) {
            course.way = std::move(way);
        }
    }
    if (course.way.curves.empty()) {
        return "Between these places the hose needs at least " +
                            std::to_string(std::lround(std::ceil(shortest + 2.0 * course.straight - 0.05))) + " mm";
    }
    return {};
}

Result<Course> Lay(const std::vector<RoutePort>& ports, const std::vector<FrameLine>& middle, const HoseSpec& spec) {
    using Out = Result<Course>;
    if (spec.outer <= 0.0 || spec.wall <= 0.0 || 2.0 * spec.wall >= spec.outer) {
        return Out::Failure("The wall must be thinner than half the diameter");
    }
    if (spec.minRadius <= 0.5 * spec.outer) {
        return Out::Failure("The bend radius must be more than half the diameter");
    }
    auto corners = CornersOf(middle);
    if (!corners) {
        return Out::Failure(corners.error);
    }
    auto& via = corners.value;
    Course course;
    course.straight = spec.straight > 0.0 ? spec.straight : 1.5 * spec.outer;
    if (ports.size() == 2) {
        course.start = ports[0];
        course.end = ports[1];
        if (via.size() > 1 && Norm(Minus(via.front(), ports[0].at)) > Norm(Minus(via.back(), ports[0].at))) {
            std::ranges::reverse(via);
        }
    } else if (ports.empty() && via.size() > 1) {
        course.start = {via.front(), Unit(Minus(via[1], via[0]))};
        course.end = {via.back(), Unit(Minus(via[via.size() - 2], via.back()))};
    } else {
        return Out::Failure("Select the two places that the hose connects, or a sketch with its way");
    }
    const Vec3 from = Add(course.start.at, course.start.out, course.straight);
    const Vec3 to = Add(course.end.at, course.end.out, course.straight);
    const Vec3 arriving = Minus({}, course.end.out);
    // Drawn points inside the straight ends say nothing new.
    std::vector<Vec3> points{from};
    for (const auto& p : via) {
        if (Norm(Minus(p, course.start.at)) > 1.5 * course.straight && Norm(Minus(p, course.end.at)) > 1.5 * course.straight) {
            points.push_back(p);
        }
    }
    points.push_back(to);
    const double distance = Norm(Minus(to, from));
    if (distance < spec.outer) {
        return Out::Failure("The two ends of the hose are too close to each other");
    }
    if (points.size() > 2) {
        if (spec.length > 0.0) {
            return Out::Failure("The length can only be set for a hose that runs freely between two places");
        }
        course.way = Measure(Through(points, course.start.out, arriving));
    } else if (spec.length <= 0.0) {
        RunFreely(spec, course, from, to, distance);
    } else {
        if (std::string problem = HangDown(spec, course, from, to, arriving, distance); !problem.empty()) {
            return Out::Failure(std::move(problem));
        }
    }
    if (course.way.tightest < spec.minRadius) {
        return Out::Failure("The hose bends to a radius of " + std::to_string(std::lround(course.way.tightest)) +
                            " mm, but it needs at least " + std::to_string(std::lround(spec.minRadius)) + " mm");
    }
    course.way.length += 2.0 * course.straight;
    return Out::Success(std::move(course));
}

CubicCurve Straight(const Vec3& from, const Vec3& to) {
    const Vec3 way = Minus(to, from);
    return {from, Add(from, way, 1.0 / 3.0), Add(from, way, 2.0 / 3.0), to};
}

} // namespace

Result<HoseFacts> DescribeHose(const std::vector<RoutePort>& ports, const std::vector<FrameLine>& middle, const HoseSpec& spec) {
    const auto course = Lay(ports, middle, spec);
    return course ? Result<HoseFacts>::Success({course.value.way.length, course.value.way.tightest})
                  : Result<HoseFacts>::Failure(course.error);
}

Result<PipeRoute> MakeHose(const std::vector<RoutePort>& ports, const std::vector<FrameLine>& middle, const HoseSpec& spec) {
    using Out = Result<PipeRoute>;
    const auto course = Lay(ports, middle, spec);
    if (!course) {
        return Out::Failure(course.error);
    }
    const auto& [start, end, straight, way] = course.value;
    const auto hose = kernel::SweepTube({{Straight(start.at, way.curves.front()[0])}, way.curves, {Straight(way.curves.back()[3], end.at)}},
                                        spec.outer, spec.outer - 2.0 * spec.wall);
    if (!hose) {
        return Out::Failure(hose.error);
    }
    PipeRoute route;
    route.parts.push_back({PipePart::Kind::Hose, hose.value, way.length, 0.0, false});
    route.tubes.push_back({way.length, way.length, {}});
    for (const auto* port : {&start, &end}) {
        if (!spec.sleeves) {
            break;
        }
        const Piece ring{false, port->at, Add(port->at, port->out, straight), {}, {}, 0.0, straight};
        const auto sleeve = Sweep(ring, 1.3 * spec.outer, spec.outer);
        if (!sleeve) {
            return Out::Failure(sleeve.error);
        }
        route.parts.push_back({PipePart::Kind::Sleeve, sleeve.value, 0.0, 0.0, false});
    }
    return Out::Success(std::move(route));
}

} // namespace spark3d::generators
