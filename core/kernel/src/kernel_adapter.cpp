#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include "brep_words.hpp"
#include "checked_brep.hpp"
#include "mass_properties.hpp"
#include "placed_copy.hpp"
#include "shape_impl.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Defeaturing.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeShape.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeFilling.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRep_Tool.hxx>
#include <GeomLib.hxx>
#include <Geom_BoundedSurface.hxx>
#include <Geom_Surface.hxx>
#include <TopoDS_Shell.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRepTools.hxx>
#include <BRepTools_History.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GProp_GProps.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <NCollection_Map.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopLoc_Location.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <sstream>

namespace spark3d::kernel {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using ShapeList = NCollection_List<TopoDS_Shape>;

namespace {

constexpr double kEps = 1.0e-9;

gp_Pnt ToPnt(const Vec3& v) {
    return gp_Pnt(v.x, v.y, v.z);
}

Vec3 FromPnt(const gp_Pnt& p) {
    return Vec3{p.X(), p.Y(), p.Z()};
}

bool NormalizeVec(const Vec3& v, Vec3& out) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= kEps) {
        return false;
    }
    out = Vec3{v.x / len, v.y / len, v.z / len};
    return true;
}

bool MakeAx2(const Plane3& plane, gp_Ax2& out) {
    Vec3 n{};
    Vec3 x{};
    if (!NormalizeVec(plane.normal, n) || !NormalizeVec(plane.xDir, x)) {
        return false;
    }
    try {
        out = gp_Ax2(ToPnt(plane.origin), gp_Dir(n.x, n.y, n.z), gp_Dir(x.x, x.y, x.z));
        return true;
    } catch (const Standard_Failure&) {
        return false;
    }
}

bool MakeAx2FromAxis(const Axis3& axis, gp_Ax2& out) {
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return false;
    }
    try {
        out = gp_Ax2(ToPnt(axis.origin), gp_Dir(d.x, d.y, d.z));
        return true;
    } catch (const Standard_Failure&) {
        return false;
    }
}

bool MakeAx1(const Axis3& axis, gp_Ax1& out) {
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return false;
    }
    out = gp_Ax1(ToPnt(axis.origin), gp_Dir(d.x, d.y, d.z));
    return true;
}

FaceSurfaceType ToSurfaceType(GeomAbs_SurfaceType type) {
    switch (type) {
    case GeomAbs_Plane:
        return FaceSurfaceType::Plane;
    case GeomAbs_Cylinder:
        return FaceSurfaceType::Cylinder;
    case GeomAbs_Cone:
        return FaceSurfaceType::Cone;
    case GeomAbs_Sphere:
        return FaceSurfaceType::Sphere;
    case GeomAbs_Torus:
        return FaceSurfaceType::Torus;
    case GeomAbs_BSplineSurface:
        return FaceSurfaceType::BSpline;
    case GeomAbs_BezierSurface:
        return FaceSurfaceType::Bezier;
    default:
        return FaceSurfaceType::Other;
    }
}

BoundingBox ComputeBoundsForShape(const TopoDS_Shape& shape) {
    BoundingBox bb{};
    Bnd_Box box;
    if (IsMesh(WrapShape(shape))) {
        BRepBndLib::Add(shape, box, true); // Triangles are all that a mesh has.
        box.SetGap(0.0);
    } else {
        BRepBndLib::AddOptimal(shape, box, false, false);
    }
    if (box.IsVoid()) {
        return bb;
    }
    double xmin = 0.0;
    double ymin = 0.0;
    double zmin = 0.0;
    double xmax = 0.0;
    double ymax = 0.0;
    double zmax = 0.0;
    box.Get(xmin, ymin, zmin, xmax, ymax, zmax);
    bb.min = {xmin, ymin, zmin};
    bb.max = {xmax, ymax, zmax};
    return bb;
}

std::string FormatFailure(const char* op, const Standard_Failure& ex) {
    std::ostringstream oss;
    oss << op << " failed";
    if (ex.what() != nullptr && ex.what()[0] != '\0') {
        oss << ": " << ex.what();
    }
    return oss.str();
}

/// Several processors only pay off for large shapes. For small ones, starting them takes longer than the work.
bool HasFaces(const TopoDS_Shape& shape, int least) {
    for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
        if (--least <= 0) {
            return true;
        }
    }
    return false;
}

/// Open CASCADE calls every face without a surface invalid, but a mesh has nothing else.
/// GuardLibrary only catches faults on its own thread, so a shape that may be damaged must stay on that one.
bool IsValidTopology(const TopoDS_Shape& shape, bool parallel = true) {
    if (!IsMesh(WrapShape(shape))) {
        return BRepCheck_Analyzer(shape, true, parallel && HasFaces(shape, 30)).IsValid();
    }
    if (shape.ShapeType() == TopAbs_FACE) {
        TopLoc_Location place;
        const auto triangles = BRep_Tool::Triangulation(TopoDS::Face(shape), place);
        return !triangles.IsNull() && triangles->NbTriangles() > 0;
    }
    for (TopoDS_Iterator part(shape); part.More(); part.Next()) {
        if (!IsValidTopology(part.Value(), parallel)) {
            return false;
        }
    }
    return true;
}

Result<Shape> CheckResult(const char* op, const TopoDS_Shape& shape, bool parallel = true) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure(std::string(op) + " produced a null shape");
    }
    if (!IsValidTopology(shape, parallel)) {
        return Result<Shape>::Failure(std::string(op) + " produced an invalid B-Rep shape");
    }
    return Result<Shape>::Success(WrapShape(shape));
}

int SubShapeCount(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    ShapeIndexedMap found;
    TopExp::MapShapes(shape, type, found);
    return found.Extent();
}

int CountSolids(const TopoDS_Shape& shape) {
    return SubShapeCount(shape, TopAbs_SOLID);
}

/// Follows the faces and edges of one shape through the steps of an operation, using the
/// history that each OCCT algorithm records. Does nothing if no history was asked for.
class TopologyTracker {
public:
    TopologyTracker(const TopoDS_Shape& original, TopologyHistory* out)
        : original_(original), out_(out) {
        if (out_ != nullptr) {
            *out_ = {};
            Start(TopAbs_FACE, faces_);
            Start(TopAbs_EDGE, edges_);
        }
    }

    void Apply(const BRepTools_History& step) {
        for (auto* images : {&faces_, &edges_}) {
            for (ShapeList& current : *images) {
                ShapeList next;
                for (const TopoDS_Shape& shape : current) {
                    if (step.IsRemoved(shape)) {
                        continue;
                    }
                    const ShapeList& modified = step.Modified(shape);
                    if (modified.IsEmpty()) {
                        next.Append(shape);
                    }
                    for (const TopoDS_Shape& image : modified) {
                        next.Append(image);
                    }
                }
                current = next;
            }
        }
    }

    template <typename Algo>
    void Apply(const ShapeList& arguments, Algo& algo) {
        if (out_ != nullptr) {
            Apply(BRepTools_History(arguments, algo));
        }
    }

    /// Says what a face becomes, for steps that rebuild it as part of another shape.
    void SetFace(int index, const TopoDS_Shape& image) {
        if (out_ != nullptr) {
            ShapeList& images = faces_.at(static_cast<std::size_t>(index));
            images.Clear();
            images.Append(image);
        }
    }

    /// Writes the history if the operation succeeded, and passes its result on.
    Result<Shape> Finish(Result<Shape> result) const {
        if (out_ != nullptr && result) {
            const TopoDS_Shape& shape = UnwrapShape(result.value);
            out_->faces = Indices(shape, TopAbs_FACE, faces_);
            out_->edges = Indices(shape, TopAbs_EDGE, edges_);
            MatchEdgesByNeighbours(shape);
        }
        return result;
    }

    /// What became of the edges that divided one flat or round face of the original in two.
    [[nodiscard]] NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> Dividers() const {
        NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> dividers;
        if (out_ == nullptr) {
            return dividers;
        }
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(original_, TopAbs_FACE, faceMap);
        const Links neighbours = FacesOfEdges(original_);
        for (std::size_t i = 0; i < neighbours.size(); ++i) {
            if (neighbours[i].size() == 2 && LieInOneSurface(TopoDS::Face(faceMap.FindKey(neighbours[i][0] + 1)),
                                                             TopoDS::Face(faceMap.FindKey(neighbours[i][1] + 1)))) {
                for (const TopoDS_Shape& image : edges_[i]) {
                    dividers.Add(image);
                }
            }
        }
        return dividers;
    }

private:
    static bool LieInOneSurface(const TopoDS_Face& one, const TopoDS_Face& other) {
        constexpr double kAngle = 1.0e-9;
        const BRepAdaptor_Surface a(one);
        const BRepAdaptor_Surface b(other);
        if (a.GetType() != b.GetType()) {
            return false;
        }
        if (a.GetType() == GeomAbs_Plane) {
            return a.Plane().Axis().Direction().IsParallel(b.Plane().Axis().Direction(), kAngle) &&
                   a.Plane().Distance(b.Plane().Location()) < Precision::Confusion();
        }
        return a.GetType() == GeomAbs_Cylinder &&
               std::abs(a.Cylinder().Radius() - b.Cylinder().Radius()) < Precision::Confusion() &&
               a.Cylinder().Axis().IsCoaxial(b.Cylinder().Axis(), kAngle, Precision::Confusion());
    }

    using Images = std::vector<ShapeList>;
    using Links = std::vector<std::vector<int>>;

    void Start(TopAbs_ShapeEnum type, Images& images) const {
        ShapeIndexedMap map;
        TopExp::MapShapes(original_, type, map);
        for (int i = 1; i <= map.Extent(); ++i) {
            images.emplace_back().Append(map.FindKey(i));
        }
    }

    static Links Indices(const TopoDS_Shape& result, TopAbs_ShapeEnum type, const Images& images) {
        ShapeIndexedMap map;
        TopExp::MapShapes(result, type, map);
        Links links(images.size());
        for (std::size_t i = 0; i < images.size(); ++i) {
            for (const TopoDS_Shape& image : images[i]) {
                if (const int index = map.FindIndex(image); index > 0) {
                    links[i].push_back(index - 1);
                }
            }
            std::sort(links[i].begin(), links[i].end());
            links[i].erase(std::unique(links[i].begin(), links[i].end()), links[i].end());
        }
        return links;
    }

    /// Sorted indices of the faces next to each edge of `shape`.
    static Links FacesOfEdges(const TopoDS_Shape& shape) {
        ShapeIndexedMap faceMap;
        ShapeIndexedMap edgeMap;
        NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
        TopExp::MapShapes(shape, TopAbs_FACE, faceMap);
        TopExp::MapShapes(shape, TopAbs_EDGE, edgeMap);
        TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, neighbours);
        Links links(static_cast<std::size_t>(edgeMap.Extent()));
        for (int i = 1; i <= edgeMap.Extent(); ++i) {
            auto& faces = links[static_cast<std::size_t>(i - 1)];
            if (const ShapeList* found = neighbours.Seek(edgeMap.FindKey(i))) {
                for (const TopoDS_Shape& face : *found) {
                    faces.push_back(faceMap.FindIndex(face) - 1);
                }
            }
            std::sort(faces.begin(), faces.end());
            faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
        }
        return links;
    }

    /// Fillets, chamfers and rebuilt faces come with a history for faces but not for all edges.
    /// An edge between two faces is still the same edge if it lies between what those became.
    void MatchEdgesByNeighbours(const TopoDS_Shape& result) const {
        const Links oldFaces = FacesOfEdges(original_);
        const Links newFaces = FacesOfEdges(result);
        const auto oldInfo = KernelAdapter::EnumerateEdges(WrapShape(original_));
        const auto newInfo = KernelAdapter::EnumerateEdges(WrapShape(result));
        std::vector<bool> taken(newFaces.size(), false);
        for (const auto& images : out_->edges) {
            for (const int index : images) {
                taken[static_cast<std::size_t>(index)] = true;
            }
        }

        const auto cameFrom = [&](const std::vector<int>& now, const std::vector<int>& before) {
            return now.size() == before.size() &&
                   std::all_of(now.begin(), now.end(), [&](int face) {
                       return std::any_of(before.begin(), before.end(), [&](int old) {
                           const auto& images = out_->faces[static_cast<std::size_t>(old)];
                           return std::find(images.begin(), images.end(), face) != images.end();
                       });
                   });
        };
        struct Candidate {
            double distance;
            std::size_t oldEdge;
            std::size_t newEdge;
        };
        std::vector<Candidate> candidates;
        for (std::size_t o = 0; o < oldFaces.size(); ++o) {
            if (!out_->edges[o].empty() || oldFaces[o].empty()) {
                continue;
            }
            for (std::size_t n = 0; n < newFaces.size(); ++n) {
                if (!taken[n] && cameFrom(newFaces[n], oldFaces[o])) {
                    const double distance =
                        ToPnt(oldInfo[o].midpoint).Distance(ToPnt(newInfo[n].midpoint));
                    candidates.push_back({distance, o, n});
                }
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return a.distance < b.distance;
        });
        for (const auto& c : candidates) {
            if (!taken[c.newEdge] && out_->edges[c.oldEdge].empty()) {
                taken[c.newEdge] = true;
                out_->edges[c.oldEdge].push_back(static_cast<int>(c.newEdge));
            }
        }
    }

    TopoDS_Shape original_;
    TopologyHistory* out_;
    Images faces_;
    Images edges_;
};

/// Copies topology but shares surfaces and curves. OCCT builders add curves and tolerances to
/// the shapes they are given, and those shapes may be shared with the document's undo steps.
TopoDS_Shape WorkingCopy(const TopoDS_Shape& shape, TopologyTracker* tracker = nullptr) {
    BRepBuilderAPI_Copy copy(shape, false);
    if (tracker != nullptr) {
        ShapeList arguments;
        arguments.Append(shape);
        tracker->Apply(arguments, copy);
    }
    return copy.Shape();
}

