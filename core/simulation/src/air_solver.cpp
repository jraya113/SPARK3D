#include "air_solver.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include "air_system.hpp"
#include "in_parallel.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

// The method of Patankar and Spalding on staggered cells: pressures and temperatures in the middle of the cells,
// speeds on their sides. The turbulence model is LVEL (Agonafer, Gan-Li and Spalding, 1996), which was made for
// electronics: it takes the eddies from the distance to the nearest wall and the speed.

namespace spark3d::simulation {

namespace {

using Place = std::array<std::size_t, 3>;

constexpr double kZero = constants::kZeroCelsius;
constexpr double kTurbulentPrandtl = 0.9;
constexpr double kSpeedRelaxation = 0.7;
constexpr double kTemperatureRelaxation = 0.9;
constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

/// By how much eddies thicken the air at this distance from a wall, after Spalding's law of the wall. `local` is
/// the Reynolds number of the speed and the distance.
struct Eddies {
    double inside = 1.0; // Of the viscosity in the air
    double atWall = 1.0; // Of the friction at the wall
};
Eddies EddiesAt(double local) {
    constexpr double kKappa = 0.417;
    constexpr double kE = 8.6;
    if (local < 1.0) {
        return {};
    }
    // u+ from u+ y+ = local, by Newton's method
    double u = std::min(std::sqrt(local), 12.0 + 2.0 * std::log(local));
    double y = 0.0;
    double slope = 1.0;
    for (int i = 0; i < 40; ++i) {
        const double k = kKappa * u;
        const double e = std::exp(k);
        y = u + (e - 1.0 - k - k * k / 2.0 - k * k * k / 6.0 - k * k * k * k / 24.0) / kE;
        slope = 1.0 + kKappa / kE * (e - 1.0 - k - k * k / 2.0 - k * k * k / 6.0);
        const double step = (u * y - local) / (y + u * slope);
        u = std::max(0.5 * u, u - step);
        if (std::abs(step) < 1.0e-6 * u) {
            break;
        }
    }
    return {slope, std::max(1.0, y / u)};
}

class Solver {
public:
    explicit Solver(const AirProblem& problem);
    AirSolution Run();

private:
    enum class State : unsigned char { Still, // A wall is there
                                       Free,
                                       Fixed };
    /// The sides of the cells across one axis, with the speed through them.
    struct Sides {
        Place count{};
        Place step{};
        std::vector<State> state;
        std::vector<double> speed;
        std::vector<double> give; // By how much the speed answers to a difference in pressure
        [[nodiscard]] std::size_t At(const Place& p) const { return p[0] + count[0] * (p[1] + count[1] * p[2]); }
    };

    template <typename Use>
    static void Each(const Place& count, const Use& use) {
        Place at{};
        std::size_t index = 0;
        for (at[2] = 0; at[2] < count[2]; ++at[2]) {
            for (at[1] = 0; at[1] < count[1]; ++at[1]) {
                for (at[0] = 0; at[0] < count[0]; ++at[0]) {
                    use(at, index++);
                }
            }
        }
    }
    /// The same in several threads. `use` may only write what belongs to its place.
    template <typename Use>
    static void EachAtOnce(const Place& count, const Use& use) {
        ForAll<1>(count[2], [&](std::size_t k) {
            Place at{0, 0, k};
            std::size_t index = k * count[0] * count[1];
            for (at[1] = 0; at[1] < count[1]; ++at[1]) {
                for (at[0] = 0; at[0] < count[0]; ++at[0]) {
                    use(at, index++);
                }
            }
        });
    }
    [[nodiscard]] bool IsAir(std::size_t cell) const { return grid_.solid[cell] < 0; }
    [[nodiscard]] AirSide SideOf(std::size_t axis, bool high) const { return problem_.sides[axis][high ? 1 : 0]; }
    [[nodiscard]] double Area(std::size_t axis, const Place& p) const { return wide_[(axis + 1) % 3][p[(axis + 1) % 3]] * wide_[(axis + 2) % 3][p[(axis + 2) % 3]]; }
    [[nodiscard]] double Volume(const Place& p) const { return wide_[0][p[0]] * wide_[1][p[1]] * wide_[2][p[2]]; }

