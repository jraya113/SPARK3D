#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::io {

/// The programs that turn a part into the paths of a printer. Each has its own way to say in a 3MF
/// file how a part is filled.
enum class Slicer {
    PrusaSlicer,
    OrcaSlicer, // And Bambu Studio, which it comes from
    Cura,
};

/// The infill patterns that all of them have.
enum class SlicerPattern { Grid, Lines, Triangles, Cubic, Gyroid, Honeycomb };

/// A part with the settings that its strength depends on. In mm, as it lies on the print bed.
struct SlicerProject {
    std::string name;
    kernel::Triangles body; // Closed
    double infill = 0.2;    // From 0 to 1
    SlicerPattern pattern = SlicerPattern::Grid;
    double infillAngle = 45.0; // Degrees
    double wall = 0.8;         // mm
    double topAndBottom = 0.8; // mm
    /// A region with other infill. It may reach out of the body. Later ones win over earlier ones.
    struct Region {
        kernel::Triangles space; // Closed
        double infill = 0.2;
    };
    std::vector<Region> regions;
};

/// The surface of a body as triangles that meet at their edges, as slicers need it.
[[nodiscard]] kernel::Triangles SurfaceForPrinting(const kernel::Shape& shape, double tolerance = 0.05);

/// Saves the part and its regions as a 3MF file for one slicer.
[[nodiscard]] kernel::Result<bool> WriteSlicerProject(const SlicerProject& project, Slicer slicer, const std::filesystem::path& path);

} // namespace spark3d::io