/// Runs one boolean without modifying `object` or `tool`. Returns a null shape on failure.
template <typename BooleanAlgo>
TopoDS_Shape RunBoolean(
    const TopoDS_Shape& object, const TopoDS_Shape& tool, TopologyTracker* tracker = nullptr) {
    ShapeList objects;
    objects.Append(WorkingCopy(object, tracker));
    ShapeList tools;
    tools.Append(WorkingCopy(tool, tracker));
    BooleanAlgo algo;
    algo.SetArguments(objects);
    algo.SetTools(tools);
    // The order of the faces and edges stays the same, see KernelTest.CutsGiveTheSameResultEveryTime.
    algo.SetRunParallel(HasFaces(object, 250) || HasFaces(tool, 250));
    algo.Build();
    if (!algo.IsDone()) {
        return TopoDS_Shape();
    }
    if (tracker != nullptr) {
        ShapeList arguments = objects;
        arguments.Append(tools.First());
        tracker->Apply(arguments, algo);
    }
    return algo.Shape();
}

/// Merges coplanar and co-cylindrical neighbours, but not those that were already divided in the
/// original. Keeps `shape` if the merge fails.
TopoDS_Shape UnifyFaces(const TopoDS_Shape& shape, TopologyTracker& tracker) {
    try {
        ShapeUpgrade_UnifySameDomain unify(shape, true, true, false);
        unify.KeepShapes(tracker.Dividers());
        unify.Build();
        const TopoDS_Shape unified = unify.Shape();
        if (!unified.IsNull() && BRepCheck_Analyzer(unified, true, HasFaces(unified, 30)).IsValid()) {
            tracker.Apply(*unify.History());
            return unified;
        }
    } catch (const Standard_Failure&) {
        // The shape before the merge is valid, only less tidy.
    }
    return shape;
}

/// A complete cylindrical wall: a hole, or the outside of a boss.
struct CylinderWall {
    gp_Ax1 axis;
    double radius = 0.0;
    double vMin = 0.0;
    double vMax = 0.0;
    double area = 0.0;
    bool isHole = false;
    std::vector<int> faceIndices;
};

bool IsHoleWall(const TopoDS_Face& face, const gp_Cylinder& cylinder) {
    // The natural normal points away from the axis when the cylinder is right-handed.
    const bool pointsOutward = cylinder.Direct() == (face.Orientation() != TopAbs_REVERSED);
    return !pointsOutward;
}

double FaceArea(const TopoDS_Face& face) {
    GProp_GProps props;
    BRepGProp::SurfaceProperties(face, props);
    return props.Mass();
}

/// Collects every face of `faceMap` on the same wall as `face`. Imported files often
/// split one hole into two half cylinders.
CylinderWall CollectCylinderWall(const ShapeIndexedMap& faceMap, const TopoDS_Face& face) {
    const BRepAdaptor_Surface seed(face);
    const gp_Cylinder cylinder = seed.Cylinder();
    CylinderWall wall;
    wall.axis = cylinder.Axis();
    wall.radius = cylinder.Radius();
    wall.vMin = seed.FirstVParameter();
    wall.vMax = seed.LastVParameter();
    wall.isHole = IsHoleWall(face, cylinder);

    constexpr double kTol = 1.0e-6;
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face other = TopoDS::Face(faceMap.FindKey(i));
        const BRepAdaptor_Surface surf(other);
        if (surf.GetType() != GeomAbs_Cylinder) {
            continue;
        }
        const gp_Cylinder c = surf.Cylinder();
        if (std::abs(c.Radius() - wall.radius) > kTol ||
            !c.Axis().IsCoaxial(wall.axis, 1.0e-9, kTol) || IsHoleWall(other, c) != wall.isHole) {
            continue;
        }
        const gp_Vec along(wall.axis.Direction());
        const double base = gp_Vec(wall.axis.Location(), c.Location()).Dot(along);
        const double sign = gp_Vec(c.Axis().Direction()).Dot(along) > 0.0 ? 1.0 : -1.0;
        const double a = base + sign * surf.FirstVParameter();
        const double b = base + sign * surf.LastVParameter();
        if (std::abs(std::min(a, b) - wall.vMin) > kTol ||
            std::abs(std::max(a, b) - wall.vMax) > kTol) {
            continue;
        }
        wall.area += FaceArea(other);
        wall.faceIndices.push_back(i - 1);
    }
    return wall;
}

/// Changes the radius of a hole or boss by adding or removing only the ring between
/// the old and the new wall.
Result<Shape> ResizeCylinderWall(
    const TopoDS_Shape& solid,
    const ShapeIndexedMap& faceMap,
    const TopoDS_Face& face,
    double radiusChange,
    TopologyHistory* history) {
    const CylinderWall wall = CollectCylinderWall(faceMap, face);
    const double newRadius = wall.radius + radiusChange;
    if (newRadius <= kEps) {
        return Result<Shape>::Failure("OffsetFace: resulting cylinder radius must be positive");
    }
    const double height = wall.vMax - wall.vMin;
    const double fullArea = 2.0 * std::numbers::pi * wall.radius * height;
    if (std::abs(wall.area - fullArea) > 1.0e-6 * fullArea) {
        return Result<Shape>::Failure(
            "OffsetFace: only complete cylinders with flat ends can be resized, not fillets, "
            "partial cylinders, or walls crossed by other features");
    }

    const gp_Pnt base = wall.axis.Location().Translated(gp_Vec(wall.axis.Direction()) * wall.vMin);
    const gp_Ax2 ax2(base, wall.axis.Direction());
    const TopoDS_Shape oldCylinder = BRepPrimAPI_MakeCylinder(ax2, wall.radius, height).Shape();
    const TopoDS_Shape newCylinder = BRepPrimAPI_MakeCylinder(ax2, newRadius, height).Shape();
    TopologyTracker tracker(solid, history);
    for (TopExp_Explorer it(newCylinder, TopAbs_FACE); it.More(); it.Next()) {
        if (BRepAdaptor_Surface(TopoDS::Face(it.Current())).GetType() == GeomAbs_Cylinder) {
            for (const int index : wall.faceIndices) {
                tracker.SetFace(index, it.Current());
            }
        }
    }
    const bool grows = radiusChange > 0.0;
    const TopoDS_Shape ring = RunBoolean<BRepAlgoAPI_Cut>(
        grows ? newCylinder : oldCylinder, grows ? oldCylinder : newCylinder, &tracker);
    if (ring.IsNull()) {
        return Result<Shape>::Failure("OffsetFace: failed to build the ring between the radii");
    }

    const bool addsMaterial = wall.isHole != grows;
    const TopoDS_Shape resized = addsMaterial
                                     ? RunBoolean<BRepAlgoAPI_Fuse>(solid, ring, &tracker)
                                     : RunBoolean<BRepAlgoAPI_Cut>(solid, ring, &tracker);
    if (resized.IsNull()) {
        return Result<Shape>::Failure("OffsetFace: boolean failed");
    }
    if (CountSolids(resized) == 0) {
        return Result<Shape>::Failure("OffsetFace: the new radius leaves no solid");
    }
    return tracker.Finish(CheckResult("OffsetFace", UnifyFaces(resized, tracker)));
}

/// Distance from `origin` that is certain to pass through all of `shape`.
double ThroughDepth(const TopoDS_Shape& shape, const Vec3& origin) {
    const BoundingBox box = ComputeBoundsForShape(shape);
    const double dx = std::max(std::abs(box.min.x - origin.x), std::abs(box.max.x - origin.x));
    const double dy = std::max(std::abs(box.min.y - origin.y), std::abs(box.max.y - origin.y));
    const double dz = std::max(std::abs(box.min.z - origin.z), std::abs(box.max.z - origin.z));
    return std::sqrt(dx * dx + dy * dy + dz * dz) + 1.0;
}

} // namespace

BoundingBox BoundsOf(const TopoDS_Shape& shape) {
    return ComputeBoundsForShape(shape);
}

Shape::Shape(std::shared_ptr<const ShapeImpl> impl) noexcept
    : impl_(std::move(impl)) {}

bool Shape::IsNull() const noexcept {
    return !impl_ || impl_->shape.IsNull();
}

const TopoDS_Shape& OcctShape(const Shape& shape) noexcept {
    return UnwrapShape(shape);
}

Shape FromOcctShape(const TopoDS_Shape& shape) {
    return shape.IsNull() ? Shape() : WrapShape(shape);
}

Result<Shape> KernelAdapter::MakeRectangleFace(double width, double height, const Plane3& plane) {
    if (width <= kEps || height <= kEps) {
        return Result<Shape>::Failure("MakeRectangleFace: width and height must be positive");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(plane, ax2)) {
        return Result<Shape>::Failure("MakeRectangleFace: invalid plane definition");
    }
    try {
        const gp_Pnt origin = ax2.Location();
        const gp_Vec vx(ax2.XDirection());
        const gp_Vec vy(ax2.YDirection());

        const gp_Pnt p0 = origin;
        const gp_Pnt p1 = origin.Translated(vx * width);
        const gp_Pnt p2 = p1.Translated(vy * height);
        const gp_Pnt p3 = origin.Translated(vy * height);

        BRepBuilderAPI_MakeWire wireBuilder;
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p0, p1).Edge());
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p1, p2).Edge());
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p2, p3).Edge());
        wireBuilder.Add(BRepBuilderAPI_MakeEdge(p3, p0).Edge());
        if (!wireBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeRectangleFace: failed to construct closed wire");
        }
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(ax2), wireBuilder.Wire(), true);
        if (!faceBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeRectangleFace: failed to construct planar face");
        }
        return CheckResult("MakeRectangleFace", faceBuilder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeRectangleFace", ex));
    }
}

Result<Shape> KernelAdapter::MakeCircleFace(double radius, const Plane3& plane) {
    if (radius <= kEps) {
        return Result<Shape>::Failure("MakeCircleFace: radius must be positive");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(plane, ax2)) {
        return Result<Shape>::Failure("MakeCircleFace: invalid plane definition");
    }
    try {
        const gp_Circ circ(ax2, radius);
        const TopoDS_Edge edge = BRepBuilderAPI_MakeEdge(circ).Edge();
        const TopoDS_Wire wire = BRepBuilderAPI_MakeWire(edge).Wire();
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(ax2), wire, true);
        if (!faceBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeCircleFace: failed to construct face");
        }
        return CheckResult("MakeCircleFace", faceBuilder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeCircleFace", ex));
    }
}

Result<Shape> KernelAdapter::MakePolygonFace(const std::vector<Vec2>& points, const Plane3& plane) {
    if (points.size() < 3) {
        return Result<Shape>::Failure("MakePolygonFace: at least 3 points are required");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(plane, ax2)) {
        return Result<Shape>::Failure("MakePolygonFace: invalid plane definition");
    }
    try {
        const gp_Pnt origin = ax2.Location();
        const gp_Vec vx(ax2.XDirection());
        const gp_Vec vy(ax2.YDirection());

        BRepBuilderAPI_MakeWire wireBuilder;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Vec2& a = points[i];
            const Vec2& b = points[(i + 1) % points.size()];
            const gp_Pnt pa = origin.Translated(vx * a.u + vy * a.v);
            const gp_Pnt pb = origin.Translated(vx * b.u + vy * b.v);
            if (pa.Distance(pb) <= kEps) {
                return Result<Shape>::Failure("MakePolygonFace: duplicate consecutive vertices");
            }
            wireBuilder.Add(BRepBuilderAPI_MakeEdge(pa, pb).Edge());
        }
        if (!wireBuilder.IsDone()) {
            return Result<Shape>::Failure("MakePolygonFace: failed to construct closed wire");
        }
        BRepBuilderAPI_MakeFace faceBuilder(gp_Pln(ax2), wireBuilder.Wire(), true);
        if (!faceBuilder.IsDone()) {
            return Result<Shape>::Failure("MakePolygonFace: failed to construct planar face");
        }
        return CheckResult("MakePolygonFace", faceBuilder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakePolygonFace", ex));
    }
}

Result<Shape> KernelAdapter::MakeWireFromPoints(const std::vector<Vec3>& points, bool closed) {
    if (points.size() < 2) {
        return Result<Shape>::Failure("MakeWireFromPoints: at least 2 points are required");
    }
    try {
        BRepBuilderAPI_MakeWire wireBuilder;
        const std::size_t segCount = closed ? points.size() : (points.size() - 1);
        for (std::size_t i = 0; i < segCount; ++i) {
            const gp_Pnt pa = ToPnt(points[i]);
            const gp_Pnt pb = ToPnt(points[(i + 1) % points.size()]);
            if (pa.Distance(pb) <= kEps) {
                return Result<Shape>::Failure("MakeWireFromPoints: degenerate segment length");
            }
            wireBuilder.Add(BRepBuilderAPI_MakeEdge(pa, pb).Edge());
        }
        if (!wireBuilder.IsDone()) {
            return Result<Shape>::Failure("MakeWireFromPoints: failed to build wire");
        }
        return CheckResult("MakeWireFromPoints", wireBuilder.Wire());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeWireFromPoints", ex));
    }
}

Result<Shape> KernelAdapter::MakeBox(double dx, double dy, double dz, const Vec3& origin) {
    if (dx <= kEps || dy <= kEps || dz <= kEps) {
        return Result<Shape>::Failure("MakeBox: dimensions (dx, dy, dz) must be positive");
    }
    try {
        BRepPrimAPI_MakeBox builder(ToPnt(origin), dx, dy, dz);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeBox: OCCT builder failed");
        }
        return CheckResult("MakeBox", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeBox", ex));
    }
}

