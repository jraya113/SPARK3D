#include "spark3d/assembly/explode.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>

namespace spark3d::assembly {

namespace {

using kernel::BoundingBox;
using kernel::Vec3;

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Times(const Vec3& v, double by) { return {v.x * by, v.y * by, v.z * by}; }

struct Span {
    double from = 0.0;
    double to = 0.0;
};

/// The shadow of a box on a line.
Span Along(const BoundingBox& box, const Vec3& direction) {
    const auto low = [](double d, double min, double max) { return d >= 0.0 ? d * min : d * max; };
    const Vec3 back = Times(direction, -1.0);
    return {low(direction.x, box.min.x, box.max.x) + low(direction.y, box.min.y, box.max.y) +
                low(direction.z, box.min.z, box.max.z),
            -(low(back.x, box.min.x, box.max.x) + low(back.y, box.min.y, box.max.y) + low(back.z, box.min.z, box.max.z))};
}

double SizeOf(const BoundingBox& box) { return box.SizeX() * box.SizeY() * box.SizeZ(); }

/// How much further the part reaches than the base.
double Beyond(const BoundingBox& part, const BoundingBox& base, const Vec3& direction) {
    return Along(part, direction).to - Along(base, direction).to;
}

Vec3 WayOut(const ExplodedPart& part, const BoundingBox& base, double slack) {
    if (part.axis && Dot(*part.axis, *part.axis) > 0.0) {
        const Vec3 unit = Times(*part.axis, 1.0 / std::sqrt(Dot(*part.axis, *part.axis)));
        const Vec3 other = Times(unit, -1.0);
        const double ahead = Beyond(part.box, base, unit);
        const double behind = Beyond(part.box, base, other);
        // Up, or to the front of the model, when both ends are the same
        const bool isUp = unit.z > 1.0e-9 || (std::abs(unit.z) <= 1.0e-9 && unit.x + unit.y > 0.0);
        return std::abs(ahead - behind) <= slack ? (isUp ? unit : other) : ahead > behind ? unit : other;
    }
    constexpr std::array<Vec3, 6> kWays{{{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}}};
    // Beside the base: away from it. Inside it: where it sticks out most.
    const Vec3* apart = nullptr;
    const Vec3* longest = kWays.data();
    double widestGap = 0.0;
    double most = -std::numeric_limits<double>::infinity();
    for (const auto& way : kWays) {
        const double gap = Along(part.box, way).from - Along(base, way).to;
        if (gap >= -slack && (!apart || gap > widestGap + slack)) {
            apart = &way;
            widestGap = gap;
        }
        if (const double beyond = Beyond(part.box, base, way); beyond > most + slack) {
            longest = &way;
            most = beyond;
        }
    }
    return apart ? *apart : *longest;
}

/// True when one part is in the way of the other as it moves along `direction`.
bool InLine(const BoundingBox& a, const BoundingBox& b, const Vec3& direction, double slack) {
    const Vec3 start = std::abs(direction.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    const double along = Dot(start, direction);
    Vec3 u{start.x - along * direction.x, start.y - along * direction.y, start.z - along * direction.z};
    u = Times(u, 1.0 / std::sqrt(Dot(u, u)));
    const Vec3 v{direction.y * u.z - direction.z * u.y, direction.z * u.x - direction.x * u.z,
                 direction.x * u.y - direction.y * u.x};
    for (const Vec3& side : {u, v}) {
        const Span one = Along(a, side);
        const Span two = Along(b, side);
        if (one.from >= two.to - slack || two.from >= one.to - slack) {
            return false;
        }
    }
    return true;
}

/// The way out of a screw is toward its head. A nut goes the other way, and a washer with the end that it is nearer to.
std::optional<Vec3> WayOfFastener(const std::vector<ExplodedPart>& parts, std::size_t index, double slack) {
    const auto unit = [](const Vec3& v) { return Times(v, 1.0 / std::sqrt(Dot(v, v))); };
    const auto& part = parts[index];
    if (!part.axis || part.role == ExplodedPart::Role::Part || Dot(*part.axis, *part.axis) <= 0.0) {
        return std::nullopt;
    }
    if (part.role == ExplodedPart::Role::Screw) {
        return unit(*part.axis);
    }
    const auto middle = [](const BoundingBox& box) { return Vec3{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)}; };
    for (const auto& screw : parts) {
        if (screw.role != ExplodedPart::Role::Screw || !screw.axis || Dot(*screw.axis, *screw.axis) <= 0.0) {
            continue;
        }
        const Vec3 way = unit(*screw.axis);
        const Vec3 a = middle(part.box);
        const Vec3 b = middle(screw.box);
        const Vec3 between{a.x - b.x, a.y - b.y, a.z - b.z};
        const double along = Dot(between, way);
        const double aside = Dot(between, between) - along * along;
        const Span own = Along(part.box, way);
        const Span shank = Along(screw.box, way);
        if (aside < 1.0e4 * slack * slack && own.from < shank.to + slack && own.to > shank.from - slack) {
            return along > 0.0 ? way : Times(way, -1.0);
        }
    }
    return std::nullopt;
}

bool IsMeasured(const ExplodedPart& part) {
    const auto& [low, high] = part.box;
    return std::ranges::all_of(std::array{low.x, low.y, low.z, high.x, high.y, high.z}, [](double at) { return std::isfinite(at); });
}

/// How far each part moves. All of them have a size.
std::vector<Vec3> WaysApart(const std::vector<ExplodedPart>& parts, double gap) {
    std::vector<Vec3> out(parts.size());
    if (parts.size() < 2) {
        return out;
    }
    auto base = std::find_if(parts.begin(), parts.end(), [](const auto& p) { return p.base; });
    if (base == parts.end()) {
        base = std::max_element(parts.begin(), parts.end(),
                                [](const auto& a, const auto& b) { return SizeOf(a.box) < SizeOf(b.box); });
    }
    const auto first = static_cast<std::size_t>(base - parts.begin());
    const double slack = 1.0e-4 * std::max({base->box.SizeX(), base->box.SizeY(), base->box.SizeZ(), 1.0e-6});

    std::vector<Vec3> ways(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i != first && !parts[i].base) {
            ways[i] = WayOfFastener(parts, i, slack).value_or(WayOut(parts[i], base->box, slack));
        }
    }
    const auto stays = [&](std::size_t i) { return i == first || parts[i].base; };
    const auto sameWay = [&](std::size_t i, std::size_t j) { return !stays(j) && Dot(ways[i], ways[j]) > 0.999; };