    void FindWallDistance();
    void UpdateEddies();
    void SolveSpeed(std::size_t axis);
    double SolvePressure();
    void SolveTemperature(double relaxation, double reduction, int most);
    void FindFacing();
    void SumHeat(AirSolution& out) const;
    [[nodiscard]] double Correction(const Sides& s, std::size_t axis, std::size_t across, const Place& p, std::size_t index, double flow) const;
    [[nodiscard]] double Carried(std::size_t axis, const Place& p, std::size_t cell, double flow) const;

    const AirProblem& problem_;
    const AirGrid& grid_;
    Place count_{};
    Place step_{};
    std::array<std::vector<double>, 3> wide_;   // Of the cells
    std::array<std::vector<double>, 3> middle_; // Of the cells
    std::array<Sides, 3> sides_;
    std::vector<double> pressure_;
    std::vector<double> temperature_;
    std::vector<double> answer_;        // s, that the air in a cell takes to follow its neighbours in temperature
    std::vector<double> viscosity_;     // With eddies
    std::vector<double> wallViscosity_; // The same for the friction at walls beside the cell
    std::vector<double> distance_;      // m, to the nearest wall
    std::vector<double> damping_;       // Of the eddies, away from the walls
    /// What a side of a solid cell sees straight ahead: another solid cell, or kNone for the surroundings.
    struct Facing {
        std::size_t axis = 0;
        std::size_t cell = 0;
        std::size_t other = kNone;
        double area = 0.0;
        double emissivity = 0.0;
        double half = 0.0; // W/K, from the middle of the cell to its surface
        double surface = 0.0; // Celsius
        double otherSurface = 0.0;
        double otherHalf = 0.0;
    };
    std::vector<Facing> facing_;
    AirSystem cells_;
    double scale_ = 1.0; // kg/s, of the flow
    bool hasHeat_ = false;
};

Solver::Solver(const AirProblem& problem)
    : problem_(problem), grid_(problem.grid), count_{grid_.Count(0), grid_.Count(1), grid_.Count(2)}, step_{1, count_[0], count_[0] * count_[1]}, cells_(count_) {
    for (std::size_t a = 0; a < 3; ++a) {
        for (std::size_t i = 0; i < count_[a]; ++i) {
            wide_[a].push_back(grid_.lines[a][i + 1] - grid_.lines[a][i]);
            middle_[a].push_back(0.5 * (grid_.lines[a][i + 1] + grid_.lines[a][i]));
        }
    }
    const std::size_t all = grid_.Cells();
    pressure_.assign(all, 0.0);
    temperature_.assign(all, problem.ambient);
    answer_.assign(all, 0.0);
    viscosity_.assign(all, problem.viscosity);
    wallViscosity_ = viscosity_;
    const auto wind = Values(problem.wind);
    for (std::size_t a = 0; a < 3; ++a) {
        Sides& s = sides_[a];
        s.count = count_;
        ++s.count[a];
        s.step = {1, s.count[0], s.count[0] * s.count[1]};
        const std::size_t size = s.count[0] * s.count[1] * s.count[2];
        s.state.assign(size, State::Still);
        s.speed.assign(size, 0.0);
        s.give.assign(size, 0.0);
        Each(s.count, [&](const Place& p, std::size_t index) {
            const bool first = p[a] == 0;
            const bool last = p[a] == count_[a];
            Place after = p;
            const std::size_t before = first ? kNone : grid_.At(p[0], p[1], p[2]) - step_[a];
            if (last) {
                --after[a];
            }
            const std::size_t cell = last ? before : grid_.At(after[0], after[1], after[2]);
            if (!IsAir(cell) || (!first && !last && !IsAir(before))) {
                return;
            }
            if (first || last) {
                const AirSide side = SideOf(a, last);
                s.state[index] = side == AirSide::Open ? State::Free : side == AirSide::Inflow ? State::Fixed : State::Still;
                s.speed[index] = side == AirSide::Wall ? 0.0 : wind[a];
            } else {
                s.state[index] = State::Free;
                s.speed[index] = wind[a];
            }
        });
    }
    double strongest = 0.0;
    for (const auto& drive : problem.drives) {
        Sides& s = sides_[drive.axis];
        const std::size_t index = s.At(drive.cell);
        if (s.state[index] != State::Still) {
            s.state[index] = State::Fixed;
            s.speed[index] = drive.speed;
            Place p = drive.cell;
            strongest += problem.density * std::abs(drive.speed) * Area(drive.axis, p);
        }
    }
    scale_ = std::max(strongest, 0.0);
    double heat = 0.0;
    for (const double h : problem.heat) {
        heat += std::abs(h);
    }
    hasHeat_ = heat > 0.0;
    for (const auto& axis : problem.wall) {
        for (const auto& side : axis) {
            hasHeat_ = hasHeat_ || side.has_value();
        }
    }
    FindFacing();
    if (problem.turbulent) {
        FindWallDistance();
    }
}

void Solver::FindWallDistance() {
    // Spalding's way: the gradient of a field that has the source 1 everywhere and is 0 at walls tells the distance.
    std::vector<double> field(grid_.Cells(), 0.0);
    cells_.Clear();
    Each(count_, [&](const Place& p, std::size_t cell) {
        if (!IsAir(cell)) {
            return;
        }
        const std::size_t at = cells_.Place(cell);
        double sum = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            const double area = Area(a, p);
            for (const bool high : {false, true}) {
                const bool isEdge = high ? p[a] + 1 == count_[a] : p[a] == 0;
                const std::size_t next = high ? cell + step_[a] : cell - step_[a];
                if (isEdge ? SideOf(a, high) == AirSide::Wall : !IsAir(next)) {
                    sum += area / (0.5 * wide_[a][p[a]]);
                } else if (!isEdge) {
                    const double c = area / (0.5 * (wide_[a][p[a]] + wide_[a][high ? p[a] + 1 : p[a] - 1]));
                    (high ? cells_.high : cells_.low)[a][at] = c;
                    sum += c;
                }
            }
        }
        cells_.middle[at] = sum * (1.0 + 1.0e-9) + 1.0e-12;
        cells_.right[at] = Volume(p);
    });
    static_cast<void>(cells_.SolveSymmetric(field, 1.0e-6, 2000));
    distance_.assign(grid_.Cells(), 0.0);
    damping_.assign(grid_.Cells(), 1.0);
    Each(count_, [&](const Place& p, std::size_t cell) {
        if (!IsAir(cell)) {
            return;
        }
        double square = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            std::array<double, 2> value{field[cell], field[cell]};
            std::array<double, 2> away{0.0, 0.0};
            for (const bool high : {false, true}) {
                const bool isEdge = high ? p[a] + 1 == count_[a] : p[a] == 0;
                const std::size_t next = high ? cell + step_[a] : cell - step_[a];
                const std::size_t i = high ? 1 : 0;
                if (isEdge ? SideOf(a, high) == AirSide::Wall : !IsAir(next)) {
                    value[i] = 0.0;
                    away[i] = 0.5 * wide_[a][p[a]];
                } else if (!isEdge) {
                    value[i] = field[next];
                    away[i] = 0.5 * (wide_[a][p[a]] + wide_[a][high ? p[a] + 1 : p[a] - 1]);
                }
            }
            if (away[0] + away[1] > 0.0) {
                const double slope = (value[1] - value[0]) / (away[0] + away[1]);
                square += slope * slope;
            }
        }
        const double half = std::sqrt(square + 2.0 * std::max(0.0, field[cell])); // Of the gap between the walls
        distance_[cell] = half - std::sqrt(square);
        // The law of the wall alone has too large eddies in the middle of the gap. This is Reichardt's course of
        // them, compared with a steady rise from the wall.
        const double inner = half > 0.0 ? std::clamp(std::sqrt(square) / half, 0.0, 1.0) : 1.0;
        damping_[cell] = (1.0 + inner) * (1.0 + 2.0 * inner * inner) / 6.0;
    });
}

