#include "spark3d/simulation/infill_plan.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <numeric>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr int kMostPlaces = 40; // Along the longest side of the body
constexpr std::array kDensities{0.15, 0.2, 0.3, 0.4, 0.55, 0.7, 0.85};

std::size_t IndexOf(const InfillPlan& plan, int x, int y, int z) {
    return static_cast<std::size_t>(x) +
           static_cast<std::size_t>(plan.count[0]) *
               (static_cast<std::size_t>(y) + static_cast<std::size_t>(plan.count[1]) * static_cast<std::size_t>(z));
}

Vec3 PlaceOf(const InfillPlan& plan, int x, int y, int z) {
    return {plan.origin.x + plan.step * x, plan.origin.y + plan.step * y, plan.origin.z + plan.step * z};
}

} // namespace

bool operator==(const InfillPlan& a, const InfillPlan& b) {
    return Values(a.origin) == Values(b.origin) && a.step == b.step && a.count == b.count && a.densities == b.densities &&
           a.levels == b.levels;
}

double InfillPlan::DensityAt(const Vec3& at, double base) const {
    if (IsEmpty()) {
        return base;
    }
    const std::array<double, 3> away{(at.x - origin.x) / step, (at.y - origin.y) / step, (at.z - origin.z) / step};
    std::array<int, 3> corner{};
    std::array<double, 3> part{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!(away[i] >= 0.0 && away[i] < count[i] - 1)) {
            return base;
        }
        corner[i] = static_cast<int>(away[i]);
        part[i] = away[i] - corner[i];
    }
    // Each cube has six tetrahedra. The one around the place goes along the axes in this order.
    std::array<std::size_t, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&part](std::size_t a, std::size_t b) { return part[a] > part[b]; });
    std::array<std::pair<int, double>, 4> around; // Level and share
    around[0] = {levels[IndexOf(*this, corner[0], corner[1], corner[2])], 1.0 - part[order[0]]};
    for (std::size_t i = 0; i < 3; ++i) {
        ++corner[order[i]];
        around[i + 1] = {levels[IndexOf(*this, corner[0], corner[1], corner[2])], part[order[i]] - (i < 2 ? part[order[i + 1]] : 0.0)};
    }
    for (std::size_t level = densities.size(); level > 0; --level) {
        double inside = 0.0;
        for (const auto& [its, share] : around) {
            inside += its >= static_cast<int>(level) ? share : 0.0;
        }
        if (inside >= 0.5) {
            return densities[level - 1];
        }
    }
    return base;
}

ClosedSurface SurfaceOf(const InfillPlan& plan, std::size_t level) {
    ClosedSurface out;
    std::map<std::pair<std::size_t, std::size_t>, std::uint32_t> known; // The point between two places
    struct Corner {
        std::size_t index = 0;
        Vec3 at;
        bool inside = false;
    };
    const auto between = [&](const Corner& a, const Corner& b) {
        const auto [it, isNew] = known.try_emplace(std::minmax(a.index, b.index), static_cast<std::uint32_t>(out.points.size()));
        if (isNew) {
            out.points.push_back(Times(Plus(a.at, b.at), 0.5));
        }
        return it->second;
    };
    const auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, const Vec3& outward) {
        const Vec3 normal = Cross(Minus(out.points[b], out.points[a]), Minus(out.points[c], out.points[a]));
        if (Dot(normal, outward) < 0.0) {
            std::swap(b, c);
        }
        out.triangles.push_back({a, b, c});
    };
    for (int z = 0; z + 1 < plan.count[2]; ++z) {
        for (int y = 0; y + 1 < plan.count[1]; ++y) {
            for (int x = 0; x + 1 < plan.count[0]; ++x) {
                std::array<int, 3> order{0, 1, 2};
                do {
                    std::array<int, 3> at{x, y, z};
                    std::vector<Corner> in;
                    std::vector<Corner> away;
                    for (std::size_t i = 0; i < 4; ++i) {
                        if (i > 0) {
                            ++at[static_cast<std::size_t>(order[i - 1])];
                        }
                        const std::size_t index = IndexOf(plan, at[0], at[1], at[2]);
                        const bool inside = plan.levels[index] >= level;
                        (inside ? in : away).push_back({index, PlaceOf(plan, at[0], at[1], at[2]), inside});
                    }
                    if (in.empty() || away.empty()) {
                        continue;
                    }
                    const auto middle = [](const std::vector<Corner>& corners) {
                        Vec3 sum;
                        for (const auto& c : corners) {
                            sum = Plus(sum, Times(c.at, 1.0 / static_cast<double>(corners.size())));
                        }
                        return sum;
                    };
                    const Vec3 outward = Minus(middle(away), middle(in));
                    if (in.size() == 2) {
                        const auto a = between(in[0], away[0]);
                        const auto b = between(in[0], away[1]);
                        const auto c = between(in[1], away[1]);
                        const auto d = between(in[1], away[0]);
                        add(a, b, c, outward);
                        add(a, c, d, outward);
                    } else {
                        const auto& alone = in.size() == 1 ? in[0] : away[0];
                        const auto& others = in.size() == 1 ? away : in;
                        add(between(alone, others[0]), between(alone, others[1]), between(alone, others[2]), outward);
                    }
                } while (std::next_permutation(order.begin(), order.end()));
            }
        }
    }
    return out;
}

