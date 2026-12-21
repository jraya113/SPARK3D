#include "spark3d/meshing/gmsh_mesher.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Shape.hxx>

#include <gmsh.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace spark3d::meshing {

namespace {

TopoDS_Shape ToOcct(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

double DistSq(const kernel::Vec3& a, const kernel::Vec3& b) {
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    const double dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

class GmshSessionGuard {
public:
    GmshSessionGuard() {
        gmsh::initialize();
        gmsh::option::setNumber("General.Terminal", 0);
    }
    ~GmshSessionGuard() {
        try {
            gmsh::finalize();
        } catch (...) {
        }
    }
    GmshSessionGuard(const GmshSessionGuard&) = delete;
    GmshSessionGuard& operator=(const GmshSessionGuard&) = delete;
};

} // namespace

bool GmshMesher::IsAvailable() {
    try {
        GmshSessionGuard guard;
        return true;
    } catch (...) {
        return false;
    }
}

kernel::Result<MeshStats> GmshMesher::MeshShapeToFile(
    const kernel::Shape& shape,
    const std::filesystem::path& outputPath,
    const MeshOptions& options) {
    if (shape.IsNull()) {
        return kernel::Result<MeshStats>::Failure("MeshShapeToFile: input shape is null");
    }
    TopoDS_Shape occt = ToOcct(shape);
    if (occt.IsNull()) {
        return kernel::Result<MeshStats>::Failure("MeshShapeToFile: failed to materialize OCCT shape");
    }
    if (!outputPath.parent_path().empty()) {
        std::filesystem::create_directories(outputPath.parent_path());
    }

    try {
        GmshSessionGuard guard;
        gmsh::model::add("spark3d_mesh");

        // Import OCCT shape directly in memory via native pointer (zero temp STEP files).
        gmsh::vectorpair outDimTags;
        gmsh::model::occ::importShapesNativePointer(&occt, outDimTags, false);
        gmsh::model::occ::synchronize();

        MeshStats stats;

        // Assign 3D Volume Physical Group
        gmsh::vectorpair volumes;
        gmsh::model::getEntities(volumes, 3);
        if (!volumes.empty()) {
            std::vector<int> volTags;
            volTags.reserve(volumes.size());
            for (const auto& [dim, tag] : volumes) {
                volTags.push_back(tag);
            }
            const int pgVol = gmsh::model::addPhysicalGroup(3, volTags, -1, options.volumeGroupName);
            (void)pgVol;
            stats.physicalGroups.push_back(options.volumeGroupName);
        }

        // Match named CAD faces to Gmsh 2D surface entities via centroid proximity.
        if (!options.faceGroups.empty()) {
            const auto faceInfos = kernel::KernelAdapter::EnumerateFaces(shape);
            gmsh::vectorpair surfaces;
            gmsh::model::getEntities(surfaces, 2);

            std::vector<std::pair<int, kernel::Vec3>> gmshFaceCenters;
            for (const auto& [dim, tag] : surfaces) {
                double cx = 0.0, cy = 0.0, cz = 0.0;
                gmsh::model::occ::getCenterOfMass(2, tag, cx, cy, cz);
                gmshFaceCenters.push_back({tag, {cx, cy, cz}});
            }

            for (const auto& group : options.faceGroups) {
                std::vector<int> matchedTags;
                for (int faceIdx : group.faceIndices) {
                    if (faceIdx < 0 || static_cast<std::size_t>(faceIdx) >= faceInfos.size()) {
                        continue;
                    }
                    const auto& target = faceInfos[static_cast<std::size_t>(faceIdx)].centroid;
                    int bestTag = -1;
                    double bestDist = std::numeric_limits<double>::max();
                    for (const auto& [tag, center] : gmshFaceCenters) {
                        const double d = DistSq(target, center);
                        if (d < bestDist) {
                            bestDist = d;
                            bestTag = tag;
                        }
                    }
                    if (bestTag >= 0 &&
                        std::find(matchedTags.begin(), matchedTags.end(), bestTag) == matchedTags.end()) {
                        matchedTags.push_back(bestTag);
                    }
                }
                if (!matchedTags.empty()) {
                    gmsh::model::addPhysicalGroup(2, matchedTags, -1, group.name);
                    stats.physicalGroups.push_back(group.name);
                }
            }
        }

        // Configure mesh sizing and element order
        gmsh::option::setNumber("Mesh.CharacteristicLengthMin", options.minSize);
        gmsh::option::setNumber("Mesh.CharacteristicLengthMax", options.maxSize);

        if (options.format == MeshExportFormat::OpenFoamMsh22) {
            gmsh::option::setNumber("Mesh.ElementOrder", 1);
            gmsh::option::setNumber("Mesh.MshFileVersion", 2.2);
            gmsh::option::setNumber("Mesh.Binary", 0);
            stats.elementOrder = 1;
        } else {
            const int order = std::max(1, std::min(2, options.elementOrder));
            gmsh::option::setNumber("Mesh.ElementOrder", order);
            gmsh::option::setNumber("Mesh.SaveAll", 0);
            stats.elementOrder = order;
        }

        gmsh::model::mesh::generate(3);

        // Count nodes and 3D elements
        std::vector<std::size_t> nodeTags;
        std::vector<double> coords;
        std::vector<double> parametric;
        gmsh::model::mesh::getNodes(nodeTags, coords, parametric);
        stats.nodeCount = nodeTags.size();

        std::vector<int> elemTypes;
        std::vector<std::vector<std::size_t>> elemTags;
        std::vector<std::vector<std::size_t>> elemNodes;
        gmsh::model::mesh::getElements(elemTypes, elemTags, elemNodes, 3);
        for (const auto& t : elemTags) {
            stats.elementCount += t.size();
        }

        gmsh::write(outputPath.string());
        stats.outputPath = outputPath.string();
        return kernel::Result<MeshStats>::Success(std::move(stats));
    } catch (const std::exception& ex) {
        return kernel::Result<MeshStats>::Failure(
            std::string("GmshMesher::MeshShapeToFile failed: ") + ex.what());
    }
}

kernel::Result<MeshStats> GmshMesher::WriteStructuredHexMeshInp(
    double lengthX,
    double widthY,
    double heightZ,
    int nx,
    int ny,
    int nz,
    const std::filesystem::path& outputPath) {
    if (lengthX <= 0.0 || widthY <= 0.0 || heightZ <= 0.0 || nx < 1 || ny < 1 || nz < 1) {
        return kernel::Result<MeshStats>::Failure("WriteStructuredHexMeshInp: invalid dimensions or counts");
    }
    if (!outputPath.parent_path().empty()) {
        std::filesystem::create_directories(outputPath.parent_path());
    }
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return kernel::Result<MeshStats>::Failure("WriteStructuredHexMeshInp: failed to open file");
    }

    auto nodeId = [&](int i, int j, int k) -> int {
        return 1 + k * (nx + 1) * (ny + 1) + j * (nx + 1) + i;
    };

    ofs << "*HEADING\nSPARK3D Cantilever Beam Structured C3D8R Mesh\n";
    ofs << "*NODE, NSET=NALL\n";
    ofs << std::fixed << std::setprecision(6);
    std::vector<int> fixedNodes;
    std::vector<int> tipNodes;
    for (int k = 0; k <= nz; ++k) {
        for (int j = 0; j <= ny; ++j) {
            for (int i = 0; i <= nx; ++i) {
                const int id = nodeId(i, j, k);
                const double x = lengthX * (static_cast<double>(i) / nx);
                const double y = widthY * (static_cast<double>(j) / ny);
                const double z = heightZ * (static_cast<double>(k) / nz);
                ofs << id << ", " << x << ", " << y << ", " << z << '\n';
                if (i == 0) fixedNodes.push_back(id);
                if (i == nx) tipNodes.push_back(id);
            }
        }
    }

    ofs << "*ELEMENT, TYPE=C3D8, ELSET=SOLID\n";
    int eid = 1;
    for (int k = 0; k < nz; ++k) {
        for (int j = 0; j < ny; ++j) {
            for (int i = 0; i < nx; ++i) {
                const int n1 = nodeId(i, j, k);
                const int n2 = nodeId(i + 1, j, k);
                const int n3 = nodeId(i + 1, j + 1, k);
                const int n4 = nodeId(i, j + 1, k);
                const int n5 = nodeId(i, j, k + 1);
                const int n6 = nodeId(i + 1, j, k + 1);
                const int n7 = nodeId(i + 1, j + 1, k + 1);
                const int n8 = nodeId(i, j + 1, k + 1);
                ofs << eid++ << ", " << n1 << ", " << n2 << ", " << n3 << ", " << n4
                    << ", " << n5 << ", " << n6 << ", " << n7 << ", " << n8 << '\n';
            }
        }
    }

    auto writeNset = [&](const char* name, const std::vector<int>& nodes) {
        ofs << "*NSET, NSET=" << name << '\n';
        for (std::size_t idx = 0; idx < nodes.size(); ++idx) {
            ofs << nodes[idx];
            if ((idx % 12U) == 11U || idx + 1 == nodes.size()) {
                ofs << '\n';
            } else {
                ofs << ", ";
            }
        }
    };
    writeNset("FIXED", fixedNodes);
    writeNset("LOAD", tipNodes);

    MeshStats stats;
    stats.nodeCount = static_cast<std::size_t>((nx + 1) * (ny + 1) * (nz + 1));
    stats.elementCount = static_cast<std::size_t>(eid - 1);
    stats.elementOrder = 1;
    stats.physicalGroups = {"SOLID", "FIXED", "LOAD"};
    stats.outputPath = outputPath.string();
    return kernel::Result<MeshStats>::Success(std::move(stats));
}

} // namespace spark3d::meshing
