#include "spark3d/simulation/cooling.hpp"

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

/// The box that a place lies in.
std::optional<std::size_t> BoxAt(const std::vector<double>& lines, double at) {
    if (lines.size() < 2 || !(at >= lines.front()) || !(at <= lines.back())) {
        return std::nullopt;
    }
    const auto after = std::ranges::upper_bound(lines, at);
    return std::min(static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, after - lines.begin() - 1)), lines.size() - 2);
}

double Middle(const std::vector<double>& lines, std::size_t i) {
    return 0.5 * (lines[i] + lines[i + 1]);
}

struct AirAt {
    Vec3 velocity;
    double temperature = 0.0;
    double box = 0.0; // mm, the smallest side of the box there
};

/// Between the middles of the boxes. The air stands still in the parts. Nothing in a part or outside.
std::optional<AirAt> Look(const AirField& air, const Vec3& p) {
    const auto at = Values(p);
    std::array<std::size_t, 3> own{};
    std::array<std::array<std::size_t, 2>, 3> box{};
    std::array<double, 3> share{};
    AirAt out;
    out.box = 1.0e300;
    for (std::size_t a = 0; a < 3; ++a) {
        const auto found = BoxAt(air.lines[a], at[a]);
        if (!found) {
            return std::nullopt;
        }
        own[a] = *found;
        const auto& lines = air.lines[a];
        const std::size_t low = at[a] < Middle(lines, *found) && *found > 0 ? *found - 1 : *found;
        const std::size_t high = std::min(low + 1, air.Count(a) - 1);
        box[a] = {low, high};
        const double gap = Middle(lines, high) - Middle(lines, low);
        share[a] = gap > 0.0 ? std::clamp((at[a] - Middle(lines, low)) / gap, 0.0, 1.0) : 0.0;
        out.box = std::min(out.box, lines[*found + 1] - lines[*found]);
    }
    if (air.part[air.At(own[0], own[1], own[2])] >= 0) {
        return std::nullopt;
    }
    double warm = 0.0;
    for (std::size_t n = 0; n < 8; ++n) {
        const std::array<std::size_t, 3> high{n & 1U, n >> 1U & 1U, n >> 2U};
        double weight = 1.0;
        for (std::size_t a = 0; a < 3; ++a) {
            weight *= high[a] == 1 ? share[a] : 1.0 - share[a];
        }
        const std::size_t cell = air.At(box[0][high[0]], box[1][high[1]], box[2][high[2]]);
        out.velocity = Plus(out.velocity, Times(air.velocity[cell], weight));
        if (air.part[cell] < 0) {
            warm += weight;
            out.temperature += weight * air.temperature[cell];
        }
    }
    out.temperature = warm > 1.0e-9 ? out.temperature / warm : air.temperature[air.At(own[0], own[1], own[2])];
    return out;
}

} // namespace

namespace {

ColoredSurface Slice(const AirField& air, std::size_t axis, double place, AirQuantity quantity, bool parts) {
    ColoredSurface out;
    const auto layer = BoxAt(air.lines.at(axis), place);
    if (!layer) {
        return out;
    }
    const std::size_t u = (axis + 1) % 3;
    const std::size_t v = (axis + 2) % 3;
    const std::size_t wide = air.Count(u) + 1;
    const std::size_t all = wide * (air.Count(v) + 1);
    std::vector<double> sums(all, 0.0);
    std::vector<int> counts(all, 0);
    const auto cellAt = [&](std::size_t i, std::size_t j) {
        std::array<std::size_t, 3> at{};
        at[axis] = *layer;
        at[u] = i;
        at[v] = j;
        return air.At(at[0], at[1], at[2]);
    };
    for (std::size_t j = 0; j < air.Count(v); ++j) {
        for (std::size_t i = 0; i < air.Count(u); ++i) {
            const std::size_t cell = cellAt(i, j);
            if ((air.part[cell] >= 0) != parts) {
                continue;
            }
            const double value = quantity == AirQuantity::Temperature ? air.temperature[cell] : Length(air.velocity[cell]);
            for (const std::size_t corner : {i + wide * j, i + 1 + wide * j, i + wide * (j + 1), i + 1 + wide * (j + 1)}) {
                sums[corner] += value;
                ++counts[corner];
            }
        }
    }
    std::vector<int> number(all, -1);
    const auto point = [&](std::size_t i, std::size_t j) {
        const std::size_t corner = i + wide * j;
        if (number[corner] < 0) {
            number[corner] = static_cast<int>(out.points.size());
            std::array<double, 3> at{};
            at[axis] = place;
            at[u] = air.lines[u][i];
            at[v] = air.lines[v][j];
            out.points.push_back({at[0], at[1], at[2]});
            out.values.push_back(sums[corner] / counts[corner]);
        }
        return number[corner];
    };
    for (std::size_t j = 0; j < air.Count(v); ++j) {
        for (std::size_t i = 0; i < air.Count(u); ++i) {
            if ((air.part[cellAt(i, j)] >= 0) == parts) {
                const int a = point(i, j);
                const int b = point(i + 1, j);
                const int c = point(i + 1, j + 1);
                const int d = point(i, j + 1);
                out.triangles.push_back({a, b, c});
                out.triangles.push_back({a, c, d});
            }
        }
    }
    return out;
}

} // namespace

