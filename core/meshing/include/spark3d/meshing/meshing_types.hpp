#pragma once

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

struct MeshStats {
    std::size_t nodeCount = 0;
    std::size_t elementCount = 0;
    int elementOrder = 1;
    std::vector<std::string> physicalGroups;
    std::string outputPath;
};

} // namespace spark3d::meshing