Result<Shape> KernelAdapter::MakeCylinder(double radius, double height, const Axis3& axis) {
    if (radius <= kEps || height <= kEps) {
        return Result<Shape>::Failure("MakeCylinder: radius and height must be positive");
    }
    gp_Ax2 ax2;
    if (!MakeAx2FromAxis(axis, ax2)) {
        return Result<Shape>::Failure("MakeCylinder: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeCylinder builder(ax2, radius, height);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeCylinder: OCCT builder failed");
        }
        return CheckResult("MakeCylinder", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeCylinder", ex));
    }
}

Result<Shape> KernelAdapter::MakeSphere(double radius, const Vec3& center) {
    if (radius <= kEps) {
        return Result<Shape>::Failure("MakeSphere: radius must be positive");
    }
    try {
        BRepPrimAPI_MakeSphere builder(ToPnt(center), radius);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeSphere: OCCT builder failed");
        }
        return CheckResult("MakeSphere", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeSphere", ex));
    }
}

Result<Shape> KernelAdapter::MakeCone(
    double radiusBottom,
    double radiusTop,
    double height,
    const Axis3& axis) {
    if (radiusBottom < 0.0 || radiusTop < 0.0 || (radiusBottom <= kEps && radiusTop <= kEps) ||
        height <= kEps) {
        return Result<Shape>::Failure("MakeCone: invalid radii or height");
    }
    gp_Ax2 ax2;
    if (!MakeAx2FromAxis(axis, ax2)) {
        return Result<Shape>::Failure("MakeCone: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeCone builder(ax2, radiusBottom, radiusTop, height);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeCone: OCCT builder failed");
        }
        return CheckResult("MakeCone", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeCone", ex));
    }
}

Result<Shape> KernelAdapter::MakeTorus(double majorRadius, double minorRadius, const Axis3& axis) {
    if (majorRadius <= kEps || minorRadius <= kEps || minorRadius >= majorRadius) {
        return Result<Shape>::Failure(
            "MakeTorus: require majorRadius > minorRadius > 0");
    }
    gp_Ax2 ax2;
    if (!MakeAx2FromAxis(axis, ax2)) {
        return Result<Shape>::Failure("MakeTorus: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeTorus builder(ax2, majorRadius, minorRadius);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("MakeTorus: OCCT builder failed");
        }
        return CheckResult("MakeTorus", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeTorus", ex));
    }
}

Result<Shape> KernelAdapter::Extrude(const Shape& profileFace, const Vec3& direction, double distance) {
    if (profileFace.IsNull()) {
        return Result<Shape>::Failure("Extrude: profile shape is null");
    }
    if (std::abs(distance) <= kEps) {
        return Result<Shape>::Failure("Extrude: distance must be non-zero");
    }
    Vec3 dir{};
    if (!NormalizeVec(direction, dir)) {
        return Result<Shape>::Failure("Extrude: direction vector must be non-zero");
    }
    try {
        const gp_Vec vec(dir.x * distance, dir.y * distance, dir.z * distance);
        BRepPrimAPI_MakePrism builder(UnwrapShape(profileFace), vec, true);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Extrude: BRepPrimAPI_MakePrism failed");
        }
        return CheckResult("Extrude", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Extrude", ex));
    }
}

Result<Shape> KernelAdapter::Revolve(const Shape& profileFace, const Axis3& axis, double angleRadians) {
    if (profileFace.IsNull()) {
        return Result<Shape>::Failure("Revolve: profile shape is null");
    }
    if (std::abs(angleRadians) <= kEps) {
        return Result<Shape>::Failure("Revolve: angle must be non-zero");
    }
    gp_Ax1 ax1;
    if (!MakeAx1(axis, ax1)) {
        return Result<Shape>::Failure("Revolve: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeRevol builder(UnwrapShape(profileFace), ax1, angleRadians, true);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Revolve: BRepPrimAPI_MakeRevol failed");
        }
        return CheckResult("Revolve", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Revolve", ex));
    }
}

Result<Shape> KernelAdapter::Loft(const std::vector<Shape>& sections, bool solid, bool ruled) {
    if (sections.size() < 2) {
        return Result<Shape>::Failure("Loft: at least 2 cross-sections are required");
    }
    try {
        BRepOffsetAPI_ThruSections builder(solid, ruled);
        for (const Shape& sec : sections) {
            const TopoDS_Shape& s = UnwrapShape(sec);
            if (s.IsNull()) {
                return Result<Shape>::Failure("Loft: section shape is null");
            }
            if (s.ShapeType() == TopAbs_WIRE) {
                builder.AddWire(TopoDS::Wire(s));
            } else if (s.ShapeType() == TopAbs_FACE) {
                const TopoDS_Wire outerWire = BRepTools::OuterWire(TopoDS::Face(s));
                builder.AddWire(outerWire);
            } else {
                TopExp_Explorer exp(s, TopAbs_WIRE);
                if (!exp.More()) {
                    return Result<Shape>::Failure("Loft: section must be a wire or face");
                }
                builder.AddWire(TopoDS::Wire(exp.Current()));
            }
        }
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Loft: BRepOffsetAPI_ThruSections failed");
        }
        return CheckResult("Loft", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Loft", ex));
    }
}

Result<Shape> KernelAdapter::Sweep(const Shape& profileFace, const Shape& spineWire) {
    if (profileFace.IsNull() || spineWire.IsNull()) {
        return Result<Shape>::Failure("Sweep: profile and spine must not be null");
    }
    try {
        const TopoDS_Shape& spineShape = UnwrapShape(spineWire);
        TopoDS_Wire wire;
        if (spineShape.ShapeType() == TopAbs_WIRE) {
            wire = TopoDS::Wire(spineShape);
        } else {
            TopExp_Explorer exp(spineShape, TopAbs_WIRE);
            if (!exp.More()) {
                return Result<Shape>::Failure("Sweep: spine must be a wire");
            }
            wire = TopoDS::Wire(exp.Current());
        }
        BRepOffsetAPI_MakePipe builder(wire, UnwrapShape(profileFace));
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Sweep: BRepOffsetAPI_MakePipe failed");
        }
        return CheckResult("Sweep", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Sweep", ex));
    }
}

Result<Shape> KernelAdapter::Boolean(
    const Shape& lhs,
    const Shape& rhs,
    BooleanOp op,
    TopologyHistory* history) {
    if (lhs.IsNull() || rhs.IsNull()) {
        return Result<Shape>::Failure("Boolean: operands must not be null");
    }
    try {
        TopologyTracker tracker(UnwrapShape(lhs), history);
        TopoDS_Shape result;
        const char* opName = "Boolean";
        switch (op) {
        case BooleanOp::Fuse: {
            opName = "Boolean(Fuse)";
            result = RunBoolean<BRepAlgoAPI_Fuse>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker);
            if (result.IsNull()) {
                return Result<Shape>::Failure("Boolean(Fuse): OCCT algorithm failed");
            }
            break;
        }
        case BooleanOp::Cut: {
            opName = "Boolean(Cut)";
            result = RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker);
            if (result.IsNull()) {
                return Result<Shape>::Failure("Boolean(Cut): OCCT algorithm failed");
            }
            break;
        }
        case BooleanOp::Common: {
            opName = "Boolean(Common)";
            result = RunBoolean<BRepAlgoAPI_Common>(UnwrapShape(lhs), UnwrapShape(rhs), &tracker);
            if (result.IsNull()) {
                return Result<Shape>::Failure("Boolean(Common): OCCT algorithm failed");
            }
            break;
        }
        }
        return tracker.Finish(CheckResult(opName, result));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Boolean", ex));
    }
}

namespace {

/// A radius at a place between 0, where the edge starts, and 1.
struct RadiusAt {
    double place = 0.0;
    double radius = 0.0;
};

/// The radii that make a rounded edge `chord` wide. More than one where the angle of the faces changes.
/// Empty for an edge without an angle.
std::vector<RadiusAt> RadiiForChord(const TopoDS_Shape& solid, const TopoDS_Edge& edge, double chord) {
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, neighbours);
    const ShapeList* faces = neighbours.Seek(edge);
    if (faces == nullptr || faces->Extent() != 2) {
        return {};
    }
    double first = 0.0;
    double last = 0.0;
    BRep_Tool::Range(edge, first, last);
    std::vector<RadiusAt> radii;
    constexpr int kPieces = 12;
    for (int i = 0; i <= kPieces; ++i) {
        const double at = first + (last - first) * i / kPieces;
        std::array<gp_Vec, 2> normals;
        std::size_t next = 0;
        for (const TopoDS_Shape& shape : *faces) {
            const TopoDS_Face face = TopoDS::Face(shape);
            double from = 0.0;
            double to = 0.0;
            const auto line = BRep_Tool::CurveOnSurface(edge, face, from, to);
            if (line.IsNull()) {
                return {};
            }
            const gp_Pnt2d place = line->Value(at);
            gp_Pnt point;
            gp_Vec u;
            gp_Vec v;
            BRepAdaptor_Surface(face).D1(place.X(), place.Y(), point, u, v);
            gp_Vec normal = u.Crossed(v);
            if (normal.Magnitude() < 1.0e-12) {
                return {};
            }
            normals[next++] = face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal;
        }
        const double turn = normals[0].Angle(normals[1]);
        if (turn < 0.01) {
            return {};
        }
        radii.push_back({static_cast<double>(i) / kPieces, 0.5 * chord / std::sin(0.5 * turn)});
    }
    const auto [least, most] = std::minmax_element(radii.begin(), radii.end(),
                                                   [](const auto& a, const auto& b) { return a.radius < b.radius; });
    if (most->radius - least->radius < 1.0e-6 * most->radius) {
        return {radii.front()};
    }
    return radii;
}

/// Builds a fillet or a chamfer. False when Open CASCADE cannot do it, in whatever way it says so.
bool CanBuild(BRepBuilderAPI_MakeShape& maker) {
    try {
        GuardLibrary([&maker] { maker.Build(); });
    } catch (const Standard_Failure&) {
        return false;
    }
    return maker.IsDone();
}

void AddRadii(BRepFilletAPI_MakeFillet& fillet, const TopoDS_Edge& edge, const std::vector<RadiusAt>& radii) {
    if (radii.size() == 1) {
        fillet.Add(radii.front().radius, edge);
        return;
    }
    NCollection_Array1<gp_Pnt2d> law(1, static_cast<int>(radii.size()));
    for (std::size_t i = 0; i < radii.size(); ++i) {
        law.SetValue(static_cast<int>(i) + 1, gp_Pnt2d(radii[i].place, radii[i].radius));
    }
    fillet.Add(law, edge);
}

} // namespace

Result<Shape> KernelAdapter::FilletEdges(
    const Shape& solid,
    const std::vector<int>& edgeIndices,
    double radius,
    TopologyHistory* history) {
    return FilletEdges(solid, FilletSpec{edgeIndices, radius}, history);
}

Result<Shape> KernelAdapter::ChamferEdges(
    const Shape& solid,
    const std::vector<int>& edgeIndices,
    double distance,
    TopologyHistory* history) {
    return ChamferEdges(solid, ChamferSpec{edgeIndices, distance}, history);
}

Result<Shape> KernelAdapter::FilletEdges(
    const Shape& solid,
    const FilletSpec& spec,
    TopologyHistory* history) {
    const std::vector<int>& edgeIndices = spec.edgeIndices;
    const double radius = spec.radius;
    const char* const kNoRoom = "These edges cannot be rounded with this radius. A face beside them may be too narrow for it. Try a smaller one";
    if (solid.IsNull()) {
        return Result<Shape>::Failure("FilletEdges: input solid is null");
    }
    if (radius <= kEps || spec.endRadius < 0.0 || spec.middleRadius < 0.0) {
        return Result<Shape>::Failure("FilletEdges: radius must be strictly positive");
    }
    if (edgeIndices.empty()) {
        return Result<Shape>::Failure("FilletEdges: no edges specified");
    }
    try {
        ShapeIndexedMap edgeMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_EDGE, edgeMap);

        BRepFilletAPI_MakeFillet fillet(UnwrapShape(solid));
        for (std::size_t i = 0; i < edgeIndices.size(); ++i) {
            const int idx = edgeIndices[i];
            if (idx < 0 || idx >= edgeMap.Extent()) {
                return Result<Shape>::Failure(
                    "FilletEdges: edge index out of range (" + std::to_string(idx) + ")");
            }
            const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(idx + 1));
            if (i < spec.ownRadii.size() && spec.ownRadii[i] > kEps) {
                fillet.Add(spec.ownRadii[i], edge);
            } else if (spec.isChord) {
                const auto radii = RadiiForChord(UnwrapShape(solid), edge, radius);
                if (radii.empty()) {
                    return Result<Shape>::Failure("Select edges where two faces meet at an angle");
                }
                AddRadii(fillet, edge, radii);
            } else if (spec.middleRadius > kEps) {
                if (spec.middleAt < 0.01 || spec.middleAt > 0.99) {
                    return Result<Shape>::Failure("The place of the middle radius must lie between the ends of the edge");
                }
                const double end = spec.endRadius > kEps ? spec.endRadius : radius;
                const double first = spec.flipped ? end : radius;
                const double last = spec.flipped ? radius : end;
                AddRadii(fillet, edge, {{0.0, first}, {spec.flipped ? 1.0 - spec.middleAt : spec.middleAt, spec.middleRadius}, {1.0, last}});
            } else if (spec.endRadius <= kEps) {
                fillet.Add(radius, edge);
            } else if (spec.flipped) {
                fillet.Add(spec.endRadius, radius, edge);
            } else {
                fillet.Add(radius, spec.endRadius, edge);
            }
        }
        if (!CanBuild(fillet)) {
            return Result<Shape>::Failure(kNoRoom);
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        ShapeList arguments;
        arguments.Append(UnwrapShape(solid));
        tracker.Apply(arguments, fillet);
        const auto rounded = CheckResult("FilletEdges", fillet.Shape());
        return rounded ? tracker.Finish(rounded) : Result<Shape>::Failure(kNoRoom);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("FilletEdges", ex));
    }
}