    // The ones further out know how far the nearer ones went. A bolt reaches out furthest, or as far as
    // the part that it holds, and then it starts deeper.
    std::vector<std::size_t> order(parts.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::erase_if(order, stays);
    const auto reach = [&](std::size_t i) {
        const Span s = Along(parts[i].box, ways[i]); // Rounded, so that equal ends compare as equal
        return std::pair{std::llround(s.to / slack), -std::llround(s.from / slack)};
    };
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return reach(a) < reach(b); });
    // Whatever lies around a screw comes off after it only when it lies wholly behind the screw.
    const auto isFastener = [&](std::size_t i) { return parts[i].role != ExplodedPart::Role::Part; };
    const auto goesFirst = [&](std::size_t a, std::size_t b) {
        if (isFastener(a) == isFastener(b)) {
            return reach(a) < reach(b);
        }
        const std::size_t held = isFastener(a) ? b : a;
        const std::size_t fastener = isFastener(a) ? a : b;
        const bool isBehind = Along(parts[held].box, ways[held]).from >= Along(parts[fastener].box, ways[held]).to - slack;
        return isBehind == (fastener == a);
    };
    std::vector<std::size_t> sorted;
    while (!order.empty()) {
        const auto isFree = [&](std::size_t i) {
            return std::none_of(order.begin(), order.end(), [&](std::size_t j) {
                return j != i && sameWay(i, j) && InLine(parts[i].box, parts[j].box, ways[i], slack) && goesFirst(j, i);
            });
        };
        auto next = std::find_if(order.begin(), order.end(), isFree);
        next = next == order.end() ? order.begin() : next;
        sorted.push_back(*next);
        order.erase(next);
    }
    order = std::move(sorted);
    std::vector<double> distance(parts.size(), 0.0);
    for (std::size_t n = 0; n < order.size(); ++n) {
        const std::size_t i = order[n];
        const Vec3& way = ways[i];
        const Span own = Along(parts[i].box, way);
        double far = gap;
        const auto pass = [&](std::size_t j) {
            if (InLine(parts[i].box, parts[j].box, way, slack)) {
                far = std::max(far, distance[j] + std::max(0.0, Along(parts[j].box, way).to - own.from) + gap);
            }
        };
        for (std::size_t j = 0; j < parts.size(); ++j) {
            if (stays(j)) {
                pass(j);
            }
        }
        for (std::size_t m = 0; m < n; ++m) {
            if (sameWay(i, order[m])) {
                pass(order[m]);
            }
        }
        distance[i] = far;
        out[i] = Times(way, far);
    }
    return out;
}

} // namespace

std::vector<Vec3> Explode(const std::vector<ExplodedPart>& parts, double gap) {
    // Nothing says where a part without a size is, so it stays, and the others come apart as if it were not there.
    std::vector<ExplodedPart> measured;
    std::ranges::copy_if(parts, std::back_inserter(measured), IsMeasured);
    const auto ways = WaysApart(measured, gap);
    std::vector<Vec3> out(parts.size());
    auto next = ways.begin();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (IsMeasured(parts[i])) {
            out[i] = *next++;
        }
    }
    return out;
}

} // namespace spark3d::assembly
