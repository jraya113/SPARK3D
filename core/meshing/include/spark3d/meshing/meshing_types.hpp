#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::meshing {

struct NamedFaceGroup {
    std::string name;
    std::vector<int> faceIndices; // 0-based OCCT TopExp face indices
};

enum class MeshExportFormat {
    CalculixInp,   // Quadratic elements (.inp) for CalculiX ccx
    OpenFoamMsh22, // Linear MSH 2.2 ASCII (.msh) for OpenFOAM gmshToFoam
};

struct MeshOptions {
    double minSize = 1.0;
    double maxSize = 5.0;
    int elementOrder = 2; // 2 = quadratic (C3D10 for CalculiX), 1 = linear (OpenFOAM)
    std::string volumeGroupName = "SOLID";
    std::vector<NamedFaceGroup> faceGroups;
    MeshExportFormat format = MeshExportFormat::CalculixInp;
};

/// Smaller elements on some faces than in the rest of the solid.
struct FaceMeshSize {
    std::vector<int> faceIndices; // 0-based OCCT TopExp face indices
    double size = 1.0;
};

struct VolumeMeshOptions {
    double size = 5.0;              // Largest edge length
    double minSize = 0.0;           // Smallest edge length. 0 means a tenth of `size`
    int elementsAroundCircle = 12;  // Curved faces get at least this many. 0 turns it off
    std::vector<FaceMeshSize> faceSizes;
    /// The largest edge length at a place, for elements that grow away from something. Optional.
    std::function<double(const kernel::Vec3&)> sizeAt;
    /// Gets the lines that Gmsh writes, after it is done. Optional.
    std::function<void(const std::string&)> onLog;
};

struct MeshStats {
    std::size_t nodeCount = 0;
    std::size_t elementCount = 0;
    int elementOrder = 1;
    std::vector<std::string> physicalGroups;
    std::string outputPath;
};

} // namespace spark3d::meshing