namespace {

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

/// A chamfer on a piece of one straight edge. What the chamfer of the whole edge takes away is cut off
/// square at the ends of the piece.
Result<Shape> ChamferPart(const Shape& solid, const ChamferSpec& spec, TopologyHistory* history) {
    using Out = Result<Shape>;
    const auto all = KernelAdapter::EnumerateEdges(solid);
    if (spec.edgeIndices.size() != 1 || spec.edgeIndices[0] < 0 || spec.edgeIndices[0] >= static_cast<int>(all.size()) ||
        all[static_cast<std::size_t>(spec.edgeIndices[0])].curveType != EdgeCurveType::Line) {
        return Out::Failure("A chamfer on a part of an edge needs one straight edge");
    }
    const EdgeInfo& edge = all[static_cast<std::size_t>(spec.edgeIndices[0])];
    if (spec.partStart < 0.0 || spec.partStart + spec.partLength > edge.length + 1.0e-6) {
        return Out::Failure("The edge is shorter than that");
    }
    ChamferSpec whole;
    whole.edgeIndices.push_back(spec.edgeIndices[0]);
    whole.distance = spec.distance;
    whole.secondDistance = spec.secondDistance;
    whole.angleDegrees = spec.angleDegrees;
    whole.flipped = spec.flipped;
    const auto full = KernelAdapter::ChamferEdges(solid, whole);
    // In a corner that goes inwards, a chamfer adds material.
    const bool adds = full && VolumeOf(UnwrapShape(full.value)) > VolumeOf(UnwrapShape(solid));
    const auto taken = !full  ? full
                       : adds ? KernelAdapter::Boolean(full.value, solid, BooleanOp::Cut)
                              : KernelAdapter::Boolean(solid, full.value, BooleanOp::Cut);
    if (!taken) {
        return taken;
    }
    try {
        const Vec3& from = spec.partFromEnd ? edge.end : edge.start;
        const Vec3& to = spec.partFromEnd ? edge.start : edge.end;
        const gp_Dir along(to.x - from.x, to.y - from.y, to.z - from.z);
        const gp_Pnt start = gp_Pnt(from.x, from.y, from.z).Translated(gp_Vec(along) * spec.partStart);
        const double reach = 100.0 * (spec.distance + spec.secondDistance) + edge.length;
        const Shape piece = WrapShape(BRepPrimAPI_MakeCylinder(gp_Ax2(start, along), reach, spec.partLength).Shape());
        const auto cutter = KernelAdapter::Boolean(taken.value, piece, BooleanOp::Common);
        return cutter ? KernelAdapter::Boolean(solid, cutter.value, adds ? BooleanOp::Fuse : BooleanOp::Cut, history) : cutter;
    } catch (const Standard_Failure& ex) {
        return Out::Failure(FormatFailure("ChamferEdges", ex));
    }
}

} // namespace

Result<Shape> KernelAdapter::ChamferEdges(
    const Shape& solid,
    const ChamferSpec& spec,
    TopologyHistory* history) {
    const std::vector<int>& edgeIndices = spec.edgeIndices;
    const double distance = spec.distance;
    if (solid.IsNull()) {
        return Result<Shape>::Failure("ChamferEdges: input solid is null");
    }
    if (spec.partLength > 0.0) {
        return ChamferPart(solid, spec, history);
    }
    if (spec.secondDistance < 0.0 || spec.angleDegrees < 0.0 || spec.angleDegrees >= 90.0) {
        return Result<Shape>::Failure("The chamfer angle must be less than 90 degrees, and no size negative");
    }
    if (distance <= kEps) {
        return Result<Shape>::Failure("ChamferEdges: distance must be strictly positive");
    }
    if (edgeIndices.empty()) {
        return Result<Shape>::Failure("ChamferEdges: no edges specified");
    }
    try {
        ShapeIndexedMap edgeMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_EDGE, edgeMap);

        NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
        TopExp::MapShapesAndAncestors(UnwrapShape(solid), TopAbs_EDGE, TopAbs_FACE, neighbours);
        BRepFilletAPI_MakeChamfer chamfer(UnwrapShape(solid));
        for (int idx : edgeIndices) {
            if (idx < 0 || idx >= edgeMap.Extent()) {
                return Result<Shape>::Failure(
                    "ChamferEdges: edge index out of range (" + std::to_string(idx) + ")");
            }
            const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(idx + 1));
            if (spec.secondDistance <= kEps && spec.angleDegrees <= kEps) {
                chamfer.Add(distance, edge);
                continue;
            }
            const ShapeList& faces = neighbours.FindFromKey(edge);
            const TopoDS_Face face = TopoDS::Face(spec.flipped ? faces.Last() : faces.First());
            if (spec.angleDegrees > kEps) {
                chamfer.AddDA(distance, spec.angleDegrees * 3.14159265358979323846 / 180.0, edge, face);
            } else {
                chamfer.Add(distance, spec.secondDistance, edge, face);
            }
        }
        if (!CanBuild(chamfer)) {
            return Result<Shape>::Failure(
                "ChamferEdges: failed to build chamfer with distance " + std::to_string(distance));
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        ShapeList arguments;
        arguments.Append(UnwrapShape(solid));
        tracker.Apply(arguments, chamfer);
        return tracker.Finish(CheckResult("ChamferEdges", chamfer.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ChamferEdges", ex));
    }
}

Result<Shape> KernelAdapter::PushPullFace(
    const Shape& solid,
    int faceIndex,
    double offsetDistance,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("PushPullFace: input solid is null");
    }
    if (std::abs(offsetDistance) <= kEps) {
        TopologyTracker tracker(UnwrapShape(solid), history);
        return tracker.Finish(CheckResult(
            "PushPullFace", WorkingCopy(UnwrapShape(solid), &tracker)));
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure(
                "PushPullFace: face index out of range (" + std::to_string(faceIndex) + ")");
        }
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        TopologyTracker tracker(UnwrapShape(solid), history);
        BRepAdaptor_Surface surf(face);
        if (surf.GetType() != GeomAbs_Plane) {
            // Non-planar fallback via BRepOffsetAPI_MakeOffsetShape on the face.
            BRepOffsetAPI_MakeOffsetShape offsetBuilder;
            GuardLibrary([&] { offsetBuilder.PerformByJoin(face, offsetDistance, 1.0e-4); });
            if (!offsetBuilder.IsDone()) {
                return Result<Shape>::Failure(
                    "PushPullFace: non-planar offset failed for face index " +
                    std::to_string(faceIndex));
            }
            BRepTools_ReShape reshape;
            reshape.Replace(face, offsetBuilder.Shape());
            const TopoDS_Shape reshaped = reshape.Apply(UnwrapShape(solid));
            tracker.Apply(*reshape.History());
            return tracker.Finish(CheckResult("PushPullFace(ReShape)", reshaped));
        }

        // Compute outward unit normal accounting for face orientation.
        gp_Dir nDir = surf.Plane().Axis().Direction();
        if (face.Orientation() == TopAbs_REVERSED) {
            nDir.Reverse();
        }
        const gp_Vec offsetVec(nDir.X() * offsetDistance,
                               nDir.Y() * offsetDistance,
                               nDir.Z() * offsetDistance);

        // Extrude the face along its outward normal (push = fuse, pull = cut).
        BRepPrimAPI_MakePrism prism(WorkingCopy(face), offsetVec, true);
        prism.Build();
        if (!prism.IsDone()) {
            return Result<Shape>::Failure("PushPullFace: failed to extrude face delta");
        }

        tracker.SetFace(faceIndex, prism.LastShape()); // The far end of the prism
        TopoDS_Shape combined;
        if (offsetDistance > 0.0) {
            combined = RunBoolean<BRepAlgoAPI_Fuse>(UnwrapShape(solid), prism.Shape(), &tracker);
            if (combined.IsNull()) {
                return Result<Shape>::Failure("PushPullFace: fuse failed");
            }
        } else {
            combined = RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(solid), prism.Shape(), &tracker);
            if (combined.IsNull()) {
                return Result<Shape>::Failure("PushPullFace: cut failed");
            }
        }

        // Unify coplanar adjacent faces created by the prism boolean so topology stays clean.
        return tracker.Finish(CheckResult("PushPullFace", UnifyFaces(combined, tracker)));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PushPullFace", ex));
    }
}

Result<Shape> KernelAdapter::ReplaceFace(
    const Shape& shape,
    int faceIndex,
    const Shape& replacementFace) {
    if (shape.IsNull() || replacementFace.IsNull()) {
        return Result<Shape>::Failure("ReplaceFace: input shape and replacement must not be null");
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("ReplaceFace: face index out of range");
        }
        const TopoDS_Shape oldFace = faceMap.FindKey(faceIndex + 1);
        BRepTools_ReShape reshape;
        reshape.Replace(oldFace, UnwrapShape(replacementFace));
        const TopoDS_Shape updated = reshape.Apply(UnwrapShape(shape));
        return CheckResult("ReplaceFace", updated);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ReplaceFace", ex));
    }
}

namespace {

/// True when the faces run into each other smoothly at every edge that two of them share.
bool RunsSmoothly(const TopoDS_Shape& faces) {
    constexpr double kSmooth = 0.02; // Radians, about one degree
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(faces, TopAbs_EDGE, TopAbs_FACE, neighbours);
    for (int i = 1; i <= neighbours.Extent(); ++i) {
        const ShapeList& both = neighbours(i);
        const TopoDS_Edge& edge = TopoDS::Edge(neighbours.FindKey(i));
        if (both.Extent() != 2 || BRep_Tool::Degenerated(edge)) {
            continue;
        }
        std::vector<gp_Vec> normals;
        for (const TopoDS_Shape& shape : both) {
            const TopoDS_Face& face = TopoDS::Face(shape);
            double first = 0.0;
            double last = 0.0;
            const auto curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
            if (curve.IsNull()) {
                return false;
            }
            const gp_Pnt2d at = curve->Value(0.5 * (first + last));
            gp_Pnt point;
            gp_Vec along;
            gp_Vec across;
            BRepAdaptor_Surface(face).D1(at.X(), at.Y(), point, along, across);
            gp_Vec normal = along.Crossed(across);
            if (normal.Magnitude() < gp::Resolution()) {
                return false;
            }
            normals.push_back(face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal);
        }
        if (normals[0].Angle(normals[1]) > kSmooth) {
            return false;
        }
    }
    return true;
}

constexpr const char* kNoWalls =
    "These walls cannot be made on this body. Try another thickness or other faces. If the body has a modeled thread, "
    "use Shell before the thread is cut";

Result<Shape> Hollow(const Shape& solid, const std::vector<int>& openFaceIndices, double thickness, TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("HollowSolid: input solid is null");
    }
    if (std::abs(thickness) <= kEps) {
        return Result<Shape>::Failure("HollowSolid: thickness must be non-zero");
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);

        ShapeList facesToRemove;
        ShapeIndexedMap open;
        for (int idx : openFaceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            facesToRemove.Append(faceMap.FindKey(idx + 1));
            open.Add(faceMap.FindKey(idx + 1));
        }
        if (open.Extent() == faceMap.Extent()) {
            return Result<Shape>::Failure("Every face is open, so no wall is left. Leave at least one face closed");
        }

        // Walls that meet in rounded edges crash the library for some bodies. Sharp edges can work there.
        BRepOffsetAPI_MakeThickSolid builder;
        const auto build = [&](GeomAbs_JoinType join) {
            try {
                GuardLibrary([&] {
                    builder.MakeThickSolidByJoin(UnwrapShape(solid), facesToRemove, thickness, 1.0e-4, BRepOffset_Skin, false, false, join);
                    builder.Build();
                });
            } catch (const Standard_Failure&) {
                return false;
            }
            return true;
        };
        if (!build(GeomAbs_Arc)) {
            builder = {};
            if (!build(GeomAbs_Intersection)) {
                return Result<Shape>::Failure(kNoWalls);
            }
        }
        if (!builder.IsDone()) {
            return Result<Shape>::Failure(kNoWalls);
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        const double before = VolumeOf(UnwrapShape(solid));
        const double after = VolumeOf(builder.Shape());
        // Walls inside the body cannot hold more than the body itself, but the library makes such ones.
        if (thickness < 0.0 && (after <= 0.0 || after > before * (1.0 + 1.0e-9))) {
            return Result<Shape>::Failure(kNoWalls);
        }
        if (std::abs(after - before) > 1.0e-9 * before) {
            const auto walls = CheckResult("HollowSolid", builder.Shape());
            return walls ? tracker.Finish(walls) : Result<Shape>::Failure(kNoWalls);
        }
        // Open CASCADE gives the solid back as it was when an open face runs smoothly into the faces
        // around it. The faces that stay can be thickened instead, as long as they have no sharp edge.
        TopoDS_Shell stays;
        BRep_Builder shells;
        shells.MakeShell(stays);
        for (TopExp_Explorer face(UnwrapShape(solid), TopAbs_FACE); face.More(); face.Next()) {
            const bool opens = std::any_of(facesToRemove.begin(), facesToRemove.end(),
                                           [&](const TopoDS_Shape& opened) { return opened.IsSame(face.Current()); });
            if (!opens) {
                shells.Add(stays, face.Current());
            }
        }
        if (!RunsSmoothly(stays)) {
            return Result<Shape>::Failure("This body cannot be hollowed out at these faces. Open a whole flat side, or round its sharp edges "
                                          "first. If the body has a modeled thread, use Shell before the thread is cut");
        }
        const auto thick = KernelAdapter::ThickenSurface(WrapShape(stays), thickness);
        return thick ? tracker.Finish(thick) : thick;
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("HollowSolid", ex));
    }
}

} // namespace