void Solver::UpdateEddies() {
    EachAtOnce(count_, [&](const Place& p, std::size_t cell) {
        if (!IsAir(cell)) {
            return;
        }
        double square = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            const Sides& s = sides_[a];
            const std::size_t index = s.At(p);
            const double speed = 0.5 * (s.speed[index] + s.speed[index + s.step[a]]);
            square += speed * speed;
        }
        const Eddies eddies = EddiesAt(problem_.density * std::sqrt(square) * distance_[cell] / problem_.viscosity);
        // Slowly, because the speeds depend on it
        viscosity_[cell] += 0.3 * (problem_.viscosity * (1.0 + (eddies.inside - 1.0) * damping_[cell]) - viscosity_[cell]);
        wallViscosity_[cell] += 0.3 * (problem_.viscosity * eddies.atWall - wallViscosity_[cell]);
    });
}

/// By how much the value at a side differs from the one of the cell that the air comes from: along the slope
/// there, but never beyond its neighbours.
double Limited(double slopeBefore, double slopeAfter, double toSide, double difference) {
    if (!(slopeBefore * slopeAfter > 0.0)) {
        return 0.0;
    }
    const double change = 2.0 * slopeBefore * slopeAfter / (slopeBefore + slopeAfter) * toSide;
    return std::abs(change) > std::abs(difference) ? difference : change;
}

