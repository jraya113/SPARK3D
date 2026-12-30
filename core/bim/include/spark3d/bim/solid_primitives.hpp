#pragma once

#include "spark3d/bim/scene_model.hpp"

#include <array>
#include <string>
#include <vector>

namespace spark3d::bim {

/// Pure C++20 parametric 3D solid primitive builders (zero Qt).
/// Enables custom families beyond simple AABBs: extrusions, revolves, and swept paths.
class SolidPrimitiveBuilder {
public:
    /// Extrudes a closed 2D CCW/CW polygon in XY vertically along +Z from `baseZ` to `baseZ + heightM`.
    [[nodiscard]] static RenderMeshNode ExtrudePolygon2D(
        const std::string& globalId,
        const std::string& name,
        const std::vector<std::array<double, 2>>& profileXY,
        double heightM,
        double baseZ = 0.0);

    /// Revolves a 2D (radius, z) profile around the Z axis by `angleDeg` degrees.
    [[nodiscard]] static RenderMeshNode RevolveProfile(
        const std::string& globalId,
        const std::string& name,
        const std::vector<std::array<double, 2>>& profileRZ,
        int segments = 16,
        double angleDeg = 360.0);

    /// Sweeps a circular cross-section of radius `radiusM` along a 3D polyline `path`.
    [[nodiscard]] static RenderMeshNode SweepCircleAlongPath(
        const std::string& globalId,
        const std::string& name,
        const std::vector<Vec3>& path,
        double radiusM,
        int radialSegments = 12);
};

} // namespace spark3d::bim
