#include "spark3d/meshing/gmsh_mesher.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Poly_Triangulation.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <gmsh.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace spark3d::meshing {

namespace {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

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

/// Imports an OCCT B-Rep solid directly into Gmsh's in-memory discrete geometry model
/// (one discrete 2D surface entity per OCCT face with shared conformal vertices + closed
/// 3D volume), enabling full 3D tetrahedral meshing and exact face-index Physical Groups
/// even when Gmsh is built without OCCT header linkage (e.g., OCCT 8.0.1 + Gmsh 4.15.2).
bool ImportOcctFacesIntoGmshDiscrete(
    const TopoDS_Shape& occt,
    const MeshOptions& options,
    std::vector<int>& outFaceTags,
    int& outVolumeTag) {
    const double deflection = std::max(0.05, std::min(options.minSize * 0.25, 1.0));
    BRepMesh_IncrementalMesh mesher(occt, deflection, false, 0.35, true);
    mesher.Perform();

    ShapeIndexedMap faceMap;
    TopExp::MapShapes(occt, TopAbs_FACE, faceMap);
    if (faceMap.Extent() == 0) {
        return false;
    }

    using Key3 = std::tuple<std::int64_t, std::int64_t, std::int64_t>;
    std::map<Key3, std::size_t> vertexToNodeTag;
    std::size_t nextNodeTag = 1;

    auto quantize = [](double v) -> std::int64_t {
        return static_cast<std::int64_t>(std::llround(v * 1.0e5));
    };

    outFaceTags.clear();
    outFaceTags.reserve(static_cast<std::size_t>(faceMap.Extent()));

    for (int fi = 1; fi <= faceMap.Extent(); ++fi) {
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(fi));
        TopLoc_Location loc;
        const opencascade::handle<Poly_Triangulation> tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull() || tri->NbTriangles() == 0) {
            continue;
        }
        const gp_Trsf trsf = loc.Transformation();
        const bool reversed = (face.Orientation() == TopAbs_REVERSED);

        const int surfTag = fi;
        gmsh::model::addDiscreteEntity(2, surfTag);

        std::vector<std::size_t> localNodeTags;
        std::vector<double> localCoords;
        std::vector<std::size_t> indexToTag(static_cast<std::size_t>(tri->NbNodes() + 1), 0);

        for (int ni = 1; ni <= tri->NbNodes(); ++ni) {
            gp_Pnt p = tri->Node(ni);
            if (!loc.IsIdentity()) {
                p.Transform(trsf);
            }
            const Key3 key{quantize(p.X()), quantize(p.Y()), quantize(p.Z())};
            auto it = vertexToNodeTag.find(key);
            if (it == vertexToNodeTag.end()) {
                const std::size_t tag = nextNodeTag++;
                vertexToNodeTag.emplace(key, tag);
                indexToTag[static_cast<std::size_t>(ni)] = tag;
                localNodeTags.push_back(tag);
                localCoords.push_back(p.X());
                localCoords.push_back(p.Y());
                localCoords.push_back(p.Z());
            } else {
                indexToTag[static_cast<std::size_t>(ni)] = it->second;
            }
        }

        if (!localNodeTags.empty()) {
            gmsh::model::mesh::addNodes(2, surfTag, localNodeTags, localCoords);
        }

        std::vector<std::size_t> triNodes;
        triNodes.reserve(static_cast<std::size_t>(tri->NbTriangles()) * 3U);
        for (int ti = 1; ti <= tri->NbTriangles(); ++ti) {
            int n1 = 0, n2 = 0, n3 = 0;
            tri->Triangle(ti).Get(n1, n2, n3);
            if (reversed) {
                std::swap(n2, n3);
            }
            const std::size_t t1 = indexToTag[static_cast<std::size_t>(n1)];
            const std::size_t t2 = indexToTag[static_cast<std::size_t>(n2)];
            const std::size_t t3 = indexToTag[static_cast<std::size_t>(n3)];
            if (t1 != t2 && t2 != t3 && t3 != t1) {
                triNodes.push_back(t1);
                triNodes.push_back(t2);
                triNodes.push_back(t3);
            }
        }

        if (!triNodes.empty()) {
            gmsh::model::mesh::addElementsByType(surfTag, 2 /* 3-node triangle */, {}, triNodes);
            outFaceTags.push_back(surfTag);
        }
    }

    if (outFaceTags.empty()) {
        return false;
    }

    const int sl = gmsh::model::geo::addSurfaceLoop(outFaceTags);
    outVolumeTag = gmsh::model::geo::addVolume({sl});
    gmsh::model::geo::synchronize();
    return true;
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

        MeshStats stats;
        bool usedNativeOcc = false;
        std::vector<int> discreteFaceTags;
        int discreteVolumeTag = -1;

        // 1. Try native in-memory OCCT pointer import first (when Gmsh is linked with matching OCCT).
        try {
            gmsh::vectorpair outDimTags;
            gmsh::model::occ::importShapesNativePointer(&occt, outDimTags, false);
            gmsh::model::occ::synchronize();
            usedNativeOcc = true;
        } catch (const std::exception&) {
            // 2. Fall back to in-memory OCCT face tessellation -> Gmsh discrete surface entities
            //    + closed volume (zero temp files, exact 1-to-1 face index Physical Groups).
            if (!ImportOcctFacesIntoGmshDiscrete(occt, options, discreteFaceTags, discreteVolumeTag)) {
                return kernel::Result<MeshStats>::Failure(
                    "MeshShapeToFile: failed to import OCCT faces into Gmsh");
            }
        }

        if (usedNativeOcc) {
            gmsh::vectorpair volumes;
            gmsh::model::getEntities(volumes, 3);
            if (!volumes.empty()) {
                std::vector<int> volTags;
                volTags.reserve(volumes.size());
                for (const auto& [dim, tag] : volumes) {
                    volTags.push_back(tag);
                }
                gmsh::model::addPhysicalGroup(3, volTags, -1, options.volumeGroupName);
                stats.physicalGroups.push_back(options.volumeGroupName);
            }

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
        } else {
            if (discreteVolumeTag > 0) {
                gmsh::model::addPhysicalGroup(3, {discreteVolumeTag}, -1, options.volumeGroupName);
                stats.physicalGroups.push_back(options.volumeGroupName);
            }
            for (const auto& group : options.faceGroups) {
                std::vector<int> matchedTags;
                for (int faceIdx : group.faceIndices) {
                    const int tag = faceIdx + 1;
                    if (std::find(discreteFaceTags.begin(), discreteFaceTags.end(), tag) != discreteFaceTags.end() &&
                        std::find(matchedTags.begin(), matchedTags.end(), tag) == matchedTags.end()) {
                        matchedTags.push_back(tag);
                    }
                }
                if (!matchedTags.empty()) {
                    gmsh::model::addPhysicalGroup(2, matchedTags, -1, group.name);
                    stats.physicalGroups.push_back(group.name);
                }
            }
        }

        // Configure mesh sizing, built-in 3D Delaunay mesher, and element order
        gmsh::option::setNumber("Mesh.Algorithm3D", 1); // Delaunay (TetGen/BR)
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