double Solver::Correction(const Sides& s, std::size_t axis, std::size_t across, const Place& p, std::size_t index, double flow) const {
    // The side lies between p and the next one along `across`.
    const auto position = [&](std::size_t i) { return across == axis ? grid_.lines[axis][i] : middle_[across][i]; };
    const std::size_t i = p[across];
    const std::size_t step = s.step[across];
    const bool forward = flow > 0.0;
    const std::size_t from = forward ? index : index + step;
    const std::size_t to = forward ? index + step : index;
    const std::size_t fromAt = forward ? i : i + 1;
    const double gap = position(i + 1) - position(i);
    const double side = across == axis ? 0.5 * (position(i) + position(i + 1)) : grid_.lines[across][i + 1];
    const double toSide = std::abs(side - position(fromAt));
    if (forward ? fromAt == 0 : fromAt + 1 >= s.count[across]) {
        return 0.0;
    }
    const std::size_t behind = forward ? from - step : from + step;
    double back = std::abs(position(fromAt) - position(forward ? fromAt - 1 : fromAt + 1));
    if (across != axis && s.state[behind] == State::Still) {
        back = 0.5 * wide_[across][fromAt]; // The wall is closer than the middle of the cell inside it.
    }
    const double difference = s.speed[to] - s.speed[from];
    return Limited((s.speed[from] - s.speed[behind]) / back, difference / gap, toSide, difference);
}