Result<Shape> KernelAdapter::HollowSolid(
    const Shape& solid,
    const std::vector<int>& openFaceIndices,
    double thickness,
    TopologyHistory* history) {
    auto made = Hollow(solid, openFaceIndices, thickness, history);
    if (made || solid.IsNull() || thickness >= -kEps) {
        return made;
    }
    // When thin walls work at these faces, only the thickness is wrong.
    const auto box = ComputeBoundingBox(solid);
    const double thin = box ? 0.01 * std::min({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()}) : 0.0;
    if (thin > kEps && thin < -thickness && Hollow(solid, openFaceIndices, -thin, nullptr)) {
        return Result<Shape>::Failure("The wall is too thick for this body, so no room is left inside. Enter a thinner wall");
    }
    return made;
}

Result<Shape> KernelAdapter::HollowSolid(const Shape& solid, const HollowSpec& spec, TopologyHistory* history) {
    if (spec.inside < 0.0 || spec.outside < 0.0 || spec.inside + spec.outside <= kEps) {
        return Result<Shape>::Failure("The walls need a thickness");
    }
    if (spec.inside > kEps && spec.outside > kEps) {
        if (!spec.otherFaces.empty()) {
            return Result<Shape>::Failure("Walls to both sides have the same thickness everywhere");
        }
        TopologyHistory first;
        TopologyHistory joined;
        const auto inner = HollowSolid(solid, spec.openFaces, -spec.inside, &first);
        const auto outer = inner ? HollowSolid(solid, spec.openFaces, spec.outside) : inner;
        const auto both = outer ? Boolean(inner.value, outer.value, BooleanOp::Fuse, &joined) : outer;
        if (both && history) {
            *history = JoinHistories(first, joined);
        }
        return both;
    }
    const double thickness = spec.inside > kEps ? -spec.inside : spec.outside;
    if (spec.otherFaces.empty()) {
        return HollowSolid(solid, spec.openFaces, thickness, history);
    }
    if (solid.IsNull() || spec.otherThickness <= kEps) {
        return Result<Shape>::Failure("The walls need a thickness");
    }
    try {
        const TopoDS_Shape& body = UnwrapShape(solid);
        ShapeIndexedMap faces;
        TopExp::MapShapes(body, TopAbs_FACE, faces);
        BRepOffset_MakeOffset builder;
        builder.Initialize(body, thickness, 1.0e-4, BRepOffset_Skin, false, false, GeomAbs_Arc, true);
        for (const int index : spec.openFaces) {
            if (index < 0 || index >= faces.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            builder.AddFace(TopoDS::Face(faces.FindKey(index + 1)));
        }
        for (const int index : spec.otherFaces) {
            if (index < 0 || index >= faces.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            if (std::find(spec.openFaces.begin(), spec.openFaces.end(), index) != spec.openFaces.end()) {
                return Result<Shape>::Failure("An open face has no wall. Take it out of one of the two lists");
            }
            builder.SetOffsetOnFace(TopoDS::Face(faces.FindKey(index + 1)), thickness < 0.0 ? -spec.otherThickness : spec.otherThickness);
        }
        try {
            GuardLibrary([&builder] { builder.MakeThickSolid(); });
        } catch (const Standard_Failure&) {
            return Result<Shape>::Failure(kNoWalls);
        }
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Walls of different thickness do not work at these faces. Choose whole flat sides");
        }
        TopologyTracker tracker(body, history);
        const double before = VolumeOf(body);
        if (std::abs(VolumeOf(builder.Shape()) - before) <= 1.0e-9 * before) {
            return Result<Shape>::Failure("Walls of different thickness do not work at these faces. Choose whole flat sides");
        }
        return tracker.Finish(CheckResult("HollowSolid", builder.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("HollowSolid", ex));
    }
}

Result<Shape> KernelAdapter::MakeShell(
    const Shape& solid,
    const std::vector<int>& openFaceIndices,
    double thickness,
    TopologyHistory* history) {
    return HollowSolid(solid, openFaceIndices, thickness, history);
}

namespace {

/// The material that a hole takes away.
Result<Shape> HoleCutter(const Shape& solid, const HoleSpec& spec) {
    if (spec.diameter <= kEps) {
        return Result<Shape>::Failure("MakeHole: diameter must be positive");
    }
    Vec3 dir{};
    if (!NormalizeVec(spec.axis.direction, dir)) {
        return Result<Shape>::Failure("MakeHole: invalid axis direction");
    }
    try {
        const double depth = spec.throughAll ? ThroughDepth(UnwrapShape(solid), spec.axis.origin)
                                              : std::max(spec.depth, 0.1);
        const double radius = spec.diameter * 0.5;
        gp_Ax2 ax2;
        if (!MakeAx2FromAxis({spec.axis.origin, dir}, ax2)) {
            return Result<Shape>::Failure("MakeHole: invalid hole axis");
        }

        // Primary bore cylinder
        TopoDS_Shape cutter;
        double endRadius = radius;
        if (spec.taperDepth > kEps) {
            const double cone = std::min(spec.taperDepth, depth);
            endRadius = radius - cone / 32.0;
            if (endRadius <= kEps) {
                return Result<Shape>::Failure("The hole is too deep for its taper");
            }
            cutter = BRepPrimAPI_MakeCone(ax2, radius, endRadius, cone).Shape();
            if (depth > cone + kEps) {
                const gp_Ax2 below = ax2.Translated(gp_Vec(ax2.Direction()) * cone);
                BRepAlgoAPI_Fuse f(cutter, BRepPrimAPI_MakeCylinder(below, endRadius, depth - cone).Shape());
                f.Build();
                if (!f.IsDone()) {
                    return Result<Shape>::Failure("The hole with a taper could not be made");
                }
                cutter = f.Shape();
            }
        } else {
            cutter = BRepPrimAPI_MakeCylinder(ax2, radius, depth).Shape();
        }

        // Counterbore recess
        if (spec.type == HoleType::Counterbore && spec.cboreDiameter > spec.diameter && spec.cboreDepth > kEps) {
            const TopoDS_Shape cbore =
                BRepPrimAPI_MakeCylinder(ax2, spec.cboreDiameter * 0.5, spec.cboreDepth).Shape();
            BRepAlgoAPI_Fuse f(cutter, cbore);
            f.Build();
            if (!f.IsDone()) {
                return Result<Shape>::Failure("The counterbore of the hole could not be made");
            }
            cutter = f.Shape();
        }

        // Countersink cone
        if (spec.type == HoleType::Countersink && spec.csinkDiameter > spec.diameter) {
            constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
            const double halfAng = std::max(10.0, std::min(80.0, spec.csinkAngleDeg * 0.5)) * kDegToRad;
            const double rTop = spec.csinkDiameter * 0.5;
            const double coneH = std::max(0.1, (rTop - radius) / std::tan(halfAng));
            const TopoDS_Shape csink = BRepPrimAPI_MakeCone(ax2, rTop, radius, coneH).Shape();
            BRepAlgoAPI_Fuse f(cutter, csink);
            f.Build();
            if (!f.IsDone()) {
                return Result<Shape>::Failure("The countersink of the hole could not be made");
            }
            cutter = f.Shape();
        }

        // Tip of the drill, below the full diameter
        if (!spec.throughAll && spec.pointAngleDeg > 0.0) {
            if (spec.pointAngleDeg < 10.0 || spec.pointAngleDeg >= 180.0) {
                return Result<Shape>::Failure("The drill point angle must be from 10 to 180 degrees");
            }
            constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
            const double tip = endRadius / std::tan(0.5 * spec.pointAngleDeg * kDegToRad);
            const gp_Ax2 bottom = ax2.Translated(gp_Vec(ax2.Direction()) * depth);
            BRepAlgoAPI_Fuse f(cutter, BRepPrimAPI_MakeCone(bottom, endRadius, 0.0, tip).Shape());
            f.Build();
            if (!f.IsDone()) {
                return Result<Shape>::Failure("MakeHole: the drill point failed");
            }
            cutter = f.Shape();
        }

        // Optional modeled ISO/ANSI thread relief grooves along the bore
        if (spec.modelThread && !spec.threadSpec.empty()) {
            const double pitch = 1.0;
            const int rings = std::min(6, std::max(1, static_cast<int>((depth * 0.5) / pitch)));
            for (int i = 1; i <= rings; ++i) {
                const Vec3 ringOrigin{
                    spec.axis.origin.x + dir.x * (i * pitch),
                    spec.axis.origin.y + dir.y * (i * pitch),
                    spec.axis.origin.z + dir.z * (i * pitch),
                };
                gp_Ax2 rAx;
                if (MakeAx2FromAxis({ringOrigin, dir}, rAx)) {
                    const TopoDS_Shape groove =
                        BRepPrimAPI_MakeCylinder(rAx, radius * 1.08, pitch * 0.45).Shape();
                    BRepAlgoAPI_Fuse f(cutter, groove);
                    f.Build();
                    if (!f.IsDone()) {
                        return Result<Shape>::Failure("The thread of the hole could not be made");
                    }
                    cutter = f.Shape();
                }
            }
        }

        return Result<Shape>::Success(WrapShape(cutter));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeHole", ex));
    }
}

} // namespace

Result<Shape> KernelAdapter::MakeHole(
    const Shape& solid,
    const HoleSpec& spec,
    TopologyHistory* history) {
    return MakeHoles(solid, {spec}, history);
}

Result<Shape> KernelAdapter::MakeHoles(
    const Shape& solid,
    const std::vector<HoleSpec>& specs,
    TopologyHistory* history,
    Shape* removed) {
    if (solid.IsNull() || specs.empty()) {
        return Result<Shape>::Failure("MakeHole: nothing to drill");
    }
    try {
        std::vector<Shape> cutters;
        for (const auto& spec : specs) {
            const auto cutter = HoleCutter(solid, spec);
            if (!cutter) {
                return cutter;
            }
            if (specs.size() > 1) {
                const auto touches = SolidsOverlap(solid, cutter.value);
                if (!touches || !touches.value) {
                    return Result<Shape>::Failure("One of the holes does not touch the body");
                }
            }
            cutters.push_back(cutter.value);
        }
        const auto cutter = cutters.size() == 1 ? Result<Shape>::Success(cutters.front()) : UniteSolids(cutters);
        if (!cutter) {
            return cutter;
        }
        if (removed != nullptr) {
            *removed = cutter.value;
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        const TopoDS_Shape drilled =
            RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(solid), UnwrapShape(cutter.value), &tracker);
        if (drilled.IsNull()) {
            return Result<Shape>::Failure("MakeHole: boolean cut failed");
        }
        return tracker.Finish(CheckResult("MakeHole", drilled));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeHole", ex));
    }
}

Result<Shape> KernelAdapter::MakeRib(
    const Shape& solid,
    const RibSpec& spec,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("MakeRib: input solid is null");
    }
    if (spec.thickness <= kEps || spec.depth <= kEps) {
        return Result<Shape>::Failure("MakeRib: thickness and depth must be positive");
    }
    Vec3 dir{};
    if (!NormalizeVec(spec.extrudeDirection, dir)) {
        return Result<Shape>::Failure("MakeRib: invalid extrude direction");
    }
    try {
        const Vec3 span{
            spec.end.x - spec.start.x,
            spec.end.y - spec.start.y,
            spec.end.z - spec.start.z,
        };
        Vec3 spanDir{};
        if (!NormalizeVec(span, spanDir)) {
            return Result<Shape>::Failure("MakeRib: start and end points must differ");
        }
        // Perpendicular thickness direction = normalize(dir x spanDir)
        const Vec3 perpRaw{
            dir.y * spanDir.z - dir.z * spanDir.y,
            dir.z * spanDir.x - dir.x * spanDir.z,
            dir.x * spanDir.y - dir.y * spanDir.x,
        };
        Vec3 perp{};
        if (!NormalizeVec(perpRaw, perp)) {
            return Result<Shape>::Failure("MakeRib: extrude direction cannot be parallel to rib span");
        }
        const double hw = spec.thickness * 0.5;
        const gp_Pnt p0(spec.start.x - perp.x * hw, spec.start.y - perp.y * hw, spec.start.z - perp.z * hw);
        const gp_Pnt p1(spec.end.x - perp.x * hw, spec.end.y - perp.y * hw, spec.end.z - perp.z * hw);
        const gp_Pnt p2(spec.end.x + perp.x * hw, spec.end.y + perp.y * hw, spec.end.z + perp.z * hw);
        const gp_Pnt p3(spec.start.x + perp.x * hw, spec.start.y + perp.y * hw, spec.start.z + perp.z * hw);

        BRepBuilderAPI_MakeWire wire;
        wire.Add(BRepBuilderAPI_MakeEdge(p0, p1).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(p1, p2).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(p2, p3).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(p3, p0).Edge());
        BRepBuilderAPI_MakeFace face(wire.Wire(), true);
        if (!face.IsDone()) {
            return Result<Shape>::Failure("MakeRib: failed to build rib base face");
        }
        const TopoDS_Shape ribSolid =
            BRepPrimAPI_MakePrism(face.Shape(), gp_Vec(dir.x * spec.depth, dir.y * spec.depth, dir.z * spec.depth)).Shape();
        TopologyTracker tracker(UnwrapShape(solid), history);
        const TopoDS_Shape ribbed =
            RunBoolean<BRepAlgoAPI_Fuse>(UnwrapShape(solid), ribSolid, &tracker);
        if (ribbed.IsNull()) {
            return Result<Shape>::Failure("MakeRib: failed to fuse rib into solid");
        }
        return tracker.Finish(CheckResult("MakeRib", ribbed));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeRib", ex));
    }
}

namespace {

/// Leans faces of `body`, which must be a working copy. Null when it does not work.
TopoDS_Shape LeanFaces(const TopoDS_Shape& body, const ShapeList& faces, const gp_Dir& pull, double degrees,
                       const gp_Pln& neutral, TopologyTracker& tracker) {
    BRepOffsetAPI_DraftAngle draft(body);
    for (const TopoDS_Shape& face : faces) {
        draft.Add(TopoDS::Face(face), pull, degrees * 3.14159265358979323846 / 180.0, neutral, false);
        if (!draft.AddDone()) {
            return {};
        }
    }
    draft.Build();
    if (!draft.IsDone()) {
        return {};
    }
    // A draft replaces shapes one for one, but Modified() leaves out the drafted faces.
    BRepTools_History step;
    for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) {
        ShapeIndexedMap before;
        TopExp::MapShapes(body, type, before);
        for (int i = 1; i <= before.Extent(); ++i) {
            const TopoDS_Shape after = draft.ModifiedShape(before.FindKey(i));
            if (!after.IsNull() && !after.IsSame(before.FindKey(i))) {
                step.AddModified(before.FindKey(i), after);
            }
        }
    }
    tracker.Apply(step);
    return draft.Shape();
}

/// Divides the body at the plane, leans the faces of each part away from it, and joins the parts again.
Result<Shape> DraftBothSides(const TopoDS_Shape& body, const DraftSpec& spec, const gp_Dir& pull, const gp_Pln& plane,
                             TopologyHistory* history) {
    const char* failed = "The faces cannot lean this much";
    TopologyTracker tracker(body, history);
    const TopoDS_Shape working = WorkingCopy(body, &tracker);
    ShapeIndexedMap faces;
    TopExp::MapShapes(working, TopAbs_FACE, faces);
    Bnd_Box box;
    BRepBndLib::Add(working, box);
    const double size = 2.0 * (std::sqrt(box.SquareExtent()) + plane.Location().Distance(gp_Pnt(
        0.5 * (box.CornerMin().XYZ() + box.CornerMax().XYZ()))));
    ShapeList objects;
    objects.Append(working);
    ShapeList tools;
    tools.Append(BRepBuilderAPI_MakeFace(plane, -size, size, -size, size).Face());
    BRepAlgoAPI_Splitter splitter;
    splitter.SetArguments(objects);
    splitter.SetTools(tools);
    splitter.Build();
    if (!splitter.IsDone() || CountSolids(splitter.Shape()) < 2) {
        return Result<Shape>::Failure("The parting plane must pass through the body");
    }
    ShapeList chosen;
    for (const int index : spec.faceIndices) {
        if (index < 0 || index >= faces.Extent()) {
            return Result<Shape>::Failure("ApplyDraft: face index out of range");
        }
        const TopoDS_Shape& face = faces.FindKey(index + 1);
        const ShapeList& pieces = splitter.Modified(face);
        if (pieces.IsEmpty()) {
            chosen.Append(face);
        }
        for (const TopoDS_Shape& piece : pieces) {
            chosen.Append(piece);
        }
    }
    ShapeList arguments = objects;
    arguments.Append(tools.First());
    tracker.Apply(arguments, splitter);

    ShapeIndexedMap solids;
    TopExp::MapShapes(splitter.Shape(), TopAbs_SOLID, solids);
    ShapeList parts;
    for (int i = 1; i <= solids.Extent(); ++i) {
        const TopoDS_Shape& solid = solids.FindKey(i);
        ShapeIndexedMap own;
        TopExp::MapShapes(solid, TopAbs_FACE, own);
        ShapeList lean;
        for (const TopoDS_Shape& face : chosen) {
            if (own.Contains(face)) {
                lean.Append(own.FindKey(own.FindIndex(face)));
            }
        }
        if (lean.IsEmpty()) {
            parts.Append(solid);
            continue;
        }
        GProp_GProps mass;
        BRepGProp::VolumeProperties(solid, mass);
        const bool inFront = gp_Vec(plane.Location(), mass.CentreOfMass()).Dot(gp_Vec(pull)) > 0.0;
        const TopoDS_Shape leaned = LeanFaces(solid, lean, inFront ? pull : pull.Reversed(),
                                              inFront ? spec.angleDegrees : spec.angleBehindDegrees, plane, tracker);
        if (leaned.IsNull() || !BRepCheck_Analyzer(leaned).IsValid()) {
            return Result<Shape>::Failure(failed);
        }
        parts.Append(leaned);
    }
    ShapeList one;
    one.Append(parts.First());
    ShapeList others = parts;
    others.RemoveFirst();
    BRepAlgoAPI_Fuse fuse;
    fuse.SetArguments(one);
    fuse.SetTools(others);
    fuse.Build();
    if (!fuse.IsDone()) {
        return Result<Shape>::Failure(failed);
    }
    fuse.SimplifyResult(); // Faces that do not lean need no line at the plane.
    tracker.Apply(parts, fuse);
    if (CountSolids(fuse.Shape()) != CountSolids(body)) {
        return Result<Shape>::Failure(failed);
    }
    return tracker.Finish(CheckResult("ApplyDraft", fuse.Shape()));
}

} // namespace

