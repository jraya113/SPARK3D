#include "air_solver_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

// The temperature of the air and the parts.
namespace spark3d::simulation::moving_air {

namespace {

constexpr double kTurbulentPrandtl = 0.9;

} // namespace

void Solver::FindFacing() {
    Each(count_, [&](const Place& p, std::size_t cell) {
        if (IsAir(cell)) {
            return;
        }
        const AirSolid& own = problem_.materials[static_cast<std::size_t>(grid_.solid[cell])];
        for (std::size_t a = 0; a < 3 && own.emissivity > 0.0; ++a) {
            for (const bool high : {false, true}) {
                std::size_t i = p[a];
                std::size_t at = cell;
                const auto isLast = [&]() { return high ? i + 1 == count_[a] : i == 0; };
                if (isLast() || !IsAir(high ? cell + step_[a] : cell - step_[a])) {
                    continue;
                }
                Facing f;
                f.axis = a;
                f.cell = cell;
                f.area = Area(a, p);
                f.emissivity = own.emissivity;
                f.half = f.area * own.conductivity[a] / (0.5 * wide_[a][p[a]]);
                f.surface = f.otherSurface = problem_.ambient;
                bool isOpen = false;
                do {
                    if (isLast()) {
                        isOpen = true;
                        break;
                    }
                    i = high ? i + 1 : i - 1;
                    at = high ? at + step_[a] : at - step_[a];
                } while (IsAir(at));
                if (isOpen) {
                    if (SideOf(a, high) == AirSide::Wall) {
                        continue; // Nothing is known about what the closed side sends back.
                    }
                } else {
                    const AirSolid& other = problem_.materials[static_cast<std::size_t>(grid_.solid[at])];
                    if (!(other.emissivity > 0.0)) {
                        continue;
                    }
                    f.other = at;
                    f.emissivity = 1.0 / (1.0 / own.emissivity + 1.0 / other.emissivity - 1.0);
                    f.otherHalf = f.area * other.conductivity[a] / (0.5 * wide_[a][i]);
                }
                facing_.push_back(f);
            }
        }
    });
}

double Solver::Carried(std::size_t a, const Place& p, std::size_t cell, double flow) const {
    // As in Correction, for temperatures: the side lies between p and the next cell along a.
    const std::size_t step = step_[a];
    const bool forward = flow > 0.0;
    const std::size_t from = forward ? cell : cell + step;
    const std::size_t to = forward ? cell + step : cell;
    const std::size_t i = forward ? p[a] : p[a] + 1;
    if (forward ? i == 0 : i + 1 >= count_[a]) {
        return 0.0;
    }
    const std::size_t behind = forward ? from - step : from + step;
    if (!IsAir(behind)) {
        return 0.0;
    }
    const double back = std::abs(middle_[a][i] - middle_[a][forward ? i - 1 : i + 1]);
    const double gap = middle_[a][p[a] + 1] - middle_[a][p[a]];
    const double difference = temperature_[to] - temperature_[from];
    return Limited((temperature_[from] - temperature_[behind]) / back, difference / gap, 0.5 * wide_[a][i], difference);
}

void Solver::SolveTemperature(double relaxation, double reduction, int most) {
    cells_.Clear();
    const double cp = problem_.heatCapacity;
    const auto conductivityOf = [&](std::size_t cell, std::size_t a, bool atWall) {
        if (!IsAir(cell)) {
            return problem_.materials[static_cast<std::size_t>(grid_.solid[cell])].conductivity[a];
        }
        const double eddies = (atWall ? wallViscosity_ : viscosity_)[cell] - problem_.viscosity;
        return problem_.conductivity + cp * eddies / kTurbulentPrandtl;
    };
    EachAtOnce(count_, [&](const Place& p, std::size_t cell) {
        const std::size_t at = cells_.Place(cell);
        const bool isAir = IsAir(cell);
        double sum = 0.0;
        double right = problem_.heat.empty() ? 0.0 : problem_.heat[cell];
        for (std::size_t a = 0; a < 3; ++a) {
            const Sides& s = sides_[a];
            const double area = Area(a, p);
            for (const bool high : {false, true}) {
                const bool isEdge = high ? p[a] + 1 == count_[a] : p[a] == 0;
                const std::size_t index = s.At(p) + (high ? s.step[a] : 0U);
                const double out = isAir ? (high ? 1.0 : -1.0) * problem_.density * cp * s.speed[index] * area : 0.0;
                const double half = 0.5 * wide_[a][p[a]];
                if (isEdge) {
                    if (const auto& wall = problem_.wall[a][high ? 1 : 0]; wall && SideOf(a, high) == AirSide::Wall) {
                        const double c = area * conductivityOf(cell, a, true) / half;
                        sum += c;
                        right += c * *wall;
                    } else if (isAir && out <= 0.0 && SideOf(a, high) != AirSide::Wall) {
                        const double c = area * problem_.conductivity / half - out; // Heat gets out of still air too.
                        sum += c;
                        right += c * problem_.ambient;
                    }
                    continue;
                }
                const std::size_t next = high ? cell + step_[a] : cell - step_[a];
                const bool atWall = isAir != IsAir(next);
                const double nextHalf = 0.5 * wide_[a][high ? p[a] + 1 : p[a] - 1];
                const double c = area / (half / conductivityOf(cell, a, atWall) + nextHalf / conductivityOf(next, a, atWall)) + std::max(-out, 0.0);
                (high ? cells_.high : cells_.low)[a][at] = c;
                sum += c;
                if (out != 0.0) {
                    Place from = p;
                    from[a] -= high ? 0U : 1U;
                    right -= out * Carried(a, from, high ? cell : next, high ? out : -out);
                }
            }
        }
        if (isAir) {
            answer_[cell] = problem_.density * cp * Volume(p) / std::max(sum, 1.0e-300);
            const double slow = sum * (1.0 / relaxation - 1.0);
            sum += slow;
            right += slow * temperature_[cell];
        }
        cells_.middle[at] = sum;
        cells_.right[at] = right;
    });
    // Radiation, as a heat transfer that depends on the temperatures of the last round
    for (auto& f : facing_) {
        const double own = f.surface + kZero;
        const double other = f.otherSurface + kZero;
        const double c = f.area * f.emissivity * constants::kStefanBoltzmann * (own * own + other * other) * (own + other);
        const double whole = 1.0 / (1.0 / f.half + 1.0 / c + (f.other == kNone ? 0.0 : 1.0 / f.otherHalf));
        const double farMiddle = f.other == kNone ? problem_.ambient : temperature_[f.other];
        const std::size_t at = cells_.Place(f.cell);
        cells_.middle[at] += whole;
        cells_.right[at] += whole * farMiddle;
    }
    static_cast<void>(cells_.Solve(temperature_, reduction, most));
    for (auto& f : facing_) {
        const double own = f.surface + kZero;
        const double other = f.otherSurface + kZero;
        const double c = f.area * f.emissivity * constants::kStefanBoltzmann * (own * own + other * other) * (own + other);
        const double farMiddle = f.other == kNone ? problem_.ambient : temperature_[f.other];
        const double flow = (temperature_[f.cell] - farMiddle) / (1.0 / f.half + 1.0 / c + (f.other == kNone ? 0.0 : 1.0 / f.otherHalf));
        f.surface = temperature_[f.cell] - flow / f.half;
        f.otherSurface = f.other == kNone ? problem_.ambient : farMiddle + flow / f.otherHalf;
    }
}

void Solver::SumHeat(AirSolution& out) const {
    const double cp = problem_.heatCapacity;
    for (std::size_t a = 0; a < 3; ++a) {
        const Sides& s = sides_[a];
        Each(s.count, [&](const Place& p, std::size_t index) {
            const bool first = p[a] == 0;
            if (!first && p[a] != count_[a]) {
                return;
            }
            Place place = p;
            place[a] -= first ? 0U : 1U;
            const std::size_t cell = grid_.At(place[0], place[1], place[2]);
            const double area = Area(a, p);
            const double leaves = (first ? -1.0 : 1.0) * problem_.density * s.speed[index] * area;
            if (leaves > 0.0) {
                out.carriedAway += leaves * cp * (temperature_[cell] - problem_.ambient);
            }
            if (const auto& wall = problem_.wall[a][first ? 0 : 1]; wall && SideOf(a, !first) == AirSide::Wall) {
                const double k = IsAir(cell) ? problem_.conductivity + cp * (wallViscosity_[cell] - problem_.viscosity) / kTurbulentPrandtl
                                             : problem_.materials[static_cast<std::size_t>(grid_.solid[cell])].conductivity[a];
                out.throughWalls += k * area / (0.5 * wide_[a][place[a]]) * (temperature_[cell] - *wall);
            }
        });
    }
    for (const auto& f : facing_) {
        if (f.other == kNone) {
            out.radiated += f.half * (temperature_[f.cell] - f.surface);
        }
    }
}

} // namespace spark3d::simulation::moving_air