void Solver::SolveSpeed(std::size_t d) {
    Sides& s = sides_[d];
    AirSystem system(s.count);
    const auto wind = Values(problem_.wind);
    const auto gravity = Values(problem_.gravity);
    const double rho = problem_.density;
    EachAtOnce(s.count, [&](const Place& p, std::size_t index) {
        const std::size_t at = system.Place(index);
        system.right[at] = s.speed[index];
        s.give[index] = 0.0;
        if (s.state[index] != State::Free) {
            return;
        }
        const bool hasBefore = p[d] > 0;
        const bool hasAfter = p[d] < count_[d];
        Place after = p;
        Place before = p;
        before[d] -= hasBefore ? 1U : 0U;
        const std::size_t cellBefore = hasBefore ? grid_.At(before[0], before[1], before[2]) : kNone;
        const std::size_t cellAfter = hasAfter ? grid_.At(after[0], after[1], after[2]) : kNone;
        const double area = Area(d, p);
        const double wideBefore = hasBefore ? wide_[d][before[d]] : 0.0;
        const double wideAfter = hasAfter ? wide_[d][after[d]] : 0.0;
        double middle = 0.0;    // From neighbours that are solved for
        double fixed = 0.0;     // From walls and the surroundings
        double right = 0.0;
        if (hasAfter) {
            const double flow = rho * 0.5 * (s.speed[index] + s.speed[index + s.step[d]]) * area;
            const double c = viscosity_[cellAfter] * area / wideAfter + std::max(-flow, 0.0);
            system.high[d][at] = c;
            middle += c;
            right -= flow * Correction(s, d, d, p, index, flow);
        }
        if (hasBefore) {
            const double flow = rho * 0.5 * (s.speed[index] + s.speed[index - s.step[d]]) * area;
            const double c = viscosity_[cellBefore] * area / wideBefore + std::max(flow, 0.0);
            system.low[d][at] = c;
            middle += c;
            right += flow * Correction(s, d, d, before, index - s.step[d], flow);
        }
        if (!hasBefore || !hasAfter) {
            // Air from the surroundings has to be brought to its speed, which takes pressure.
            const double inwards = hasAfter ? s.speed[index] : -s.speed[index];
            const double calm = hasAfter ? wind[d] : -wind[d];
            if (inwards > 0.0) {
                fixed += 0.5 * rho * inwards * area;
                right += 0.5 * rho * std::max(calm, 0.0) * wind[d] * area;
            }
        }
        for (std::size_t e = 0; e < 3; ++e) {
            if (e == d) {
                continue;
            }
            const Sides& other = sides_[e];
            const double deep = wide_[3 - d - e][p[3 - d - e]];
            for (const bool high : {false, true}) {
                const bool isEdge = high ? p[e] + 1 == count_[e] : p[e] == 0;
                double flow = 0.0; // Out of this volume
                double conductance = 0.0;
                for (const bool isAfter : {false, true}) {
                    const std::size_t cell = isAfter ? cellAfter : cellBefore;
                    if (cell == kNone) {
                        continue;
                    }
                    const Place& place = isAfter ? after : before;
                    const double part = 0.5 * (isAfter ? wideAfter : wideBefore) * deep;
                    const double half = 0.5 * wide_[e][p[e]];
                    Place side = place;
                    side[e] += high ? 1U : 0U;
                    const double speed = other.speed[other.At(side)];
                    const double out = rho * (high ? speed : -speed) * part;
                    if (isEdge) {
                        if (SideOf(e, high) == AirSide::Wall) {
                            const double c = wallViscosity_[cell] * part / half;
                            fixed += c;
                            right += c * Values(problem_.wallSpeed[e][high ? 1 : 0])[d];
                        } else if (out < 0.0) {
                            fixed -= out;
                            right -= out * wind[d];
                        }
                        continue;
                    }
                    const std::size_t next = high ? cell + step_[e] : cell - step_[e];
                    if (!IsAir(next)) {
                        fixed += wallViscosity_[cell] * part / half;
                        continue;
                    }
                    const double nextHalf = 0.5 * wide_[e][high ? p[e] + 1 : p[e] - 1];
                    conductance += part / (half / viscosity_[cell] + nextHalf / viscosity_[next]);
                    flow += out;
                }
                if (!isEdge) {
                    const double c = conductance + std::max(-flow, 0.0);
                    (high ? system.high : system.low)[e][at] = c;
                    middle += c;
                    if (flow != 0.0) {
                        Place from = p;
                        from[e] -= high ? 0U : 1U;
                        const std::size_t start = high ? index : index - s.step[e];
                        right -= flow * Correction(s, d, e, from, start, high ? flow : -flow);
                    }
                }
            }
        }
        const double pressureBefore = hasBefore ? pressure_[cellBefore] : 0.0;
        const double pressureAfter = hasAfter ? pressure_[cellAfter] : 0.0;
        right += area * (pressureBefore - pressureAfter);
        if (gravity[d] != 0.0) {
            const double warm = (wideBefore * (hasBefore ? temperature_[cellBefore] : 0.0) + wideAfter * (hasAfter ? temperature_[cellAfter] : 0.0)) / (wideBefore + wideAfter);
            const double lighter = (problem_.ambient + kZero) / (warm + kZero) - 1.0;
            right += rho * lighter * gravity[d] * area * 0.5 * (wideBefore + wideAfter);
        }
        double all = std::max(middle + fixed, 1.0e-300) / kSpeedRelaxation;
        if (gravity[d] != 0.0 && hasBefore && hasAfter) {
            // Air that moves up between warm air above and cool air below comes back. Without this the
            // temperatures and the speeds would chase each other and swing.
            const double rise = -gravity[d] * (temperature_[cellAfter] - temperature_[cellBefore]);
            const double time = 0.5 * (answer_[cellBefore] + answer_[cellAfter]);
            all += std::max(0.0, rise) / (problem_.ambient + kZero) * rho * area * time;
        }
        system.middle[at] = all;
        system.right[at] = right + (all - middle - fixed) * s.speed[index];
        s.give[index] = area / (all - middle);
    });
    system.Sweep(s.speed, 2);
}