ColoredSurface SliceAir(const AirField& air, std::size_t axis, double place, AirQuantity quantity) {
    return Slice(air, axis, place, quantity, false);
}

ColoredSurface SliceParts(const AirField& air, std::size_t axis, double place) {
    return Slice(air, axis, place, AirQuantity::Temperature, true);
}

std::vector<AirLine> AirLines(const AirField& air, int count) {
    std::vector<AirLine> out;
    double fastest = 0.0;
    std::vector<std::size_t> starts; // Air beside a part
    for (std::size_t k = 1; k + 1 < air.Count(2); ++k) {
        for (std::size_t j = 1; j + 1 < air.Count(1); ++j) {
            for (std::size_t i = 1; i + 1 < air.Count(0); ++i) {
                const std::size_t cell = air.At(i, j, k);
                fastest = std::max(fastest, Length(air.velocity[cell]));
                const std::array around{air.At(i - 1, j, k), air.At(i + 1, j, k), air.At(i, j - 1, k), air.At(i, j + 1, k), air.At(i, j, k - 1), air.At(i, j, k + 1)};
                if (air.part[cell] < 0 && std::ranges::any_of(around, [&air](std::size_t c) { return air.part[c] >= 0; })) {
                    starts.push_back(cell);
                }
            }
        }
    }
    if (starts.empty() || !(fastest > 0.0) || count < 1) {
        return out;
    }
    const auto trace = [&](Vec3 at, double sign, AirLine& line) {
        for (int step = 0; step < 3000; ++step) {
            const auto here = Look(air, at);
            const double speed = here ? Length(here->velocity) : 0.0;
            if (!here || speed < 1.0e-3 * fastest) {
                return;
            }
            line.points.push_back(at);
            line.temperatures.push_back(here->temperature);
            line.speeds.push_back(speed);
            const double way = 0.5 * here->box * sign;
            const auto half = Look(air, Plus(at, Times(here->velocity, 0.5 * way / speed)));
            const Vec3 along = half && Length(half->velocity) > 0.0 ? Unit(half->velocity) : Times(here->velocity, 1.0 / speed);
            at = Plus(at, Times(along, way));
        }
    };
    const auto wanted = std::min(static_cast<std::size_t>(count), starts.size());
    for (std::size_t n = 0; n < wanted; ++n) {
        const std::size_t cell = starts[(2 * n + 1) * starts.size() / (2 * wanted)];
        const std::size_t i = cell % air.Count(0);
        const std::size_t j = cell / air.Count(0) % air.Count(1);
        const std::size_t k = cell / (air.Count(0) * air.Count(1));
        const Vec3 start{Middle(air.lines[0], i), Middle(air.lines[1], j), Middle(air.lines[2], k)};
        AirLine back;
        AirLine line;
        trace(start, -1.0, back);
        trace(start, 1.0, line);
        if (back.points.size() + line.points.size() < 4) {
            continue;
        }
        const auto join = [](auto& before, auto& after) {
            std::ranges::reverse(before);
            if (!before.empty()) {
                before.pop_back(); // Both begin at the same point.
            }
            after.insert(after.begin(), before.begin(), before.end());
        };
        join(back.points, line.points);
        join(back.temperatures, line.temperatures);
        join(back.speeds, line.speeds);
        out.push_back(std::move(line));
    }
    return out;
}

} // namespace spark3d::simulation
