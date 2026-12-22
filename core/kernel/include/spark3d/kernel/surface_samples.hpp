#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace spark3d::kernel {

/// How a surface bends at one point, in 1/mm. Outwards, like on a ball, is positive, and inwards,
/// like in a bore, is negative.
struct Bend {
    double most = 0.0;  // Across the direction in which it bends the most
    double least = 0.0; // At a right angle to that
    [[nodiscard]] double Gaussian() const { return most * least; }
    [[nodiscard]] double Mean() const { return 0.5 * (most + least); }
};

/// The faces of a body in triangles. The normals and bends come from the exact surfaces.
struct SurfaceSamples {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<float, 3>> normals; // Outwards
    std::vector<Bend> bends;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};

/// The triangles of curved faces are divided until they are shorter than about 1/100 of the body.
[[nodiscard]] Result<SurfaceSamples> SampleSurface(const Shape& shape);

} // namespace spark3d::kernel
