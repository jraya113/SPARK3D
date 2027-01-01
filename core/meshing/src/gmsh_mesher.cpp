#include "spark3d/meshing/gmsh_mesher.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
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
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace spark3d::meshing {

namespace {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

/// A copy, because meshing writes to the shape that the document shows.
TopoDS_Shape ToOcct(const kernel::Shape& shape) {
    return shape.IsNull() ? TopoDS_Shape() : BRepBuilderAPI_Copy(kernel::OcctShape(shape), true, false).Shape();
}

/// Imports an OCCT B-Rep solid directly into Gmsh's in-memory discrete geometry model
/// (one discrete 2D surface entity per OCCT face with shared conformal vertices + closed
/// 3D volume), enabling full 3D tetrahedral meshing and exact face-index Physical Groups
/// even when Gmsh is built without OCCT header linkage (e.g., OCCT 8.0.1 + Gmsh 4.15.2).
bool ImportOcctFacesIntoGmshDiscrete(
    const TopoDS_Shape& occt,
    double minSize,
    std::vector<int>& outFaceTags,
    int& outVolumeTag) {
    const double deflection = std::max(0.05, std::min(minSize * 0.25, 1.0));
    const BRepMesh_IncrementalMesh mesher(occt, deflection, false, 0.35, true);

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

/// Gmsh keeps one global model, so only one thread at a time may use it.
class GmshSession {
public:
    GmshSession() : lock_(Mutex()) {
        // Without the settings files of the user, which could change the result.
        gmsh::initialize(0, nullptr, false, false);
        gmsh::option::setNumber("General.Terminal", 0);
    }
    ~GmshSession() {
        try {
            gmsh::finalize();
        } catch (...) {
        }
    }
    GmshSession(const GmshSession&) = delete;
    GmshSession& operator=(const GmshSession&) = delete;

private:
    static std::mutex& Mutex() {
        static std::mutex mutex;
        return mutex;
    }
    std::lock_guard<std::mutex> lock_;
};

/// The Gmsh surface of every face, in the order of the faces of the solid. 0 where there is none.
struct ImportedModel {
    std::vector<int> faceTags;
    std::vector<int> volumeTags;
    bool exact = false; // Gmsh reads the surfaces themselves, not triangles on them
};

/// Finds the surface that Gmsh made from each face. Gmsh numbers them in the same order, but does
/// not promise to, so size and place are compared as well.
std::vector<int> MatchFaces(const TopoDS_Shape& occt) {
    struct Size {
        double area = 0.0;
        double x = 0.0, y = 0.0, z = 0.0;
    };
    gmsh::vectorpair surfaces;
    gmsh::model::getEntities(surfaces, 2);
    std::vector<Size> made;
    double extent = 0.0;
    for (const auto& [dim, tag] : surfaces) {
        Size s;
        gmsh::model::occ::getMass(2, tag, s.area);
        gmsh::model::occ::getCenterOfMass(2, tag, s.x, s.y, s.z);
        extent = std::max(extent, std::sqrt(std::abs(s.area)));
        made.push_back(s);
    }
    ShapeIndexedMap faces;
    TopExp::MapShapes(occt, TopAbs_FACE, faces);
    std::vector<int> tags(static_cast<std::size_t>(faces.Extent()), 0);
    std::vector<bool> taken(made.size(), false);
    for (std::size_t i = 0; i < tags.size(); ++i) {
        GProp_GProps props;
        BRepGProp::SurfaceProperties(faces.FindKey(static_cast<int>(i) + 1), props);
        const gp_Pnt center = props.CentreOfMass();
        const auto fits = [&](std::size_t k) {
            const Size& s = made[k];
            const double away = std::hypot(s.x - center.X(), s.y - center.Y(), s.z - center.Z());
            return !taken[k] && std::abs(s.area - props.Mass()) <= 1.0e-4 * extent * extent && away <= 1.0e-4 * extent;
        };
        std::size_t found = i < made.size() && fits(i) ? i : 0;
        while (found < made.size() && !fits(found)) {
            ++found;
        }
        if (found < made.size()) {
            taken[found] = true;
            tags[i] = surfaces[found].second;
        }
    }
    return tags;
}

/// Puts the shape into the open Gmsh model. `minSize` is only used when Gmsh cannot read the shape.
std::optional<ImportedModel> ImportShape(const TopoDS_Shape& occt, double minSize) {
    ImportedModel model;
    try {
        gmsh::vectorpair made;
        gmsh::model::occ::importShapesNativePointer(&occt, made, false);
        gmsh::model::occ::synchronize();
        gmsh::vectorpair volumes;
        gmsh::model::getEntities(volumes, 3);
        for (const auto& [dim, tag] : volumes) {
            model.volumeTags.push_back(tag);
        }
        model.faceTags = MatchFaces(occt);
        model.exact = true;
        return model;
    } catch (const std::exception&) {
        gmsh::clear(); // This Gmsh was built without Open CASCADE.
        gmsh::model::add("spark3d_mesh");
    }
    std::vector<int> tags;
    int volume = -1;
    if (!ImportOcctFacesIntoGmshDiscrete(occt, minSize, tags, volume)) {
        return std::nullopt;
    }
    ShapeIndexedMap faces;
    TopExp::MapShapes(occt, TopAbs_FACE, faces);
    model.faceTags.assign(static_cast<std::size_t>(faces.Extent()), 0);
    for (const int tag : tags) {
        model.faceTags[static_cast<std::size_t>(tag) - 1] = tag;
    }
    if (volume > 0) {
        model.volumeTags.push_back(volume);
    }
    return model;
}

/// The surfaces of these faces, each once.
std::vector<int> TagsOf(const ImportedModel& model, const std::vector<int>& faceIndices) {
    std::vector<int> tags;
    for (const int index : faceIndices) {
        const auto i = static_cast<std::size_t>(index);
        if (index >= 0 && i < model.faceTags.size() && model.faceTags[i] > 0 &&
            std::find(tags.begin(), tags.end(), model.faceTags[i]) == tags.end()) {
            tags.push_back(model.faceTags[i]);
        }
    }
    return tags;
}

kernel::Vec3 Minus(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

kernel::Vec3 Cross(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double Dot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

double Length(const kernel::Vec3& v) {
    return std::sqrt(Dot(v, v));
}

constexpr int kEdgeEnds[6][2] = {{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}};

/// The smallest volume ratio in an element: 1 where it is straight, and 0 or less where it folds
/// over itself.
double SmallestJacobian(const std::vector<kernel::Vec3>& nodes, const VolumeMesh::Tetrahedron& e) {
    const auto at = [&](std::size_t i) { return nodes[static_cast<std::size_t>(e[i])]; };
    const double straight = Dot(Cross(Minus(at(1), at(0)), Minus(at(2), at(0))), Minus(at(3), at(0)));
    // Barycentric coordinates of the corners and of points close to where solvers integrate.
    constexpr double a = 0.58541020;
    constexpr double b = 0.13819660;
    constexpr double points[8][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1},
                                     {a, b, b, b}, {b, a, b, b}, {b, b, a, b}, {b, b, b, a}};
    double smallest = 1.0e30;
    for (const auto& l : points) {
        double shape[10][4]{}; // Derivatives by the four barycentric coordinates
        for (int i = 0; i < 4; ++i) {
            shape[i][i] = 4.0 * l[i] - 1.0;
        }
        for (int i = 0; i < 6; ++i) {
            shape[4 + i][kEdgeEnds[i][0]] = 4.0 * l[kEdgeEnds[i][1]];
            shape[4 + i][kEdgeEnds[i][1]] = 4.0 * l[kEdgeEnds[i][0]];
        }
        kernel::Vec3 d[3];
        for (std::size_t n = 0; n < 10; ++n) {
            const kernel::Vec3 p = at(n);
            for (int k = 0; k < 3; ++k) {
                const double w = shape[n][k + 1] - shape[n][0];
                d[k].x += w * p.x;
                d[k].y += w * p.y;
                d[k].z += w * p.z;
            }
        }
        smallest = std::min(smallest, Dot(Cross(d[0], d[1]), d[2]) / straight);
    }
    return smallest;
}

/// Moves the middle nodes of folded elements to the middle of their straight edges. Coarse
/// elements at a tight curve fold, and a solver stops at the first one.
std::size_t StraightenFolded(VolumeMesh& mesh) {
    constexpr double kFolded = 0.05;
    std::size_t total = 0;
    for (int pass = 0; pass < 5; ++pass) { // Straightening one element can fold its neighbour.
        std::size_t changed = 0;
        for (const auto& e : mesh.elements) {
            if (SmallestJacobian(mesh.nodes, e) > kFolded) {
                continue;
            }
            ++changed;
            for (std::size_t i = 0; i < 6; ++i) {
                const auto& a = mesh.nodes[static_cast<std::size_t>(e[static_cast<std::size_t>(kEdgeEnds[i][0])])];
                const auto& b = mesh.nodes[static_cast<std::size_t>(e[static_cast<std::size_t>(kEdgeEnds[i][1])])];
                mesh.nodes[static_cast<std::size_t>(e[4 + i])] = {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)};
            }
        }
        total += changed;
        if (changed == 0) {
            break;
        }
    }
    return total;
}

/// Fills in the triangles, nodes and outward normals of one face.
void ReadFace(
    int tag,
    bool exact,
    const std::unordered_map<std::size_t, int>& numbers,
    const std::map<std::array<int, 3>, int>& opposite,
    const VolumeMesh& mesh,
    VolumeMesh::Face& face) {
    std::vector<std::size_t> tags;
    std::vector<std::size_t> ends;
    gmsh::model::mesh::getElementsByType(9 /* 6-node triangle */, tags, ends, tag);
    std::map<int, kernel::Vec3> normals; // From the triangles, by node
    for (std::size_t i = 0; i + 6 <= ends.size(); i += 6) {
        VolumeMesh::Triangle t{};
        for (std::size_t k = 0; k < 6; ++k) {
            t[k] = numbers.at(ends[i + k]);
        }
        const auto at = [&](int n) { return mesh.nodes[static_cast<std::size_t>(n)]; };
        kernel::Vec3 normal = Cross(Minus(at(t[1]), at(t[0])), Minus(at(t[2]), at(t[0])));
        std::array<int, 3> key{t[0], t[1], t[2]};
        std::sort(key.begin(), key.end());
        // The fourth corner of the element behind the triangle lies inside the solid.
        if (const auto it = opposite.find(key); it != opposite.end() && Dot(normal, Minus(at(it->second), at(t[0]))) > 0.0) {
            std::swap(t[1], t[2]);
            std::swap(t[3], t[5]);
            normal = {-normal.x, -normal.y, -normal.z};
        }
        for (const int n : t) {
            auto& sum = normals[n];
            sum = {sum.x + normal.x, sum.y + normal.y, sum.z + normal.z};
        }
        face.triangles.push_back(t);
    }
    std::vector<double> places;
    for (auto& [node, normal] : normals) {
        const double length = Length(normal);
        normal = length > 0.0 ? kernel::Vec3{normal.x / length, normal.y / length, normal.z / length} : normal;
        face.nodes.push_back(node);
        face.normals.push_back(normal);
        const auto& p = mesh.nodes[static_cast<std::size_t>(node)];
        places.insert(places.end(), {p.x, p.y, p.z});
    }
    if (!exact || places.empty()) {
        return;
    }
    std::vector<double> closest;
    std::vector<double> parameters;
    std::vector<double> surface;
    try {
        gmsh::model::getClosestPoint(2, tag, places, closest, parameters);
        gmsh::model::getNormal(tag, parameters, surface);
    } catch (const std::exception&) {
        return; // The normals of the triangles are close enough.
    }
    if (surface.size() != places.size()) {
        return;
    }
    for (std::size_t i = 0; i < face.normals.size(); ++i) {
        kernel::Vec3 n{surface[3 * i], surface[3 * i + 1], surface[3 * i + 2]};
        const double along = Dot(n, face.normals[i]);
        // At the tip of a cone or the pole of a sphere the surface has no useful normal.
        if (std::abs(Length(n) - 1.0) < 1.0e-6 && std::abs(along) > 0.5) {
            face.normals[i] = along > 0.0 ? n : kernel::Vec3{-n.x, -n.y, -n.z};
        }
    }
}

} // namespace

bool GmshMesher::IsAvailable() {
    try {
        GmshSession guard;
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
        GmshSession guard;
        gmsh::model::add("spark3d_mesh");

        MeshStats stats;
        const auto model = ImportShape(occt, options.minSize);
        if (!model) {
            return kernel::Result<MeshStats>::Failure("Gmsh could not read the faces of the body");
        }
        if (!model->volumeTags.empty()) {
            gmsh::model::addPhysicalGroup(3, model->volumeTags, -1, options.volumeGroupName);
            stats.physicalGroups.push_back(options.volumeGroupName);
        }
        for (const auto& group : options.faceGroups) {
            if (const auto tags = TagsOf(*model, group.faceIndices); !tags.empty()) {
                gmsh::model::addPhysicalGroup(2, tags, -1, group.name);
                stats.physicalGroups.push_back(group.name);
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

namespace {

/// Makes the mesh of a solid with Gmsh
class SolidMeshing {
public:
    SolidMeshing(const kernel::Shape& shape, const VolumeMeshOptions& options) : shape_(shape), options_(options) {}

    kernel::Result<VolumeMesh> Run();

private:
    using Out = kernel::Result<VolumeMesh>;

    void RunGmsh(const std::optional<ImportedModel>& model);
    static std::string ReadMesh(VolumeMesh& mesh, std::unordered_map<std::size_t, int>& numbers);
    static kernel::Result<VolumeMesh> ReadFaces(VolumeMesh& mesh, std::map<std::array<int, 3>, int>& opposite,
                                                const std::optional<ImportedModel>& model,
                                                const std::unordered_map<std::size_t, int>& numbers);

    const kernel::Shape& shape_;
    const VolumeMeshOptions& options_;
};

kernel::Result<VolumeMesh> SolidMeshing::Run() {
    const TopoDS_Shape occt = ToOcct(shape_);
    if (occt.IsNull()) {
        return Out::Failure("There is no body to divide into elements");
    }
    if (!(options_.size > 0.0)) {
        return Out::Failure("The element size must be more than zero");
    }
    double smallest = options_.minSize > 0.0 ? std::min(options_.minSize, options_.size) : 0.1 * options_.size;
    for (const auto& local : options_.faceSizes) {
        if (!(local.size > 0.0)) {
            return Out::Failure("The element size must be more than zero");
        }
        smallest = std::min(smallest, local.size);
    }
    try {
        GmshSession session;
        gmsh::model::add("spark3d_mesh");
        const auto model = ImportShape(occt, smallest);
        if (!model || model->volumeTags.empty()) {
            return Out::Failure("The body is not a closed solid, so it cannot be divided into elements");
        }
        gmsh::option::setNumber("Mesh.Algorithm3D", 1); // Delaunay
        gmsh::option::setNumber("Mesh.MeshSizeMin", smallest);
        gmsh::option::setNumber("Mesh.MeshSizeMax", options_.size);
        gmsh::option::setNumber("Mesh.MeshSizeFromCurvature", options_.elementsAroundCircle);
        gmsh::option::setNumber("Mesh.SecondOrderIncomplete", 0);
        gmsh::option::setNumber("Mesh.ElementOrder", 2);

        RunGmsh(model);

        VolumeMesh mesh;
        std::unordered_map<std::size_t, int> numbers;
        if (const std::string problem = ReadMesh(mesh, numbers); !problem.empty()) {
            return Out::Failure(problem);
        }
        mesh.straightened = StraightenFolded(mesh);

        std::map<std::array<int, 3>, int> opposite;
        return ReadFaces(mesh, opposite, model, numbers);
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The body could not be divided into elements: ") + ex.what());
    } catch (const std::string& reason) { // Older parts of Gmsh throw plain texts.
        return Out::Failure("The body could not be divided into elements: " + reason);
    }
}

void SolidMeshing::RunGmsh(const std::optional<ImportedModel>& model) {
    // Sizes on faces and their edges. From there, Gmsh lets the elements grow into the rest.
    std::map<std::pair<int, int>, double> sizes; // By dimension and tag
    for (const auto& local : options_.faceSizes) {
        for (const int tag : TagsOf(*model, local.faceIndices)) {
            gmsh::vectorpair entities;
            gmsh::model::getBoundary({{2, tag}}, entities, false, false, false);
            entities.emplace_back(2, tag);
            for (const auto& entity : entities) {
                const auto [it, isNew] = sizes.emplace(entity, local.size);
                it->second = std::min(it->second, local.size);
            }
        }
    }
    if (options_.sizeAt) {
        // The sizes at a place are complete, so the elements inside a face or a solid need not
        // be as small as those on its rim.
        gmsh::option::setNumber("Mesh.MeshSizeExtendFromBoundary", 0);
    }
    if (!sizes.empty() || options_.sizeAt) {
        const auto& sizeAt = options_.sizeAt;
        gmsh::model::mesh::setSizeCallback([sizes, sizeAt](int dim, int tag, double x, double y, double z, double size) {
            const auto it = sizes.find({dim, tag});
            const double limit = it == sizes.end() ? size : std::min(size, it->second);
            return sizeAt ? std::min(limit, sizeAt({x, y, z})) : limit;
        });
    }
    gmsh::model::mesh::generate(3);
}

std::string SolidMeshing::ReadMesh(VolumeMesh& mesh, std::unordered_map<std::size_t, int>& numbers) {
    std::vector<std::size_t> tags;
    std::vector<std::size_t> ends;
    gmsh::model::mesh::getElementsByType(11 /* 10-node tetrahedron */, tags, ends);
    if (ends.empty()) {
        return "Gmsh could not fill the body with elements. Try another element size";
    }
    std::vector<std::size_t> nodeTags;
    std::vector<double> places;
    std::vector<double> parameters;
    gmsh::model::mesh::getNodes(nodeTags, places, parameters, -1, -1, false, false);
    std::unordered_map<std::size_t, std::size_t> placeOf;
    for (std::size_t i = 0; i < nodeTags.size(); ++i) {
        placeOf.emplace(nodeTags[i], 3 * i);
    }

    mesh.elements.reserve(ends.size() / 10);
    for (std::size_t i = 0; i + 10 <= ends.size(); i += 10) {
        // Gmsh has the middles of edges 1-3 and 2-3 the other way round.
        constexpr std::size_t order[10] = {0, 1, 2, 3, 4, 5, 6, 7, 9, 8};
        VolumeMesh::Tetrahedron e{};
        for (std::size_t k = 0; k < 10; ++k) {
            const auto [it, isNew] = numbers.try_emplace(ends[i + order[k]], static_cast<int>(mesh.nodes.size()));
            if (isNew) {
                const std::size_t at = placeOf.at(it->first);
                mesh.nodes.push_back({places[at], places[at + 1], places[at + 2]});
            }
            e[k] = it->second;
        }
        mesh.elements.push_back(e);
    }
    return {};
}

kernel::Result<VolumeMesh> SolidMeshing::ReadFaces(VolumeMesh& mesh, std::map<std::array<int, 3>, int>& opposite,
                                                   const std::optional<ImportedModel>& model,
                                                   const std::unordered_map<std::size_t, int>& numbers) {
    for (const auto& e : mesh.elements) {
        for (std::size_t skip = 0; skip < 4; ++skip) {
            std::array<int, 3> key{};
            for (std::size_t k = 0, n = 0; k < 4; ++k) {
                if (k != skip) {
                    key[n++] = e[k];
                }
            }
            std::sort(key.begin(), key.end());
            opposite[key] = e[skip];
        }
    }
    mesh.faces.resize(model->faceTags.size());
    for (std::size_t i = 0; i < mesh.faces.size(); ++i) {
        if (model->faceTags[i] > 0) {
            ReadFace(model->faceTags[i], model->exact, numbers, opposite, mesh, mesh.faces[i]);
        }
    }
    return Out::Success(std::move(mesh));
}

} // namespace

kernel::Result<VolumeMesh> GmshMesher::MeshSolid(const kernel::Shape& shape, const VolumeMeshOptions& options) {
    return SolidMeshing(shape, options).Run();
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

    ofs << "*HEADING\nSpark Designer Cantilever Beam Structured C3D8R Mesh\n";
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
