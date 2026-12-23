#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/simulation/flow_results.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// The air around and between the parts of a cooling study, in boxes between planes across X, Y and Z.
/// Boxes are counted with X running fastest.
struct AirField {
    std::array<std::vector<double>, 3> lines; // mm, where the planes are
    std::vector<int> part;                    // For each box: the part of the study that fills it, or -1 for air
    std::vector<double> temperature;          // Celsius, in the middle of each box
    std::vector<kernel::Vec3> velocity;       // m/s

    [[nodiscard]] std::size_t Count(std::size_t axis) const { return lines[axis].empty() ? 0 : lines[axis].size() - 1; }
    [[nodiscard]] std::size_t Cells() const { return Count(0) * Count(1) * Count(2); }
    [[nodiscard]] std::size_t At(std::size_t i, std::size_t j, std::size_t k) const { return i + Count(0) * (j + Count(1) * k); }
    /// The other way round: which box it is along X, Y and Z.
    [[nodiscard]] std::array<std::size_t, 3> PlaceOf(std::size_t cell) const {
        // An empty field has no boxes to ask for, but compilers see a division by zero.
        const std::size_t x = std::max<std::size_t>(Count(0), 1);
        const std::size_t y = std::max<std::size_t>(Count(1), 1);
        return {cell % x, cell / x % y, cell / (x * y)};
    }
};

struct CoolingResult {
    struct Part {
        std::string bodyId;
        std::string name;
        double watts = 0.0;   // Of its own heat
        double hottest = 0.0; // Celsius
        double average = 0.0;
    };
    AirField air;
    std::vector<Part> parts;     // In the order of BodiesOf
    double watts = 0.0;          // Of all heat
    double carriedAway = 0.0;    // W, by the air
    double radiated = 0.0;       // W, to the surroundings
    double fastest = 0.0;        // m/s, of the air
    int iterations = 0;
    bool turbulent = false;
    bool settled = false;
};

enum class AirQuantity { Temperature, Speed };

/// A cut through the air across an axis, at a place in mm. The parts are left out.
[[nodiscard]] ColoredSurface SliceAir(const AirField& air, std::size_t axis, double place, AirQuantity quantity);
/// The same cut through the parts, with their temperature. The air is left out.
[[nodiscard]] ColoredSurface SliceParts(const AirField& air, std::size_t axis, double place);

/// The way of a bit of air, with its temperature and speed at each point.
struct AirLine {
    std::vector<kernel::Vec3> points;
    std::vector<double> temperatures;
    std::vector<double> speeds;
};
/// Lines that begin close to the parts and go both ways.
[[nodiscard]] std::vector<AirLine> AirLines(const AirField& air, int count);

} // namespace spark3d::simulation