Result<Shape> KernelAdapter::ApplyDraft(
    const Shape& solid,
    const DraftSpec& spec,
    TopologyHistory* history) {
    if (solid.IsNull() || spec.faceIndices.empty()) {
        return Result<Shape>::Failure("ApplyDraft: solid or face indices empty");
    }
    Vec3 pull{};
    Vec3 neutralN{};
    if (!NormalizeVec(spec.pullDirection, pull) || !NormalizeVec(spec.neutralPlane.normal, neutralN)) {
        return Result<Shape>::Failure("ApplyDraft: invalid pull direction or neutral plane");
    }
    try {
        const gp_Dir pullDir(pull.x, pull.y, pull.z);
        const gp_Pln neutralPln(ToPnt(spec.neutralPlane.origin), gp_Dir(neutralN.x, neutralN.y, neutralN.z));
        if (std::abs(spec.angleBehindDegrees) > kEps) {
            return DraftBothSides(UnwrapShape(solid), spec, pullDir, neutralPln, history);
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        const TopoDS_Shape working = WorkingCopy(UnwrapShape(solid), &tracker);
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(working, TopAbs_FACE, faceMap);
        ShapeList faces;
        for (int idx : spec.faceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("ApplyDraft: face index out of range");
            }
            faces.Append(faceMap.FindKey(idx + 1));
        }
        const TopoDS_Shape leaned = LeanFaces(working, faces, pullDir, spec.angleDegrees, neutralPln, tracker);
        if (leaned.IsNull()) {
            return Result<Shape>::Failure("The faces cannot lean this much");
        }
        return tracker.Finish(CheckResult("ApplyDraft", leaned));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ApplyDraft", ex));
    }
}

Result<Shape> KernelAdapter::LoftWithGuides(
    const std::vector<Shape>& sections,
    const std::vector<Shape>& guideRails,
    bool solid) {
    (void)guideRails; // Stored for future Gordon-surface guide-rail blending
    if (sections.size() < 2) {
        return Result<Shape>::Failure("LoftWithGuides: at least two section profiles required");
    }
    return Loft(sections, solid, false);
}

Result<Shape> KernelAdapter::SweepAlongPath3D(
    const Shape& profileFace,
    const std::vector<Vec3>& pathPoints) {
    if (profileFace.IsNull() || pathPoints.size() < 2) {
        return Result<Shape>::Failure("SweepAlongPath3D: need valid profile and >=2 3D path points");
    }
    const auto spine = MakeWireFromPoints(pathPoints, false);
    if (!spine) {
        return spine;
    }
    return Sweep(profileFace, spine.value);
}

Result<Shape> KernelAdapter::PatternRectangular(
    const Shape& shape,
    const Vec3& dir1,
    int count1,
    double spacing1,
    const Vec3& dir2,
    int count2,
    double spacing2) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("PatternRectangular: shape is null");
    }
    Vec3 d1{};
    Vec3 d2{};
    if (!NormalizeVec(dir1, d1) || !NormalizeVec(dir2, d2)) {
        return Result<Shape>::Failure("PatternRectangular: invalid direction vector");
    }
    try {
        BRep_Builder builder;
        TopoDS_Compound comp;
        builder.MakeCompound(comp);
        const TopoDS_Shape& base = UnwrapShape(shape);
        for (int j = 0; j < std::max(1, count2); ++j) {
            for (int i = 0; i < std::max(1, count1); ++i) {
                gp_Trsf trsf;
                trsf.SetTranslation(gp_Vec(
                    d1.x * spacing1 * i + d2.x * spacing2 * j,
                    d1.y * spacing1 * i + d2.y * spacing2 * j,
                    d1.z * spacing1 * i + d2.z * spacing2 * j));
                builder.Add(comp, BRepBuilderAPI_Transform(base, trsf, true).Shape());
            }
        }
        return CheckResult("PatternRectangular", comp);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PatternRectangular", ex));
    }
}

Result<Shape> KernelAdapter::PatternCircular(
    const Shape& shape,
    const Axis3& axis,
    int count,
    double totalAngleDegrees) {
    if (shape.IsNull() || count < 1) {
        return Result<Shape>::Failure("PatternCircular: invalid shape or count");
    }
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return Result<Shape>::Failure("PatternCircular: invalid axis direction");
    }
    try {
        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        const double stepDeg = (std::abs(totalAngleDegrees - 360.0) < 1.0e-6)
                                   ? (360.0 / static_cast<double>(count))
                                   : (count > 1 ? totalAngleDegrees / static_cast<double>(count - 1) : 0.0);
        const gp_Ax1 ax1(ToPnt(axis.origin), gp_Dir(d.x, d.y, d.z));

        BRep_Builder builder;
        TopoDS_Compound comp;
        builder.MakeCompound(comp);
        const TopoDS_Shape& base = UnwrapShape(shape);
        for (int i = 0; i < count; ++i) {
            gp_Trsf trsf;
            trsf.SetRotation(ax1, stepDeg * i * kDegToRad);
            builder.Add(comp, BRepBuilderAPI_Transform(base, trsf, true).Shape());
        }
        return CheckResult("PatternCircular", comp);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PatternCircular", ex));
    }
}

Result<Shape> KernelAdapter::MirrorShape(const Shape& shape, const Plane3& mirrorPlane) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("MirrorShape: shape is null");
    }
    gp_Ax2 ax2;
    if (!MakeAx2(mirrorPlane, ax2)) {
        return Result<Shape>::Failure("MirrorShape: invalid mirror plane");
    }
    try {
        gp_Trsf trsf;
        trsf.SetMirror(ax2);
        if (IsMesh(shape)) {
            return TransformedMesh(shape, trsf);
        }
        return CheckResult("MirrorShape", BRepBuilderAPI_Transform(UnwrapShape(shape), trsf, true).Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MirrorShape", ex));
    }
}

Result<Shape> KernelAdapter::MoveFace(
    const Shape& solid,
    int faceIndex,
    const Vec3& translation,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("MoveFace: input solid is null");
    }
    const auto faces = EnumerateFaces(solid);
    if (faceIndex < 0 || static_cast<std::size_t>(faceIndex) >= faces.size()) {
        return Result<Shape>::Failure("MoveFace: face index out of range");
    }
    const auto& f = faces[static_cast<std::size_t>(faceIndex)];
    const double proj = translation.x * f.normal.x +
                        translation.y * f.normal.y +
                        translation.z * f.normal.z;
    if (f.surfaceType == FaceSurfaceType::Plane) {
        return PushPullFace(solid, faceIndex, proj, history);
    }
    if (f.surfaceType == FaceSurfaceType::Cylinder) {
        // OffsetFace changes the radius. A hole's normal points at its axis, so moving
        // the wall along that normal makes the radius smaller.
        const TopoDS_Shape face = UnwrapShape(GetFaceSubShape(solid, faceIndex).value);
        const BRepAdaptor_Surface surf(TopoDS::Face(face));
        return OffsetFace(
            solid, faceIndex, IsHoleWall(TopoDS::Face(face), surf.Cylinder()) ? -proj : proj,
            history);
    }
    return OffsetFace(solid, faceIndex, proj, history);
}

