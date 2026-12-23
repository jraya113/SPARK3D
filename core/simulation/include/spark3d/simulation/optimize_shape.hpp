#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// Shapes that carry the loads of a stress study with less material. The material that does the
/// least for the stiffness goes first. Faces with supports and loads stay.

struct ShapeOptions {
    std::vector<double> shares{0.6, 0.45, 0.3}; // Of the material that stays, one for each shape
    std::vector<std::string> keptFaces;         // More faces that stay as they are, by FaceKey
    double thinnest = 0.0;                      // mm, about what ribs have at least. 0 follows from the detail
    int cells = 40000;                          // Cubes in the body. More of them show finer ribs and take longer
    std::array<bool, 3> mirrored{};             // The same on both sides of the middle of the body along X, Y or Z
    int through = -1; // 0 to 2 only cuts straight through along X, Y or Z, as a saw does. -1 cuts from everywhere
    std::function<void(std::size_t shape, double done)> onProgress; // Called from the thread of the run. `done` goes to 1
};

struct LighterShape {
    double share = 0.0;     // That was asked for
    kernel::Triangles surface;
    double massKg = 0.0;
    double stiffness = 0.0; // Compared with the whole body, which has 1
    bool hollow = false;    // Has closed spaces inside, which only a 3D printer can make
    double safety = 0.0;    // Without the most loaded 0.5 % of the material. 0 when the strength is not known
};

struct LighterShapes {
    std::vector<LighterShape> shapes; // In the order of the shares
    double massBefore = 0.0;          // kg
    double safetyBefore = 0.0;
    double cell = 0.0;                // mm, of a cube
    std::vector<std::string> warnings;
};

/// Takes a minute or a few. Fails with a reason for the user, or with an empty one when it was cancelled.
/// The safety is an estimate, so the shape that is used should get a study of its own.
[[nodiscard]] kernel::Result<LighterShapes> OptimizeShape(const RunRequest& request, const ShapeOptions& options);

} // namespace spark3d::simulation
