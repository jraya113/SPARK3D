#pragma once

#include "air_solver.hpp"
#include "air_system.hpp"
#include "in_parallel.hpp"
#include "spark3d/constants/physical_constants.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <vector>

// Private to core/simulation: air that moves through a case.
namespace spark3d::simulation::moving_air {

using Place = std::array<std::size_t, 3>;

inline constexpr double kZero = constants::kZeroCelsius;
inline constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

class Solver {
public:
    explicit Solver(const AirProblem& problem);
    AirSolution Run();

private:
    AirSolution Finish(AirSolution& out);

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

/// By how much the value at a side differs from the one of the cell that the air comes from: along the slope
/// there, but never beyond its neighbours.
double Limited(double slopeBefore, double slopeAfter, double toSide, double difference);

} // namespace spark3d::simulation::moving_air