double Solver::SolvePressure() {
    cells_.Clear();
    const double rho = problem_.density;
    double missing = 0.0;
    double through = 0.0;
    Each(count_, [&](const Place& p, std::size_t cell) {
        if (!IsAir(cell)) {
            return;
        }
        const std::size_t at = cells_.Place(cell);
        double sum = 0.0;
        double out = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            const Sides& s = sides_[a];
            const double area = rho * Area(a, p);
            const std::size_t index = s.At(p);
            const double before = area * s.give[index];
            const double after = area * s.give[index + s.step[a]];
            cells_.low[a][at] = p[a] > 0 ? before : 0.0;
            cells_.high[a][at] = p[a] + 1 < count_[a] ? after : 0.0;
            sum += before + after;
            const double in = area * s.speed[index];
            const double leaves = area * s.speed[index + s.step[a]];
            out += leaves - in;
            through += 0.5 * (std::abs(in) + std::abs(leaves));
        }
        cells_.middle[at] = sum * (1.0 + 1.0e-10) + 1.0e-30;
        cells_.right[at] = -out;
        missing += std::abs(out);
    });
    std::vector<double> change(grid_.Cells(), 0.0);
    static_cast<void>(cells_.SolveSymmetric(change, 0.02, 200));
    for (std::size_t a = 0; a < 3; ++a) {
        Sides& s = sides_[a];
        Each(s.count, [&](const Place& p, std::size_t index) {
            if (s.state[index] != State::Free) {
                return;
            }
            const std::size_t cell = grid_.At(p[0], p[1], p[2]);
            const double before = p[a] > 0 ? change[cell - step_[a]] : 0.0;
            const double after = p[a] < count_[a] ? change[cell] : 0.0;
            s.speed[index] += s.give[index] * (before - after);
        });
    }
    for (std::size_t cell = 0; cell < change.size(); ++cell) {
        if (IsAir(cell)) {
            pressure_[cell] += change[cell];
        }
    }
    return through > 0.0 ? missing / through : 0.0;
}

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