Result<Shape> KernelAdapter::RotateFace(
    const Shape& solid,
    int faceIndex,
    const Axis3& axis,
    double angleDegrees,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("RotateFace: input solid is null");
    }
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return Result<Shape>::Failure("RotateFace: invalid rotation axis");
    }
    const auto faces = EnumerateFaces(solid);
    if (faceIndex >= 0 && static_cast<std::size_t>(faceIndex) < faces.size()) {
        const auto& f = faces[static_cast<std::size_t>(faceIndex)];
        const Vec3& n = f.normal;
        const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        const Vec3 off{axis.origin.x - f.centroid.x, axis.origin.y - f.centroid.y, axis.origin.z - f.centroid.z};
        constexpr double kInFace = 1.0e-6;
        if (f.surfaceType == FaceSurfaceType::Plane && std::abs(dot(d, n)) < kInFace && std::abs(dot(off, n)) < kInFace) {
            // Turning a flat face about a line in it is a draft that leaves this line where it is.
            // The faces around it grow or shrink to meet the new plane.
            DraftSpec spec;
            spec.faceIndices = {faceIndex};
            spec.pullDirection = {d.y * n.z - d.z * n.y, d.z * n.x - d.x * n.z, d.x * n.y - d.y * n.x};
            spec.neutralPlane = {axis.origin, spec.pullDirection, d};
            spec.angleDegrees = angleDegrees;
            return ApplyDraft(solid, spec, history);
        }
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("RotateFace: face index out of range");
        }
        const TopoDS_Face oldFace = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        gp_Trsf trsf;
        trsf.SetRotation(gp_Ax1(ToPnt(axis.origin), gp_Dir(d.x, d.y, d.z)), angleDegrees * kDegToRad);
        const TopoDS_Shape rotated = BRepBuilderAPI_Transform(oldFace, trsf, true).Shape();

        BRepTools_ReShape reshape;
        reshape.Replace(oldFace, rotated);
        const TopoDS_Shape reshaped = reshape.Apply(UnwrapShape(solid));
        TopologyTracker tracker(UnwrapShape(solid), history);
        tracker.Apply(*reshape.History());
        return tracker.Finish(CheckResult("RotateFace", reshaped));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("RotateFace", ex));
    }
}

Result<Shape> KernelAdapter::OffsetFace(
    const Shape& solid,
    int faceIndex,
    double offsetDistance,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("OffsetFace: input solid is null");
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("OffsetFace: face index out of range");
        }
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        BRepAdaptor_Surface surf(face);
        if (surf.GetType() == GeomAbs_Plane) {
            return PushPullFace(solid, faceIndex, offsetDistance, history);
        }
        if (surf.GetType() == GeomAbs_Cylinder) {
            return ResizeCylinderWall(UnwrapShape(solid), faceMap, face, offsetDistance, history);
        }
        return Result<Shape>::Failure("OffsetFace: unsupported surface type (use planar or cylindrical face)");
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("OffsetFace", ex));
    }
}

Result<Shape> KernelAdapter::SplitFaces(
    const Shape& body,
    const std::vector<int>& faceIndices,
    const Shape& tool,
    TopologyHistory* history,
    bool marks) {
    if (body.IsNull() || tool.IsNull() || faceIndices.empty()) {
        return Result<Shape>::Failure("Select the faces to split");
    }
    try {
        const TopoDS_Shape& original = UnwrapShape(body);
        ShapeIndexedMap faces;
        TopExp::MapShapes(original, TopAbs_FACE, faces);
        TopoDS_Compound chosen;
        BRep_Builder().MakeCompound(chosen);
        for (const int index : faceIndices) {
            if (index < 0 || index >= faces.Extent()) {
                return Result<Shape>::Failure("A face to split does not exist");
            }
            BRep_Builder().Add(chosen, WorkingCopy(faces.FindKey(index + 1)));
        }
        BRepAlgoAPI_Section section(chosen, WorkingCopy(UnwrapShape(tool)), false);
        section.Build();
        const char* kMisses = marks ? "The lines do not lie on the selected faces" : "The cut does not divide the selected faces";
        ShapeIndexedMap lines;
        if (section.IsDone()) {
            TopExp::MapShapes(section.Shape(), TopAbs_EDGE, lines);
        }
        if (lines.IsEmpty()) {
            return Result<Shape>::Failure(kMisses);
        }
        TopologyTracker tracker(original, history);
        ShapeList objects;
        objects.Append(WorkingCopy(original, &tracker));
        ShapeList tools;
        for (int i = 1; i <= lines.Extent(); ++i) {
            tools.Append(lines.FindKey(i));
        }
        BRepAlgoAPI_Splitter splitter;
        splitter.SetArguments(objects);
        splitter.SetTools(tools);
        splitter.Build();
        if (!splitter.IsDone()) {
            return Result<Shape>::Failure("The faces could not be split");
        }
        ShapeList arguments = objects;
        for (const TopoDS_Shape& line : tools) {
            arguments.Append(line);
        }
        tracker.Apply(arguments, splitter);
        ShapeIndexedMap now;
        TopExp::MapShapes(splitter.Shape(), TopAbs_FACE, now);
        if (marks ? SubShapeCount(splitter.Shape(), TopAbs_EDGE) <= SubShapeCount(original, TopAbs_EDGE) : now.Extent() <= faces.Extent()) {
            return Result<Shape>::Failure(kMisses);
        }
        return tracker.Finish(CheckResult("SplitFaces", splitter.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("SplitFaces", ex));
    }
}

Result<Shape> KernelAdapter::DeleteFaceAndHeal(
    const Shape& solid,
    const std::vector<int>& faceIndices,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("DeleteFaceAndHeal: input solid is null");
    }
    if (faceIndices.empty()) {
        return Result<Shape>::Failure("DeleteFaceAndHeal: no faces specified");
    }
    try {
        ShapeIndexedMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);

        BRepAlgoAPI_Defeaturing defeat;
        defeat.SetShape(UnwrapShape(solid));
        for (int idx : faceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("DeleteFaceAndHeal: face index out of range");
            }
            defeat.AddFaceToRemove(faceMap.FindKey(idx + 1));
        }
        defeat.SetRunParallel(true);
        defeat.Build();
        if (!defeat.IsDone() || defeat.HasErrors()) {
            return Result<Shape>::Failure("DeleteFaceAndHeal: BRepAlgoAPI_Defeaturing failed to heal solid");
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        tracker.Apply(*defeat.History());
        return tracker.Finish(CheckResult("DeleteFaceAndHeal", defeat.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeleteFaceAndHeal", ex));
    }
}

Result<Shape> KernelAdapter::BoundaryPatch(const std::vector<Shape>& boundaryEdges) {
    if (boundaryEdges.empty()) {
        return Result<Shape>::Failure("BoundaryPatch: no boundary edges provided");
    }
    try {
        BRepBuilderAPI_MakeWire wireMaker;
        BRepOffsetAPI_MakeFilling filler;
        int edgeCount = 0;
        for (const auto& s : boundaryEdges) {
            if (s.IsNull()) continue;
            for (TopExp_Explorer exp(UnwrapShape(s), TopAbs_EDGE); exp.More(); exp.Next()) {
                const TopoDS_Edge edge = TopoDS::Edge(exp.Current());
                wireMaker.Add(edge);
                filler.Add(edge, GeomAbs_C0);
                ++edgeCount;
            }
        }
        if (edgeCount == 0) {
            return Result<Shape>::Failure("BoundaryPatch: no edges found in inputs");
        }
        if (wireMaker.IsDone()) {
            BRepBuilderAPI_MakeFace faceMaker(wireMaker.Wire(), true);
            if (faceMaker.IsDone()) {
                return CheckResult("BoundaryPatch", faceMaker.Face());
            }
        }
        filler.Build();
        if (!filler.IsDone()) {
            return Result<Shape>::Failure("BoundaryPatch: surface filling failed");
        }
        return CheckResult("BoundaryPatch", filler.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("BoundaryPatch", ex));
    }
}

Result<Shape> KernelAdapter::LoftedSurface(const std::vector<Shape>& sections) {
    if (sections.size() < 2) {
        return Result<Shape>::Failure("LoftedSurface: at least two section wires are required");
    }
    try {
        BRepOffsetAPI_ThruSections thru(false, false);
        for (const auto& sec : sections) {
            if (sec.IsNull()) continue;
            const TopoDS_Shape& s = UnwrapShape(sec);
            if (s.ShapeType() == TopAbs_WIRE) {
                thru.AddWire(TopoDS::Wire(s));
            } else {
                TopExp_Explorer wExp(s, TopAbs_WIRE);
                if (wExp.More()) {
                    thru.AddWire(TopoDS::Wire(wExp.Current()));
                } else {
                    BRepBuilderAPI_MakeWire mw;
                    for (TopExp_Explorer eExp(s, TopAbs_EDGE); eExp.More(); eExp.Next()) {
                        mw.Add(TopoDS::Edge(eExp.Current()));
                    }
                    if (mw.IsDone()) {
                        thru.AddWire(mw.Wire());
                    }
                }
            }
        }
        thru.Build();
        if (!thru.IsDone()) {
            return Result<Shape>::Failure("LoftedSurface: thru-sections loft failed");
        }
        return CheckResult("LoftedSurface", thru.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("LoftedSurface", ex));
    }
}

Result<Shape> KernelAdapter::TrimSurface(const Shape& surface, const Shape& cuttingTool) {
    if (surface.IsNull() || cuttingTool.IsNull()) {
        return Result<Shape>::Failure("TrimSurface: null input shape");
    }
    try {
        const TopoDS_Shape trimmed =
            RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(surface), UnwrapShape(cuttingTool));
        if (trimmed.IsNull()) {
            return Result<Shape>::Failure("TrimSurface: surface cut failed");
        }
        return CheckResult("TrimSurface", trimmed);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("TrimSurface", ex));
    }
}

Result<Shape> KernelAdapter::ExtendSurface(const Shape& surfaceFace, double extensionMm) {
    if (surfaceFace.IsNull() || extensionMm <= kEps) {
        return Result<Shape>::Failure("ExtendSurface: invalid surface or extension length");
    }
    try {
        TopExp_Explorer exp(UnwrapShape(surfaceFace), TopAbs_FACE);
        if (!exp.More()) {
            return Result<Shape>::Failure("ExtendSurface: input contains no face");
        }
        const TopoDS_Face face = TopoDS::Face(exp.Current());
        opencascade::handle<Geom_Surface> surf = BRep_Tool::Surface(face);
        opencascade::handle<Geom_BoundedSurface> bsurf =
            opencascade::handle<Geom_BoundedSurface>::DownCast(surf);
        if (!bsurf.IsNull()) {
            GeomLib::ExtendSurfByLength(bsurf, extensionMm, 1, true, true);
            GeomLib::ExtendSurfByLength(bsurf, extensionMm, 1, false, true);
            BRepBuilderAPI_MakeFace mf(bsurf, 1.0e-6);
            if (mf.IsDone()) {
                return CheckResult("ExtendSurface", mf.Face());
            }
        }
        // Planar fallback: rebuild face with expanded UV bounds.
        double uMin = 0.0, uMax = 0.0, vMin = 0.0, vMax = 0.0;
        BRepTools::UVBounds(face, uMin, uMax, vMin, vMax);
        BRepBuilderAPI_MakeFace mf(surf,
                                   uMin - extensionMm, uMax + extensionMm,
                                   vMin - extensionMm, vMax + extensionMm, 1.0e-6);
        if (!mf.IsDone()) {
            return Result<Shape>::Failure("ExtendSurface: failed to rebuild extended face");
        }
        return CheckResult("ExtendSurface", mf.Face());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ExtendSurface", ex));
    }
}

Result<Shape> KernelAdapter::StitchSurfaces(
    const std::vector<Shape>& faces,
    double tolerance,
    bool makeSolid) {
    if (faces.empty()) {
        return Result<Shape>::Failure("StitchSurfaces: no faces provided");
    }
    try {
        BRepBuilderAPI_Sewing sewer(tolerance);
        for (const auto& s : faces) {
            if (!s.IsNull()) {
                sewer.Add(UnwrapShape(s));
            }
        }
        sewer.Perform();
        const TopoDS_Shape sewn = sewer.SewedShape();
        if (sewn.IsNull()) {
            return Result<Shape>::Failure("StitchSurfaces: sewing produced null shape");
        }
        if (makeSolid) {
            TopoDS_Shell closedShell;
            if (sewn.ShapeType() == TopAbs_SHELL) {
                closedShell = TopoDS::Shell(sewn);
            } else {
                TopExp_Explorer sExp(sewn, TopAbs_SHELL);
                if (sExp.More()) {
                    closedShell = TopoDS::Shell(sExp.Current());
                }
            }
            if (!closedShell.IsNull() && BRep_Tool::IsClosed(closedShell)) {
                BRepBuilderAPI_MakeSolid solidMaker(closedShell);
                if (solidMaker.IsDone()) {
                    return CheckResult("StitchSurfaces", solidMaker.Solid());
                }
            }
        }
        return CheckResult("StitchSurfaces", sewn);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("StitchSurfaces", ex));
    }
}

Result<Shape> KernelAdapter::ThickenSurface(const Shape& surface, double thickness) {
    if (surface.IsNull() || std::abs(thickness) <= kEps) {
        return Result<Shape>::Failure("ThickenSurface: invalid surface or thickness");
    }
    try {
        BRepOffsetAPI_MakeThickSolid maker;
        GuardLibrary([&] { maker.MakeThickSolidBySimple(UnwrapShape(surface), thickness); });
        if (!maker.IsDone() || maker.Shape().IsNull()) {
            return Result<Shape>::Failure("ThickenSurface: offset thicken failed");
        }
        TopoDS_Shape thick = maker.Shape();
        const int solidCount = CountSolids(thick);
        if (solidCount != 1) {
            return Result<Shape>::Failure(
                "ThickenSurface: expected one solid, got " + std::to_string(solidCount));
        }
        GProp_GProps props;
        BRepGProp::VolumeProperties(thick, props);
        if (props.Mass() < 0.0) {
            thick.Reverse(); // Thickening against the normal builds the solid inside out.
        }
        return CheckResult("ThickenSurface", thick);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ThickenSurface", ex));
    }
}

Result<Shape> KernelAdapter::DeepCopy(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("DeepCopy: input shape is null");
    }
    try {
        BRepBuilderAPI_Copy copier(UnwrapShape(shape), true);
        return Result<Shape>::Success(WrapShape(copier.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeepCopy", ex));
    }
}

Result<std::string> KernelAdapter::SerializeBrep(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<std::string>::Failure("SerializeBrep: input shape is null");
    }
    try {
        std::ostringstream oss;
        BRepTools::Write(UnwrapShape(shape), oss);
        if (!oss) {
            return Result<std::string>::Failure("SerializeBrep: stream write failed");
        }
        return Result<std::string>::Success(oss.str());
    } catch (const Standard_Failure& ex) {
        return Result<std::string>::Failure(FormatFailure("SerializeBrep", ex));
    }
}