InfillPlan EmptyPlan(const kernel::BoundingBox& body, double base, double most) {
    InfillPlan plan;
    const std::array sizes{body.SizeX(), body.SizeY(), body.SizeZ()};
    plan.step = std::max(1.0, *std::max_element(sizes.begin(), sizes.end()) / kMostPlaces);
    // Two places more on each side, so that the regions go on through the wall and still close
    const auto start = [&plan](double low, double size, int count) { return low + 0.5 * size - 0.5 * plan.step * (count - 1); };
    for (std::size_t i = 0; i < 3; ++i) {
        plan.count[i] = static_cast<int>(std::ceil(sizes[i] / plan.step)) + 5;
    }
    plan.origin = {start(body.min.x, sizes[0], plan.count[0]), start(body.min.y, sizes[1], plan.count[1]),
                   start(body.min.z, sizes[2], plan.count[2])};
    for (const double density : kDensities) {
        if (density > base + 0.03 && density < most - 0.03) {
            plan.densities.push_back(density);
        }
    }
    plan.densities.push_back(most);
    plan.levels.assign(static_cast<std::size_t>(plan.count[0]) * static_cast<std::size_t>(plan.count[1]) * static_cast<std::size_t>(plan.count[2]), 0);
    return plan;
}

void Reinforce(InfillPlan& plan, const std::vector<InfillLoad>& loads, double base, double mean) {
    if (plan.IsEmpty() || plan.densities.empty()) {
        return;
    }
    const double most = plan.densities.back();
    double all = 0.0;
    std::vector<double> wanted; // Up to a factor that all share
    wanted.reserve(loads.size());
    for (const auto& load : loads) {
        wanted.push_back(load.density * std::sqrt(std::max(0.0, load.energy)));
        all += load.volume;
    }
    const auto meanWith = [&](double factor) {
        double sum = 0.0;
        for (std::size_t i = 0; i < loads.size(); ++i) {
            sum += loads[i].volume * std::clamp(factor * wanted[i], base, most);
        }
        return sum / all;
    };
    const double highest = wanted.empty() ? 0.0 : *std::max_element(wanted.begin(), wanted.end());
    if (!(highest > 0.0) || !(all > 0.0)) {
        return;
    }
    double low = 0.0;
    double high = most / highest;
    while (meanWith(high) < std::min(mean, 0.999 * most) && high < 1.0e12 / highest) {
        high *= 2.0;
    }
    for (int i = 0; i < 60; ++i) {
        const double middle = 0.5 * (low + high);
        (meanWith(middle) < mean ? low : high) = middle;
    }

    // Each place takes the average of the elements around it.
    std::vector<double> sum(plan.levels.size(), 0.0);
    std::vector<double> weight(plan.levels.size(), 0.0);
    for (std::size_t i = 0; i < loads.size(); ++i) {
        const auto& load = loads[i];
        const double density = std::clamp(high * wanted[i], base, most);
        const double reach = load.reach + plan.step;
        const std::array at{load.at.x - plan.origin.x, load.at.y - plan.origin.y, load.at.z - plan.origin.z};
        std::array<int, 3> first{};
        std::array<int, 3> last{};
        for (std::size_t k = 0; k < 3; ++k) {
            first[k] = std::max(1, static_cast<int>(std::ceil((at[k] - reach) / plan.step)));
            last[k] = std::min(plan.count[k] - 2, static_cast<int>(std::floor((at[k] + reach) / plan.step)));
        }
        for (int z = first[2]; z <= last[2]; ++z) {
            for (int y = first[1]; y <= last[1]; ++y) {
                for (int x = first[0]; x <= last[0]; ++x) {
                    const double away = Length(Minus(PlaceOf(plan, x, y, z), load.at)) / reach;
                    if (away < 1.0) {
                        const double share = load.volume * (1.0 - away) * (1.0 - away);
                        sum[IndexOf(plan, x, y, z)] += share * density;
                        weight[IndexOf(plan, x, y, z)] += share;
                    }
                }
            }
        }
    }
    for (std::size_t i = 0; i < plan.levels.size(); ++i) {
        const double density = weight[i] > 0.0 ? sum[i] / weight[i] : base;
        std::size_t level = 0;
        for (std::size_t k = 1; k <= plan.densities.size(); ++k) { // The nearest one
            const double below = k == 1 ? base : plan.densities[k - 2];
            level = density >= 0.5 * (below + plan.densities[k - 1]) ? k : level;
        }
        plan.levels[i] = static_cast<std::uint8_t>(level);
    }
}

std::string LevelsToText(const InfillPlan& plan) {
    // How often each level follows, as in "120x0 3x2"
    std::string text;
    for (std::size_t i = 0; i < plan.levels.size();) {
        std::size_t end = i;
        while (end < plan.levels.size() && plan.levels[end] == plan.levels[i]) {
            ++end;
        }
        text += (text.empty() ? "" : " ") + std::to_string(end - i) + "x" + std::to_string(plan.levels[i]);
        i = end;
    }
    return text;
}

bool LevelsFromText(InfillPlan& plan, const std::string& text) {
    constexpr std::size_t kMost = 100U * 100U * 100U;
    plan.levels.clear();
    std::size_t places = 1;
    for (const int n : plan.count) {
        if (n < 3 || n > 100) {
            return false;
        }
        places *= static_cast<std::size_t>(n);
    }
    std::size_t i = 0;
    const auto number = [&text, &i]() {
        std::size_t value = 0;
        const std::size_t start = i;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0 && value <= kMost) {
            value = 10 * value + static_cast<std::size_t>(text[i++] - '0');
        }
        return i == start ? kMost + 1 : value;
    };
    while (i < text.size()) {
        const std::size_t times = number();
        if (i >= text.size() || text[i++] != 'x') {
            return false;
        }
        const std::size_t level = number();
        if (times > places - plan.levels.size() || level > plan.densities.size()) {
            return false;
        }
        plan.levels.insert(plan.levels.end(), times, static_cast<std::uint8_t>(level));
        if (i < text.size() && text[i++] != ' ') {
            return false;
        }
    }
    return plan.levels.size() == places;
}

} // namespace spark3d::simulation
