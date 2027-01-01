#pragma once

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace spark3d::simulation {

/// A box divided by planes across X, Y and Z. Every cell is either air or one solid material. Cells are
/// counted with X running fastest.
struct AirGrid {
    std::array<std::vector<double>, 3> lines; // m, where the planes are, from low to high
    std::vector<int> solid;                   // For each cell: -1 for air, else the place in AirProblem::materials

    [[nodiscard]] std::size_t Count(std::size_t axis) const { return lines[axis].size() - 1; }
    [[nodiscard]] std::size_t Cells() const { return Count(0) * Count(1) * Count(2); }
    [[nodiscard]] std::size_t At(std::size_t i, std::size_t j, std::size_t k) const { return i + Count(0) * (j + Count(1) * k); }
};

struct AirSolid {
    std::array<double, 3> conductivity{}; // W/(m K), along X, Y and Z
    double emissivity = 0.0;              // From 0 for a mirror to 1, of its surface
};

/// Air that is moved through one side of a cell at a fixed speed, as by a fan.
struct AirDrive {
    std::size_t axis = 0;
    std::array<std::size_t, 3> cell{}; // The one after the side, so the side lies between it and the one before
    double speed = 0.0;                // m/s, along the axis
};

enum class AirSide { Open,   // The surroundings: air comes in with their temperature and goes out freely
                     Inflow, // Air comes in with the speed of the surroundings
                     Wall }; // Closed. No heat goes through it unless it has a temperature

struct AirProblem {
    AirGrid grid;
    std::vector<AirSolid> materials;
    std::vector<double> heat;                                  // W, for each cell
    std::array<std::array<AirSide, 2>, 3> sides{};             // Of the box, for each axis at its low and its high end
    std::array<std::array<std::optional<double>, 2>, 3> wall{}; // Celsius, of closed sides
    std::array<std::array<kernel::Vec3, 2>, 3> wallSpeed{};    // m/s, of closed sides that slide
    std::vector<AirDrive> drives;
    kernel::Vec3 wind;                                         // m/s, of the surroundings
    kernel::Vec3 gravity{0.0, 0.0, -constants::kRoundedGravity};                     // m/s2
    double ambient = 25.0;                                     // Celsius
    double density = 1.184;                                    // kg/m3, at the temperature of the surroundings
    double viscosity = 1.849e-5;                               // Pa s
    double conductivity = 0.02551;                             // W/(m K)
    double heatCapacity = 1007.0;                              // J/(kg K)
    bool turbulent = false;
    int iterations = 1500;
    std::function<void(int done, int most)> onIteration;
    const std::atomic<bool>* cancel = nullptr;
};

struct AirSolution {
    std::vector<double> temperature;     // Celsius, in the middle of each cell
    std::vector<kernel::Vec3> velocity;  // m/s, the same
    std::vector<double> pressure;        // Pa, compared with the surroundings
    double carriedAway = 0.0;            // W, by the air that leaves the box
    double radiated = 0.0;               // W, to the surroundings
    double throughWalls = 0.0;           // W, through closed sides with a temperature
    int iterations = 0;
    bool settled = false;
};

/// The steady flow of the air and all temperatures, in the air and in the solids, solved together. The air rises
/// where it is warm. An empty solution when it was cancelled.
[[nodiscard]] AirSolution SolveAir(const AirProblem& problem);

} // namespace spark3d::simulation
