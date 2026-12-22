#include "spark3d/generators/routes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::Result;
using kernel::Vec3;
using Lines = std::vector<FrameLine>;

constexpr double kSame = 1.0e-4; // Points this close, in mm, are one
constexpr double kLevel = 1.0e-3; // Two places this close to the same height are at the same height

Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
double Distance(const Vec3& a, const Vec3& b) {
    const Vec3 d = Add(a, b, -1.0);
    return std::sqrt(Dot(d, d));
}

/// Lines through the points, without the ones that have no length.
Lines Through(const std::vector<Vec3>& points) {
    Lines lines;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const Vec3 from = lines.empty() ? points.front() : lines.back().to;
        if (Distance(from, points[i]) > kSame) {
            lines.push_back({from, points[i]});
        }
    }
    return lines;
}

/// The ways from one point to another that only run along the axes, one for each order of the axes.
std::vector<std::vector<Vec3>> AlongAxes(const Vec3& from, const Vec3& to) {
    const std::array<Vec3, 3> parts{Vec3{to.x - from.x, 0, 0}, Vec3{0, to.y - from.y, 0}, Vec3{0, 0, to.z - from.z}};
    std::array<std::size_t, 3> order{0, 1, 2};
    std::vector<std::vector<Vec3>> ways;
    do {
        std::vector<Vec3> way{from};
        for (const std::size_t axis : order) {
            const Vec3 next = Add(way.back(), parts[axis]);
            if (Distance(way.back(), next) > kLevel) {
                way.push_back(next);
            }
        }
        if (way.size() > 1) {
            way.back() = to; // Takes up what was too small for a line of its own.
        } else {
            way.push_back(to);
        }
        ways.push_back(std::move(way));
    } while (std::next_permutation(order.begin(), order.end()));
    return ways;
}

using Points = std::vector<Vec3>;

/// Of the ways that can be bent, the one with the fewest bends, and of those the shortest. `after` is
/// what the route goes on with. It has to leave room for the bend as well.
std::optional<Lines> Best(const std::vector<Points>& ways, const Lines& after, double bendRadius) {
    std::optional<Lines> best;
    std::size_t fewest = 0;
    double shortest = 0.0;
    for (const auto& points : ways) {
        Lines lines = Through(points);
        Lines all = lines;
        all.insert(all.end(), after.begin(), after.end());
        const auto runs = DescribePipe(all, bendRadius);
        if (!runs || runs.value.size() != 1) {
            continue;
        }
        const std::size_t bends = runs.value[0].bends.size();
        const double length = runs.value[0].length;
        if (!best || bends < fewest || (bends == fewest && length < shortest - kLevel)) {
            best = std::move(lines);
            fewest = bends;
            shortest = length;
        }
    }
    return best;
}

/// Leaves `port` straight and goes to `goal`, then through `last`.
std::optional<Lines> Way(const RoutePort& port, const std::function<Vec3(double straight)>& goal, const Points& last,
                         const Lines& after, const PortRouteSpec& spec) {
    std::vector<double> lengths;
    if (spec.straight > 0.0) {
        lengths = {spec.straight};
    } else {
        for (int step = 3; step <= 40; ++step) {
            lengths.push_back(0.5 * step * spec.bendRadius);
        }
        for (const double tight : {1.0, 0.75, 0.5, 0.25}) {
            lengths.push_back(tight * spec.bendRadius);
        }
        if (spec.least > 0.0) { // Room for a part at the end
            for (double& length : lengths) {
                length += spec.least;
            }
        }
    }
    auto styles = std::vector{spec.style};
    if (spec.style == RouteStyle::AlongAxes) {
        styles.push_back(RouteStyle::Direct); // For places that are too close to each other for two bends
    }
    for (const auto style : styles) {
        for (const double straight : lengths) {
            const Vec3 from = Add(port.at, port.out, straight);
            const Vec3 to = goal(straight);
            std::vector<Points> ways = style == RouteStyle::Direct ? std::vector<Points>{{from, to}} : AlongAxes(from, to);
            for (auto& way : ways) {
                way.insert(way.begin(), port.at);
                way.insert(way.end(), last.begin(), last.end());
            }
            if (auto best = Best(ways, after, spec.bendRadius)) {
                return best;
            }
        }
    }
    return std::nullopt;
}

Result<Lines> Between(const RoutePort& a, const RoutePort& b, const PortRouteSpec& spec) {
    const double distance = Distance(a.at, b.at);
    if (distance < kSame) {
        return Result<Lines>::Failure("Both ends of the route are at the same place");
    }
    const Vec3 along = Add({}, Add(b.at, a.at, -1.0), 1.0 / distance);
    if (Dot(a.out, along) > 1.0 - 1.0e-9 && Dot(b.out, along) < -1.0 + 1.0e-9) {
        return Result<Lines>::Success({{a.at, b.at}}); // They face each other.
    }
    auto way = Way(a, [&](double straight) { return Add(b.at, b.out, straight); }, {b.at}, {}, spec);
    return way ? Result<Lines>::Success(std::move(*way))
               : Result<Lines>::Failure("There is no room for the bends between these places. Use a smaller bend "
                                        "radius, another length for the straight ends, or draw a sketch for the way");
}

} // namespace

Result<Lines> ConnectPorts(const std::vector<RoutePort>& ports, const Lines& middle, const PortRouteSpec& spec) {
    if (middle.empty()) {
        if (ports.size() != 2) {
            return Result<Lines>::Failure(ports.size() < 2 ? "Select the two places that the route connects"
                                                           : "Draw a sketch for the branches between more than two places");
        }
        return Between(ports[0], ports[1], spec);
    }
    // Each place takes the nearest open end of the drawn lines.
    auto ends = RouteEnds(middle);
    if (ends.size() < ports.size()) {
        return Result<Lines>::Failure("The sketch has fewer open ends than there are places to connect");
    }
    Lines first; // The ends of the route count in the order of its lines, so the places come first.
    Lines rest = middle;
    for (const auto& port : ports) {
        const auto end = std::min_element(ends.begin(), ends.end(), [&](const auto& a, const auto& b) {
            return Distance(a.at, port.at) < Distance(b.at, port.at);
        });
        if (Distance(end->at, port.at) >= kSame) {
            const Vec3 goal = end->at;
            const Lines after = end->straight > kSame ? Lines{{goal, Add(goal, end->out, -end->straight)}} : Lines{};
            const auto way = Way(port, [&](double) { return goal; }, {}, after, spec);
            if (!way) {
                return Result<Lines>::Failure("There is no room for the bends between the sketch and a place. End the "
                                              "sketch farther away, or use a smaller bend radius");
            }
            first.insert(first.end(), way->begin(), way->end());
        } else if (const auto line = std::find_if(rest.begin(), rest.end(), [&](const FrameLine& l) {
                       return Distance(l.from, port.at) < kSame || Distance(l.to, port.at) < kSame;
                   });
                   line != rest.end()) {
            if (Distance(line->to, port.at) < kSame) {
                std::swap(line->from, line->to);
                line->axis = Add({}, line->axis, -1.0);
            }
            first.push_back(*line);
            rest.erase(line);
        }
        ends.erase(end);
    }
    first.insert(first.end(), rest.begin(), rest.end());
    return Result<Lines>::Success(std::move(first));
}

} // namespace spark3d::generators