Result<Shape> KernelAdapter::DeserializeBrep(std::string_view brepText) {
    if (brepText.empty()) {
        return Result<Shape>::Failure("DeserializeBrep: empty BREP payload");
    }
    if (HasOverlongWord(brepText)) {
        return Result<Shape>::Failure("DeserializeBrep: the shape is damaged");
    }
    try {
        Result<Shape> result;
        GuardLibrary([&] { // Even the check of a damaged shape can use a curve that is not there.
            result = CheckResult("DeserializeBrep", ReadCheckedBrep(brepText), false);
        });
        return result;
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeserializeBrep", ex));
    } catch (const std::ios_base::failure&) {
        return Result<Shape>::Failure("DeserializeBrep: the shape is damaged");
    }
}

Result<std::string> KernelAdapter::SerializeBrepWithoutDisplay(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<std::string>::Failure("SerializeBrepWithoutDisplay: input shape is null");
    }
    try {
        std::ostringstream out;
        BRepTools::Write(UnwrapShape(shape), out, IsMesh(shape), false, TopTools_FormatVersion_CURRENT);
        if (!out) {
            return Result<std::string>::Failure("SerializeBrepWithoutDisplay: stream write failed");
        }
        return Result<std::string>::Success(std::move(out).str());
    } catch (const Standard_Failure& ex) {
        return Result<std::string>::Failure(FormatFailure("SerializeBrepWithoutDisplay", ex));
    }
}

ValidationReport KernelAdapter::Validate(const Shape& shape) {
    ValidationReport report;
    if (shape.IsNull()) {
        report.isNull = true;
        report.isValid = false;
        report.message = "Shape is null";
        return report;
    }

    report.isNull = false;
    const TopoDS_Shape& s = UnwrapShape(shape);

    ShapeIndexedMap solids;
    ShapeIndexedMap faces;
    ShapeIndexedMap edges;
    TopExp::MapShapes(s, TopAbs_SOLID, solids);
    TopExp::MapShapes(s, TopAbs_FACE, faces);
    TopExp::MapShapes(s, TopAbs_EDGE, edges);

    report.solidCount = solids.Extent();
    report.faceCount = faces.Extent();
    report.edgeCount = edges.Extent();

    report.isValid = IsValidTopology(s);
    report.message = report.isValid ? "Valid B-Rep topology"
                                    : "BRepCheck_Analyzer reported invalid topology";
    return report;
}

Result<double> KernelAdapter::ComputeVolume(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<double>::Failure("ComputeVolume: shape is null");
    }
    if (const auto known = VolumeOfCopy(shape)) {
        return Result<double>::Success(*known);
    }
    try {
        ShapeMeasures& measures = shape.Impl()->measures;
        const std::scoped_lock lock(measures.busy);
        if (!measures.volume) {
            measures.volume = VolumeProperties(UnwrapShape(shape)).Mass();
        }
        return Result<double>::Success(*measures.volume);
    } catch (const Standard_Failure& ex) {
        return Result<double>::Failure(FormatFailure("ComputeVolume", ex));
    }
}

Result<double> KernelAdapter::ComputeSurfaceArea(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<double>::Failure("ComputeSurfaceArea: shape is null");
    }
    try {
        return Result<double>::Success(SurfaceProperties(UnwrapShape(shape)).Mass());
    } catch (const Standard_Failure& ex) {
        return Result<double>::Failure(FormatFailure("ComputeSurfaceArea", ex));
    }
}

Result<bool> KernelAdapter::SolidsOverlap(const Shape& a, const Shape& b) {
    const auto common = Boolean(a, b, BooleanOp::Common);
    if (!common) {
        return Result<bool>::Failure("SolidsOverlap: " + common.error);
    }
    const auto volume = ComputeVolume(common.value);
    const auto area = ComputeSurfaceArea(common.value);
    if (!volume || !area) {
        return Result<bool>::Failure("SolidsOverlap: could not measure the shared volume");
    }
    // Faces in contact can share a sliver as thin as the modelling tolerance. Twice the
    // volume over the area is the thickness of such a sliver.
    constexpr double kMinDepthMm = 1.0e-4;
    return Result<bool>::Success(
        area.value > 0.0 && 2.0 * std::abs(volume.value) / area.value > kMinDepthMm);
}

Result<BoundingBox> KernelAdapter::ComputeBoundingBox(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<BoundingBox>::Failure("ComputeBoundingBox: shape is null");
    }
    if (const auto known = BoundsOfCopy(shape)) {
        return Result<BoundingBox>::Success(*known);
    }
    try {
        ShapeMeasures& measures = shape.Impl()->measures;
        const std::scoped_lock lock(measures.busy);
        if (!measures.whole) {
            measures.whole = ComputeBoundsForShape(UnwrapShape(shape));
        }
        return Result<BoundingBox>::Success(*measures.whole);
    } catch (const Standard_Failure& ex) {
        return Result<BoundingBox>::Failure(FormatFailure("ComputeBoundingBox", ex));
    }
}

namespace {

/// The center of a flat face as if it had no holes. Nothing for a face without holes.
std::optional<gp_Pnt> CenterInsideBorder(const TopoDS_Face& face, const gp_Pln& plane) {
    int wires = 0;
    for (TopExp_Explorer it(face, TopAbs_WIRE); it.More(); it.Next()) {
        ++wires;
    }
    const TopoDS_Wire border = wires > 1 ? BRepTools::OuterWire(face) : TopoDS_Wire();
    if (border.IsNull()) {
        return std::nullopt;
    }
    BRepBuilderAPI_MakeFace whole(plane, border);
    if (!whole.IsDone()) {
        return std::nullopt;
    }
    GProp_GProps props;
    BRepGProp::SurfaceProperties(whole.Face(), props);
    return std::abs(props.Mass()) > kEps ? std::optional(props.CentreOfMass()) : std::nullopt;
}

} // namespace

std::vector<FaceInfo> KernelAdapter::EnumerateFaces(const Shape& shape) {
    std::vector<FaceInfo> result;
    if (shape.IsNull()) {
        return result;
    }
    if (auto known = FacesOfCopy(shape)) {
        return std::move(*known);
    }
    // A shape never changes, and opening a file asks for its faces several times.
    ShapeMeasures& measures = shape.Impl()->measures;
    const std::scoped_lock lock(measures.busy);
    if (measures.faces) {
        return *measures.faces;
    }
    ShapeIndexedMap faceMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
    result.reserve(static_cast<std::size_t>(faceMap.Extent()));

    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(i));
        FaceInfo info;
        info.index = i - 1;

        GProp_GProps props;
        BRepGProp::SurfaceProperties(face, props);
        info.area = props.Mass();
        info.centroid = FromPnt(props.CentreOfMass());
        info.center = info.centroid;
        info.bounds = ComputeBoundsForShape(face);
        if (IsMesh(WrapShape(face))) {
            result.push_back(info); // It has no direction or surface to describe.
            continue;
        }

        BRepAdaptor_Surface surf(face);
        info.surfaceType = ToSurfaceType(surf.GetType());
        if (surf.GetType() == GeomAbs_Plane) {
            if (const auto center = CenterInsideBorder(face, surf.Plane())) {
                info.center = FromPnt(*center);
            }
        }

        const double uMid = 0.5 * (surf.FirstUParameter() + surf.LastUParameter());
        const double vMid = 0.5 * (surf.FirstVParameter() + surf.LastVParameter());
        gp_Pnt p;
        gp_Vec n;
        BRepGProp_Face propFace(face);
        propFace.Normal(uMid, vMid, p, n);
        if (n.Magnitude() > kEps) {
            n.Normalize();
            info.normal = Vec3{n.X(), n.Y(), n.Z()};
        }
        result.push_back(info);
    }
    measures.faces = result;
    return result;
}

std::vector<EdgeInfo> KernelAdapter::EnumerateEdges(const Shape& shape) {
    std::vector<EdgeInfo> result;
    if (shape.IsNull()) {
        return result;
    }
    if (auto known = EdgesOfCopy(shape)) {
        return std::move(*known);
    }
    ShapeMeasures& measures = shape.Impl()->measures;
    const std::scoped_lock lock(measures.busy);
    if (measures.edges) {
        return *measures.edges;
    }
    ShapeIndexedMap edgeMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edgeMap);
    result.reserve(static_cast<std::size_t>(edgeMap.Extent()));

    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(i));
        EdgeInfo info;
        info.index = i - 1;

        GProp_GProps props;
        BRepGProp::LinearProperties(edge, props);
        info.length = props.Mass();
        info.midpoint = FromPnt(props.CentreOfMass());
        info.bounds = ComputeBoundsForShape(edge);

        if (!BRep_Tool::Degenerated(edge)) {
            const BRepAdaptor_Curve curve(edge);
            info.start = FromPnt(curve.Value(curve.FirstParameter()));
            info.end = FromPnt(curve.Value(curve.LastParameter()));
            info.closed = curve.Value(curve.FirstParameter())
                              .IsEqual(curve.Value(curve.LastParameter()), 1.0e-7);
            if (curve.GetType() == GeomAbs_Line) {
                info.curveType = EdgeCurveType::Line;
            } else if (curve.GetType() == GeomAbs_Circle) {
                const gp_Circ circle = curve.Circle();
                const gp_Dir axis = circle.Axis().Direction();
                info.curveType = EdgeCurveType::Circle;
                info.center = FromPnt(circle.Location());
                info.axis = Vec3{axis.X(), axis.Y(), axis.Z()};
                info.radius = circle.Radius();
            }
        }
        result.push_back(info);
    }
    measures.edges = result;
    return result;
}

Result<Shape> KernelAdapter::GetFaceSubShape(const Shape& shape, int faceIndex) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("GetFaceSubShape: shape is null");
    }
    ShapeIndexedMap faceMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
    if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
        return Result<Shape>::Failure("GetFaceSubShape: face index out of range");
    }
    return Result<Shape>::Success(WrapShape(faceMap.FindKey(faceIndex + 1)));
}

Result<Shape> KernelAdapter::GetEdgeSubShape(const Shape& shape, int edgeIndex) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("GetEdgeSubShape: shape is null");
    }
    ShapeIndexedMap edgeMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edgeMap);
    if (edgeIndex < 0 || edgeIndex >= edgeMap.Extent()) {
        return Result<Shape>::Failure("GetEdgeSubShape: edge index out of range");
    }
    return Result<Shape>::Success(WrapShape(edgeMap.FindKey(edgeIndex + 1)));
}

Result<std::vector<Vec3>> KernelAdapter::SampleEdge(
    const Shape& shape,
    int edgeIndex,
    double deflection) {
    using Points = Result<std::vector<Vec3>>;
    if (deflection <= kEps) {
        return Points::Failure("SampleEdge: deflection must be positive");
    }
    const auto sub = GetEdgeSubShape(shape, edgeIndex);
    if (!sub) {
        return Points::Failure(sub.error);
    }
    try {
        const TopoDS_Edge edge = TopoDS::Edge(UnwrapShape(sub.value));
        if (BRep_Tool::Degenerated(edge)) {
            return Points::Failure("SampleEdge: the edge has no length");
        }
        const BRepAdaptor_Curve curve(edge);
        const GCPnts_QuasiUniformDeflection sampler(curve, deflection);
        if (!sampler.IsDone() || sampler.NbPoints() < 2) {
            return Points::Failure("SampleEdge: could not sample the curve");
        }
        std::vector<Vec3> points;
        points.reserve(static_cast<std::size_t>(sampler.NbPoints()));
        for (int i = 1; i <= sampler.NbPoints(); ++i) {
            points.push_back(FromPnt(sampler.Value(i)));
        }
        return Points::Success(std::move(points));
    } catch (const Standard_Failure& ex) {
        return Points::Failure(FormatFailure("SampleEdge", ex));
    }
}

std::vector<SurfacePlace> KernelAdapter::SampleFace(const Shape& shape, int faceIndex, int rows) {
    std::vector<SurfacePlace> places;
    const auto sub = GetFaceSubShape(shape, faceIndex);
    if (!sub || rows < 1) {
        return places;
    }
    try {
        const TopoDS_Face face = TopoDS::Face(UnwrapShape(sub.value));
        double u0 = 0.0;
        double u1 = 0.0;
        double v0 = 0.0;
        double v1 = 0.0;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const BRepTopAdaptor_FClass2d inside(face, 1.0e-6);
        const BRepGProp_Face surface(face);
        for (int i = 0; i < rows; ++i) {
            for (int k = 0; k < rows; ++k) {
                const double u = u0 + (u1 - u0) * (i + 0.5) / rows;
                const double v = v0 + (v1 - v0) * (k + 0.5) / rows;
                gp_Pnt p;
                gp_Vec n;
                surface.Normal(u, v, p, n);
                if (n.Magnitude() > kEps && inside.Perform(gp_Pnt2d(u, v)) == TopAbs_IN) {
                    n.Normalize();
                    places.push_back({FromPnt(p), {n.X(), n.Y(), n.Z()}});
                }
            }
        }
    } catch (const Standard_Failure&) {
        places.clear();
    }
    return places;
}

void KernelAdapter::SilenceStdoutDiagnostics() {
    auto messenger = Message::DefaultMessenger();
    if (!messenger.IsNull()) {
        messenger->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
        messenger->AddPrinter(new Message_PrinterOStream("cerr", true, Message_Warning));
    }
}

} // namespace spark3d::kernel