AirSolution Solver::Run() {
    constexpr int kLook = 20;
    AirSolution out;
    const auto cancelled = [this]() { return problem_.cancel && problem_.cancel->load(); };
    double made = 0.0;
    for (const double h : problem_.heat) {
        made += h;
    }
    std::vector<double> before = temperature_;
    std::array<std::vector<double>, 3> speedBefore;
    for (std::size_t a = 0; a < 3; ++a) {
        speedBefore[a] = sides_[a].speed;
    }
    int calm = 0;
    struct Look {
        double hottest = 0.0; // Celsius, of the solids
        double gone = 0.0;    // W
    };
    constexpr std::size_t kLooks = 6; // Make one average
    std::vector<Look> looks;
    if (hasHeat_) {
        SolveTemperature(1.0, 1.0e-3, 200); // Something to rise by
    }
    for (int i = 1; i <= problem_.iterations; ++i) {
        if (cancelled()) {
            return {};
        }
        if (problem_.turbulent) {
            UpdateEddies();
        }
        for (std::size_t a = 0; a < 3; ++a) {
            SolveSpeed(a);
        }
        const double missing = SolvePressure();
        if (hasHeat_) {
            SolveTemperature(kTemperatureRelaxation, 0.02, 50);
        }
        out.iterations = i;
        if (problem_.onIteration) {
            problem_.onIteration(i, problem_.iterations);
        }
        if (i % kLook != 0) {
            continue;
        }
        double change = 0.0;
        double all = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            for (std::size_t k = 0; k < speedBefore[a].size(); ++k) {
                const double now = sides_[a].speed[k];
                change += (now - speedBefore[a][k]) * (now - speedBefore[a][k]);
                all += now * now;
            }
            speedBefore[a] = sides_[a].speed;
        }
        const auto [lowest, highest] = std::minmax_element(temperature_.begin(), temperature_.end());
        const double span = std::max(1.0e-9, *highest - *lowest);
        double warmer = 0.0;
        for (std::size_t k = 0; k < before.size(); ++k) {
            warmer = std::max(warmer, std::abs(temperature_[k] - before[k]));
        }
        before = temperature_;
        AirSolution sums;
        SumHeat(sums);
        const double gone = sums.carriedAway + sums.radiated + sums.throughWalls;
        const bool isBalanced = !hasHeat_ || std::abs(gone - made) < 0.01 * std::max({std::abs(made), std::abs(sums.carriedAway), std::abs(sums.throughWalls), 1.0e-12}) || made == 0.0;
        const bool isCalm = std::sqrt(change / std::max(all, 1.0e-30)) < 2.0e-3 && (!hasHeat_ || warmer < 2.0e-3 * span) && missing < 1.0e-3;
        calm = isBalanced && isCalm ? calm + 1 : 0;
        // Behind the parts the air may swing for ever, while the parts hardly notice.
        double hottest = lowest == temperature_.end() ? 0.0 : *lowest;
        for (std::size_t k = 0; k < temperature_.size(); ++k) {
            hottest = IsAir(k) ? hottest : std::max(hottest, temperature_[k]);
        }
        looks.push_back({hottest, gone});
        const bool swingsEvenly = made != 0.0 && missing < 1.0e-2 && [&]() {
            if (looks.size() < 2 * kLooks) {
                return false;
            }
            std::array<Look, 2> average{};
            double low = hottest;
            double high = hottest;
            for (std::size_t n = 0; n < 2 * kLooks; ++n) {
                const Look& look = looks[looks.size() - 1 - n];
                average.at(n / kLooks).hottest += look.hottest / kLooks;
                average.at(n / kLooks).gone += look.gone / kLooks;
                low = std::min(low, look.hottest);
                high = std::max(high, look.hottest);
            }
            return std::abs(average[0].hottest - average[1].hottest) < 0.01 * span && high - low < 0.03 * span && std::abs(average[0].gone - made) < 0.03 * std::abs(made);
        }();
        if (calm >= 2 || swingsEvenly) {
            out.settled = true;
            break;
        }
    }
    if (hasHeat_) {
        for (int i = 0; i < 10; ++i) {
            SolveTemperature(1.0, 1.0e-4, 300);
        }
    }
    SumHeat(out);
    out.temperature = temperature_;
    out.pressure = pressure_;
    out.velocity.resize(grid_.Cells());
    Each(count_, [&](const Place& p, std::size_t cell) {
        std::array<double, 3> v{};
        for (std::size_t a = 0; a < 3; ++a) {
            const Sides& s = sides_[a];
            const std::size_t index = s.At(p);
            v[a] = IsAir(cell) ? 0.5 * (s.speed[index] + s.speed[index + s.step[a]]) : 0.0;
        }
        out.velocity[cell] = {v[0], v[1], v[2]};
    });
    return out;
}

} // namespace

AirSolution SolveAir(const AirProblem& problem) {
    if (problem.grid.Cells() == 0 || problem.grid.solid.size() != problem.grid.Cells()) {
        return {};
    }
    return Solver(problem).Run();
}

} // namespace spark3d::simulation
