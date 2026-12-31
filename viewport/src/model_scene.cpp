#include "spark3d/viewport/model_scene.hpp"

#include "spark3d/viewport/camera_math.hpp"

#include "actor_cut.hpp"
#include "annotation_layer.hpp"
#include "body_groups.hpp"
#include "datum_layer.hpp"
#include "decal_actor.hpp"
#include "face_actor.hpp"
#include "cloud_layer.hpp"
#include "ground_layer.hpp"
#include "line_layer.hpp"
#include "near_plane.hpp"
#include "part_layer.hpp"
#include "section_handle.hpp"
#include "shadow_maps.hpp"
#include "thread_look.hpp"
#include "bead_look.hpp"
#include "spark3d/document/welds.hpp"
#include "view_styles.hpp"
#include "handle_layer.hpp"
#include "screen_select.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/weld_symbols.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepMesh_IncrementalMeshFactory.hxx>
#include <BRep_CurveRepresentation.hxx>
#include <BRep_TEdge.hxx>
#include <BRep_Tool.hxx>
#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_DisplayModeFilter.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IVtkTools_ShapeObject.hxx>
#include <IVtkTools_ShapePicker.hxx>
#include <IVtkVTK_ShapeData.hxx>
#include <IVtk_Types.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <Poly_Polygon3D.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gp_XYZ.hxx>

#include <vtkActor.h>
#include <vtkActor2D.h>
#include <vtkAlgorithm.h>
#include <vtkAppendPolyData.h>
#include <vtkBoundingBox.h>
#include <vtkCamera.h>
#include <vtkCell.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCleanPolyData.h>
#include <vtkClipPolyData.h>
#include <vtkCommand.h>
#include <vtkContourTriangulator.h>
#include <vtkCoordinate.h>
#include <vtkCutter.h>
#include <vtkDoubleArray.h>
#include <vtkFeatureEdges.h>
#include <vtkFloatArray.h>
#include <vtkIdTypeArray.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkPolyDataMapper2D.h>
#include <vtkPolyDataNormals.h>
#include <vtkUnsignedCharArray.h>
#include <vtkProperty.h>
#include <vtkProperty2D.h>
#include <vtkRenderStepsPass.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkShaderProperty.h>
#include <vtkSmartPointer.h>
#include <vtkTexture.h>
#include <vtkTranslucentPass.h>
#include <vtkTriangle.h>
#include <vtkTriangleFilter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::viewport {

namespace {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

constexpr double kEmptyReach = 50.0; // How far a part without a body is shown around the origin, in mm

/// Copies the topology but shares the geometry. Drawing a shape stores its triangles on the
/// topology, and the document's own shape must stay free of them: OCCT would otherwise measure
/// bounding boxes and export meshes from the display triangles.
TopoDS_Shape CopyForDisplay(const kernel::Shape& shape) {
    const TopoDS_Shape& source = kernel::OcctShape(shape);
    if (source.IsNull()) {
        return TopoDS_Shape();
    }
    try {
        return BRepBuilderAPI_Copy(source, false, false).Shape();
    } catch (const Standard_Failure&) {
        return TopoDS_Shape();
    }
}

void ApplyCamera(vtkCamera& camera, const CameraState& state) {
    camera.SetPosition(state.position.data());
    camera.SetFocalPoint(state.focalPoint.data());
    camera.SetViewUp(state.viewUp.data());
    camera.SetParallelScale(state.parallelScale);
    camera.SetViewAngle(state.viewAngle);
    camera.SetParallelProjection(state.parallelProjection ? 1 : 0);
}

void ConfigurePolygonOffset() {
    // Prevent Z-fighting globally between shaded B-Rep faces, wireframe edges,
    // pick highlights, and co-located simulation overlays in the same vtkRenderer.
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(-1.5, -1.5);
}

/// OCCT's display code meshes shapes with whichever mesher is registered. The standard one registers
/// itself, but a static build such as the iPad app drops that code because nothing else calls it.
void EnsureMesher() {
    if (BRepMesh_DiscretAlgoFactory::DefaultFactory().IsNull()) {
        // The constructor registers the object, and the registry keeps it.
        const opencascade::handle<BRepMesh_DiscretAlgoFactory> mesher = new BRepMesh_IncrementalMeshFactory();
    }
}

using Point = std::array<double, 3>;

Point ToPoint(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// A box around points.
struct Box {
    Point low{};
    Point high{};
    bool empty = true;

    void Add(const Point& p) {
        for (std::size_t i = 0; i < 3; ++i) {
            low[i] = empty ? p[i] : std::min(low[i], p[i]);
            high[i] = empty ? p[i] : std::max(high[i], p[i]);
        }
        empty = false;
    }
};

/// What a face or an edge is drawn with. Without points it is not drawn.
struct PickPart {
    std::vector<Point> points;
    std::vector<std::array<int, 3>> triangles; // Of a face. An edge is the line through its points.
    Box box;
};

/// The triangles and lines of a body, for what the picker of OCCT cannot do: selecting with a window
/// and through the model.
struct PickShapes {
    std::vector<PickPart> faces; // In the order of the faces of the body
    std::vector<PickPart> edges;
    Box box;
};

/// What all copies of one part share in the picture.
struct SharedLook {
    kernel::Shape original; // Kept alive so a new shape can never reuse its address
    TopoDS_Shape occtShape; // With its triangles
    vtkSmartPointer<vtkPolyData> faces;
    vtkSmartPointer<vtkPolyData> edges;
};

/// The same triangles or lines at another place. Only the points and the normals take memory again.
vtkSmartPointer<vtkPolyData> MovedMesh(vtkPolyData* mesh, const gp_Trsf& to) {
    auto moved = vtkSmartPointer<vtkPolyData>::New();
    moved->ShallowCopy(mesh);
    const auto move = [&to](vtkDataArray* from, bool isDirection) {
        vtkNew<vtkFloatArray> out;
        out->SetName(from->GetName());
        out->SetNumberOfComponents(3);
        out->SetNumberOfTuples(from->GetNumberOfTuples());
        float* next = out->GetPointer(0);
        Point p{};
        for (vtkIdType i = 0; i < from->GetNumberOfTuples(); ++i) {
            from->GetTuple(i, p.data());
            gp_XYZ at(p[0], p[1], p[2]);
            if (isDirection) {
                at.Multiply(to.HVectorialPart());
            } else {
                to.Transforms(at);
            }
            for (int axis = 1; axis <= 3; ++axis) {
                *next++ = static_cast<float>(at.Coord(axis));
            }
        }
        return vtkSmartPointer<vtkFloatArray>(out);
    };
    if (mesh->GetPoints()) {
        vtkNew<vtkPoints> points;
        points->SetData(move(mesh->GetPoints()->GetData(), false));
        moved->SetPoints(points);
    }
    if (auto* normals = mesh->GetPointData()->GetNormals()) {
        moved->GetPointData()->SetNormals(move(normals, true));
    }
    return moved;
}

/// The triangles that a body is drawn with.
vtkSmartPointer<vtkAlgorithm> FacesOf(IVtkTools_ShapeDataSource* source, bool isMesh) {
    // Shaded B-Rep face pipeline (polygon offset +1.0 to sit behind edges)
    vtkNew<IVtkTools_DisplayModeFilter> shaded;
    shaded->SetInputConnection(source->GetOutputPort());
    shaded->SetDisplayMode(DM_Shading);
    shaded->SetSmoothShading(true);
    if (!isMesh) {
        return shaded.Get();
    }
    // The triangles of a mesh share their corners, so without this its sharp edges would look round.
    vtkNew<vtkPolyDataNormals> normals;
    normals->SetInputConnection(shaded->GetOutputPort());
    normals->SetFeatureAngle(30.0); // As the lines of BodyLines
    normals->SplittingOn();
    normals->ConsistencyOff();
    return normals.Get();
}

/// Whether a surface goes on behind an edge as if there was none, such as where one turn of a thread
/// meets the next. Simple surfaces are left out, because the parts of a divided one are meant to be seen.
bool IsContinued(const TopoDS_Edge& edge) {
    if (BRep_Tool::MaxContinuity(edge) != GeomAbs_CN) {
        return false;
    }
    const auto& lines = Handle(BRep_TEdge)::DownCast(edge.TShape())->Curves();
    return std::any_of(lines.begin(), lines.end(), [](const auto& line) {
        return line->IsRegularity() && line->Continuity() == GeomAbs_CN && !line->Surface().IsNull() &&
               line->Surface()->IsKind(STANDARD_TYPE(Geom_BSplineSurface));
    });
}

/// Turns the edges of `IsContinued` into seams, which are not drawn.
void MarkContinuedEdges(IVtkTools_ShapeDataSource* source) {
    source->Update();
    const auto& shape = source->GetShape();
    vtkPolyData* mesh = source->GetOutput();
    auto* types = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_MESH_TYPES()));
    const auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
    if (shape.IsNull() || types == nullptr || parts == nullptr) {
        return;
    }
    std::unordered_set<vtkIdType> continued;
    for (TopExp_Explorer it(shape->GetShape(), TopAbs_EDGE); it.More(); it.Next()) {
        if (IsContinued(TopoDS::Edge(it.Current()))) {
            continued.insert(shape->GetSubShapeId(it.Current()));
        }
    }
    for (vtkIdType i = 0; !continued.empty() && i < types->GetNumberOfValues(); ++i) {
        if (types->GetValue(i) == MT_SharedEdge && continued.contains(parts->GetValue(i))) {
            types->SetValue(i, MT_SeamEdge);
        }
    }
}

/// The lines of its edges.
vtkSmartPointer<vtkAlgorithm> EdgesOf(IVtkTools_ShapeDataSource* source) {
    MarkContinuedEdges(source);
    // Crisp topological edge overlay (negative polygon offset to prevent Z-fighting)
    vtkNew<IVtkTools_DisplayModeFilter> wire;
    wire->SetInputConnection(source->GetOutputPort());
    wire->SetDisplayMode(DM_Wireframe);
    // Only real edges: no helper lines across faces and no seams around cylinders.
    auto edgeTypes = wire->MeshTypesForMode(DM_Wireframe);
    edgeTypes.Remove(MT_IsoLine);
    edgeTypes.Remove(MT_SeamEdge);
    wire->SetMeshTypesForMode(DM_Wireframe, edgeTypes);
    return wire.Get();
}

struct BodyRenderEntry {
    kernel::Shape source; // Kept alive so a new shape can never reuse its address
    std::shared_ptr<const SharedLook> shared; // With the other copies of a part, or null
    TopoDS_Shape occtShape;
    IVtkOCC_Shape::Handle ivtkShape;
    vtkSmartPointer<IVtkTools_ShapeDataSource> dataSource;
    vtkSmartPointer<vtkPolyDataMapper> shadedMapper;
    vtkSmartPointer<FaceActor> shadedActor;
    vtkSmartPointer<vtkPolyDataMapper> edgeMapper;
    vtkSmartPointer<FaceActor> edgeActor;
    vtkSmartPointer<vtkActor> cutActor; // The cut surface of a section, or null
    vtkSmartPointer<vtkActor> cutBorder; // The lines around it, or null
    std::vector<DecalLook> decals;       // Pictures on its faces, as drawn
    std::vector<vtkSmartPointer<vtkActor>> decalActors;
    std::vector<double> decalOpacities; // Of each actor, on a solid body
    double opacity = 1.0;               // Of the material
    bool faded = false;
    ShapeIndexedMap faceMap;
    ShapeIndexedMap edgeMap;
    ShapeIndexedMap vertexMap;
    std::vector<Point> corners;               // Of `vertexMap`, where the body itself is
    std::shared_ptr<const PickShapes> shapes; // Made when they are first needed
    std::vector<document::FaceRef> faceRefs;
    std::vector<document::EdgeRef> edgeRefs;
    std::vector<document::NotedThread> threads;
    std::vector<kernel::WeldSection> bead;
    bool hasOverlay = false;
    bool isMesh = false; // Triangles without surfaces
    bool isSurface = false; // Without a volume
    bool isChange = false;  // Material that a preview adds or removes, in a color of its own
    std::optional<std::array<double, 3>> tint; // Of a new body in a preview
    std::shared_ptr<const BodyLines> lines; // Made when a visual style needs them
};

struct MeshHit {
    int face = -1; // Index of the nearest face, or -1
    double distance = 0.0;
    bool startsInside = false;
};

/// Where a line meets the triangles of a mesh, between two distances from its start.
MeshHit CastRayAtMesh(const TopoDS_Shape& mesh, const gp_Lin& ray, double from, double to) {
    MeshHit hit;
    hit.distance = to;
    const gp_XYZ start = ray.Location().XYZ();
    const gp_XYZ along = ray.Direction().XYZ();
    int crossings = 0;
    int index = 0;
    for (TopExp_Explorer it(mesh, TopAbs_FACE); it.More(); it.Next(), ++index) {
        TopLoc_Location place;
        const auto triangles = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), place);
        for (int i = 1; !triangles.IsNull() && i <= triangles->NbTriangles(); ++i) {
            std::array<int, 3> corners{};
            triangles->Triangle(i).Get(corners[0], corners[1], corners[2]);
            const auto point = [&](int corner) { return triangles->Node(corner).Transformed(place).XYZ(); };
            const gp_XYZ a = point(corners[0]);
            const gp_XYZ ab = point(corners[1]) - a;
            const gp_XYZ ac = point(corners[2]) - a;
            const gp_XYZ across = along.Crossed(ac);
            const double facing = ab.Dot(across);
            if (facing == 0.0) {
                continue;
            }
            const gp_XYZ offset = start - a;
            const double u = offset.Dot(across) / facing;
            const gp_XYZ turned = offset.Crossed(ab);
            const double v = along.Dot(turned) / facing;
            const double distance = ac.Dot(turned) / facing;
            if (u < 0.0 || v < 0.0 || u + v > 1.0 || distance < from) {
                continue;
            }
            ++crossings;
            if (distance < hit.distance) {
                hit.distance = distance;
                hit.face = index;
            }
        }
    }
    hit.startsInside = crossings % 2 != 0;
    return hit;
}

/// The triangles that a face is drawn with.
PickPart PartOfFace(const TopoDS_Face& face) {
    PickPart part;
    TopLoc_Location place;
    const auto mesh = BRep_Tool::Triangulation(face, place);
    if (mesh.IsNull()) {
        return part;
    }
    part.points.reserve(static_cast<std::size_t>(mesh->NbNodes()));
    for (int i = 1; i <= mesh->NbNodes(); ++i) {
        part.points.push_back(ToPoint(mesh->Node(i).Transformed(place)));
        part.box.Add(part.points.back());
    }
    part.triangles.reserve(static_cast<std::size_t>(mesh->NbTriangles()));
    for (int i = 1; i <= mesh->NbTriangles(); ++i) {
        std::array<int, 3> corners{};
        mesh->Triangle(i).Get(corners[0], corners[1], corners[2]);
        part.triangles.push_back({corners[0] - 1, corners[1] - 1, corners[2] - 1});
    }
    return part;
}

/// The line that an edge is drawn with.
PickPart PartOfEdge(const TopoDS_Edge& edge) {
    PickPart part;
    const auto add = [&part](const gp_Pnt& p) {
        part.points.push_back(ToPoint(p));
        part.box.Add(part.points.back());
    };
    opencascade::handle<Poly_PolygonOnTriangulation> line;
    opencascade::handle<Poly_Triangulation> mesh;
    TopLoc_Location place;
    BRep_Tool::PolygonOnTriangulation(edge, line, mesh, place);
    if (!line.IsNull() && !mesh.IsNull()) {
        for (int i = 1; i <= line->NbNodes(); ++i) {
            add(mesh->Node(line->Node(i)).Transformed(place));
        }
        return part;
    }
    if (const auto own = BRep_Tool::Polygon3D(edge, place); !own.IsNull()) {
        for (int i = 1; i <= own->NbNodes(); ++i) {
            add(own->Nodes().Value(i).Transformed(place));
        }
        return part;
    }
    try {
        // An edge of no face has no line yet.
        const BRepAdaptor_Curve curve(edge);
        const double from = curve.FirstParameter();
        const double to = curve.LastParameter();
        constexpr int kSteps = 24;
        for (int i = 0; i <= kSteps && !Precision::IsInfinite(from) && !Precision::IsInfinite(to); ++i) {
            add(curve.Value(from + (to - from) * i / kSteps));
        }
    } catch (const Standard_Failure&) {
        part = {};
    }
    return part;
}

std::shared_ptr<const PickShapes> MakePickShapes(const ShapeIndexedMap& faceMap, const ShapeIndexedMap& edgeMap) {
    auto shapes = std::make_shared<PickShapes>();
    // The seam of a cylinder is an edge of the shape, but no edge that is drawn.
    std::unordered_set<int> seams;
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(i));
        shapes->faces.push_back(PartOfFace(face));
        for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
            if (BRep_Tool::IsClosed(TopoDS::Edge(it.Current()), face)) {
                seams.insert(edgeMap.FindIndex(it.Current()));
            }
        }
    }
    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(i));
        const bool drawn = !BRep_Tool::Degenerated(edge) && !seams.contains(i) && !IsContinued(edge);
        shapes->edges.push_back(drawn ? PartOfEdge(edge) : PickPart{});
    }
    for (const auto* parts : {&shapes->faces, &shapes->edges}) {
        for (const PickPart& part : *parts) {
            if (!part.box.empty) {
                shapes->box.Add(part.box.low);
                shapes->box.Add(part.box.high);
            }
        }
    }
    return shapes;
}

/// True when a line meets the box within `reach` of its start.
bool MeetsBox(const Box& box, const gp_Lin& ray, double reach) {
    if (box.empty) {
        return false;
    }
    const Point start = ToPoint(ray.Location());
    const Point along{ray.Direction().X(), ray.Direction().Y(), ray.Direction().Z()};
    double from = 0.0;
    double to = reach;
    for (std::size_t i = 0; i < 3; ++i) {
        const double margin = 1.0e-7 * (1.0 + box.high[i] - box.low[i]);
        const double low = box.low[i] - margin - start[i];
        const double high = box.high[i] + margin - start[i];
        if (std::abs(along[i]) < 1.0e-12) {
            if (low > 0.0 || high < 0.0) {
                return false;
            }
            continue;
        }
        from = std::max(from, std::min(low / along[i], high / along[i]));
        to = std::min(to, std::max(low / along[i], high / along[i]));
    }
    return from <= to;
}

/// How far from its start a line first meets the triangles of a face, at a place that `counts`.
/// Negative when it does not.
template <typename Counts>
double NearestHit(const PickPart& part, const gp_Lin& ray, double reach, const Counts& counts) {
    double nearest = -1.0;
    if (!MeetsBox(part.box, ray, reach)) {
        return nearest;
    }
    const gp_XYZ start = ray.Location().XYZ();
    const gp_XYZ along = ray.Direction().XYZ();
    const auto point = [&part](int corner) {
        const Point& p = part.points[static_cast<std::size_t>(corner)];
        return gp_XYZ(p[0], p[1], p[2]);
    };
    for (const auto& triangle : part.triangles) {
        const gp_XYZ a = point(triangle[0]);
        const gp_XYZ ab = point(triangle[1]) - a;
        const gp_XYZ ac = point(triangle[2]) - a;
        const gp_XYZ across = along.Crossed(ac);
        const double facing = ab.Dot(across);
        if (facing == 0.0) {
            continue;
        }
        const gp_XYZ offset = start - a;
        const double u = offset.Dot(across) / facing;
        const gp_XYZ turned = offset.Crossed(ab);
        const double v = along.Dot(turned) / facing;
        const double distance = ac.Dot(turned) / facing;
        if (u < 0.0 || v < 0.0 || u + v > 1.0 || distance < 0.0 || distance > reach) {
            continue;
        }
        if ((nearest < 0.0 || distance < nearest) && counts(distance)) {
            nearest = distance;
        }
    }
    return nearest;
}

struct LineActor {
    vtkSmartPointer<vtkPolyDataMapper> mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    vtkSmartPointer<vtkActor> actor = vtkSmartPointer<vtkActor>::New();

    LineActor() {
        actor->SetMapper(mapper);
        actor->PickableOff();
        actor->VisibilityOff();
        actor->GetProperty()->SetLighting(false);
    }

    void SetLines(const std::vector<std::vector<kernel::Vec3>>& lines) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        for (const auto& line : lines) {
            cells->InsertNextCell(static_cast<int>(line.size()));
            for (const auto& p : line) {
                cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
            }
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetLines(cells);
        mapper->SetInputData(data);
    }

    void SetDots(const std::vector<kernel::Vec3>& dots) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        for (const auto& p : dots) {
            cells->InsertNextCell(1);
            cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetVerts(cells);
        mapper->SetInputData(data);
    }
};

/// The finish of Realistic for bodies without one of their own.
const PbrMaterialSpec& PlainFinish() {
    static const PbrMaterialSpec finish{"plain", "Plain", {0.62, 0.67, 0.73}, 0.35, 0.34, 1.0, 0.25, 0.1, {}};
    return finish;
}

/// Turns and moves something from the origin and the axes of the model to this place.
vtkSmartPointer<vtkMatrix4x4> MatrixOf(const kernel::Plane3& place) {
    const auto& [o, z, x] = place;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    auto matrix = vtkSmartPointer<vtkMatrix4x4>::New();
    int column = 0;
    for (const kernel::Vec3& axis : {x, y, z, o}) {
        matrix->SetElement(0, column, axis.x);
        matrix->SetElement(1, column, axis.y);
        matrix->SetElement(2, column, axis.z);
        ++column;
    }
    return matrix;
}

} // namespace

struct ModelScene::Impl {
    vtkSmartPointer<vtkRenderer> renderer;
    vtkSmartPointer<IVtkTools_ShapePicker> shapePicker;
    vtkSmartPointer<vtkActor> highlightActor;
    vtkSmartPointer<vtkPolyDataMapper> highlightMapper;
    vtkSmartPointer<vtkActor> hoverActor;
    vtkSmartPointer<vtkPolyDataMapper> hoverMapper;

    std::unordered_map<std::string, BodyRenderEntry> bodies;
    std::unordered_map<const kernel::ShapeImpl*, std::weak_ptr<const SharedLook>> sharedLooks; // By the original
    std::unordered_set<std::string> hidden; // Those in `askedToHide`, and surfaces when none are shown
    std::unordered_set<std::string> askedToHide;
    ObjectVisibility kinds;
    std::string replaced;
    std::unordered_map<std::string, gp_Trsf> shifted; // Where bodies are drawn, from their own place
    std::vector<BodyShift> exploded;
    bool showsTrails = true; // Of the exploded view
    LineActor trails; // Of the exploded view
    std::vector<BodyRenderEntry> preview;
    std::vector<BodyRenderEntry> surroundings;
    std::vector<BodyRenderEntry> hanging; // On the pointer
    std::vector<std::string> ghosts;
    std::vector<AreaGeometry> areas;
    std::vector<TopoDS_Face> areaFaces; // As drawn, one for each of `areas`
    vtkSmartPointer<vtkActor> areaActor;
    std::unique_ptr<HandleLayer> handles;

    std::vector<SketchGeometry> sketches;
    std::string openSketch;
    LineActor sketchLines;
    LineActor previewLines; // Of a 3D sketch
    LineActor helperLines;
    LineActor chosenLines;
    LineActor guideDots;
    LineActor chosenDots;
    std::unique_ptr<AnnotationLayer> annotations;
    std::unique_ptr<DatumLayer> datums;
    std::unique_ptr<LineLayer> bodyLines;
    std::unique_ptr<BodyGroups> faceGroups;
    std::unique_ptr<BodyGroups> edgeGroups;
    std::unique_ptr<GroundLayer> ground;
    std::unique_ptr<CloudLayer> clouds;
    std::unique_ptr<PartLayer> coloredParts;
    std::unique_ptr<SectionHandle> handle;
    std::unique_ptr<ShadowMaps> maps;
    GroundAndShadows shadows;
    bool layersChanged = true; // The lines and the ground have to follow the bodies
    vtkSmartPointer<vtkTexture> paper;
    unsigned long beforeRender = 0;
    double pickRadius = 2.0;
    std::vector<select::Seen> scratch; // The points of one face or edge on their way to the screen
    vtkSmartPointer<vtkActor> painting; // Null without one
    std::vector<drawing::ModelAnnotation> annotated; // What the layer shows without a stand-in
    std::optional<StandIn> standIn;
    vtkSmartPointer<vtkActor> standInFaces;
    vtkSmartPointer<vtkPoints> standInPoints;
    vtkSmartPointer<vtkFloatArray> standInNormals;
    std::array<LineActor, 3> standInLines; // Edges, marks and strong marks
    LineActor gridLines;
    LineActor gridAxes;
    double gridSize = 0.0;
    kernel::Plane3 gridPlane;
    bool datumsVisible = true;
    SceneStyle style = SceneStyle::Backdrop;
    std::optional<LightingPreset> finishLight; // See SetFinishLight
    double backdrop[2][3]{};
    bool backdropGradient = false;

    SelectionInfo selection{};
    std::vector<SelectionInfo> items; // Everything selected. `selection` is the last one.
    std::optional<SectionView> section;
    std::optional<kernel::Plane3> firstPlane; // Of the section
    // Their normals point to what stays.
    std::array<vtkSmartPointer<vtkPlane>, 2> cutPlanes{vtkSmartPointer<vtkPlane>::New(), vtkSmartPointer<vtkPlane>::New()};

    SelectionInfo hover;
    SelectionFilter filter = SelectionFilter::FacesAndEdges;
    DisplayMode displayMode = DisplayMode::ShadedWithEdges;
    const PbrMaterialSpec* appearance = nullptr; // Null for the plain appearance
    std::unordered_map<std::string, BodyLook> looks;
    std::array<vtkSmartPointer<vtkActor2D>, 2> centerMark; // Null without one
    vtkSmartPointer<vtkActor> frames;                      // The same
    std::vector<kernel::Plane3> framePlaces;
    vtkSmartPointer<vtkActor> previewFrame;

    /// Replaces the axes in `actor`.
    void DrawFrames(vtkSmartPointer<vtkActor>& actor, const std::vector<kernel::Plane3>& places) {
        if (actor) {
            renderer->RemoveActor(actor);
            actor = nullptr;
        }
        if (places.empty()) {
            return;
        }
        vtkBoundingBox all;
        for (const auto& [id, entry] : bodies) {
            all.AddBounds(entry.shadedActor->GetBounds());
        }
        const double length = std::max(0.08 * (all.IsValid() ? all.GetDiagonalLength() : 0.0), 1.0);
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> lines;
        vtkNew<vtkUnsignedCharArray> colors;
        colors->SetNumberOfComponents(3);
        for (const auto& place : places) {
            const auto& x = place.xDir;
            const auto& z = place.normal;
            const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
            const auto& o = place.origin;
            const vtkIdType start = points->InsertNextPoint(o.x, o.y, o.z);
            for (const auto& [axis, color, factor] : {std::tuple{x, std::array{214, 48, 49}, 1.0}, std::tuple{y, std::array{39, 158, 80}, 1.0},
                                                      std::tuple{z, std::array{21, 101, 216}, 1.5}}) { // Z is the axis of a joint.
                const double reach = length * factor;
                const vtkIdType end = points->InsertNextPoint(o.x + axis.x * reach, o.y + axis.y * reach, o.z + axis.z * reach);
                lines->InsertNextCell({start, end});
                colors->InsertNextTuple3(color[0], color[1], color[2]);
            }
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetLines(lines);
        data->GetCellData()->SetScalars(colors);
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(data);
        actor = vtkSmartPointer<vtkActor>::New();
        actor->SetMapper(mapper);
        actor->GetProperty()->SetLineWidth(3.0);
        actor->GetProperty()->LightingOff();
        actor->PickableOff();
        renderer->AddActor(actor);
    }
    IVtk_IdType nextShapeId = 1;
    bool hasCamera = false;
    bool originFramed = false; // Of a scene without bodies

    void BuildHighlight(vtkSmartPointer<vtkActor>& actor, vtkSmartPointer<vtkPolyDataMapper>& mapper) {
        mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        // Together with the global values this leaves out the slope, or a face that is seen from its
        // edge would show through the ones in front of it.
        mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.0, -4.0);
        mapper->SetRelativeCoincidentTopologyLineOffsetParameters(-3.0, -3.0);
        mapper->SetRelativeCoincidentTopologyPointOffsetParameter(-3.0);
        mapper->ScalarVisibilityOff();

        actor = vtkSmartPointer<vtkActor>::New();
        actor->SetMapper(mapper);
        actor->PickableOff();
        actor->VisibilityOff();
        actor->GetProperty()->SetLighting(false);
        renderer->AddActor(actor);
    }

    void DrawAreas() {
        areaFaces.clear();
        vtkNew<vtkAppendPolyData> all;
        for (const auto& area : areas) {
            const TopoDS_Shape face = CopyForDisplay(area.face);
            areaFaces.push_back(face.IsNull() ? TopoDS_Face() : TopoDS::Face(face));
            if (face.IsNull()) {
                continue;
            }
            vtkNew<IVtkTools_ShapeDataSource> source;
            source->SetShape(new IVtkOCC_Shape(face));
            source->Update();
            vtkNew<IVtkTools_DisplayModeFilter> shown;
            shown->SetInputConnection(source->GetOutputPort());
            shown->SetDisplayMode(DM_Shading);
            shown->Update();
            all->AddInputData(shown->GetOutput());
        }
        if (areaActor) {
            renderer->RemoveActor(areaActor);
            areaActor = nullptr;
        }
        if (areas.empty()) {
            return;
        }
        all->Update();
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(all->GetOutput());
        mapper->ScalarVisibilityOff();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(0.0, -1.0);
        areaActor = vtkSmartPointer<vtkActor>::New();
        areaActor->SetMapper(mapper);
        areaActor->PickableOff();
        areaActor->GetProperty()->SetLighting(false);
        areaActor->GetProperty()->SetColor(0.42, 0.62, 0.86);
        areaActor->GetProperty()->SetOpacity(0.30);
        renderer->AddActor(areaActor);
    }

    [[nodiscard]] const TopoDS_Face* AreaFace(const SelectionInfo& item) const {
        for (std::size_t i = 0; i < areas.size(); ++i) {
            if (areas[i].sketchId == item.bodyId && areas[i].index == item.occtIndex && !areaFaces[i].IsNull()) {
                return &areaFaces[i];
            }
        }
        return nullptr;
    }

    /// The nearest area under a point, and how far it is.
    std::pair<SelectionInfo, double> PickArea(double x, double y) const {
        std::pair<SelectionInfo, double> best;
        const auto toWorld = [&](double z) {
            renderer->SetDisplayPoint(x, y, z);
            renderer->DisplayToWorld();
            std::array<double, 4> at{};
            renderer->GetWorldPoint(at.data());
            return gp_Pnt(at[0] / at[3], at[1] / at[3], at[2] / at[3]);
        };
        const gp_Pnt from = toWorld(0.0);
        const gp_Pnt to = toWorld(1.0);
        double nearest = from.Distance(to);
        if (nearest <= 0.0) {
            return best;
        }
        const gp_Lin ray(from, gp_Dir(gp_Vec(from, to)));
        for (std::size_t i = 0; i < areas.size(); ++i) {
            if (areaFaces[i].IsNull()) {
                continue;
            }
            IntCurvesFace_ShapeIntersector hits;
            hits.Load(areaFaces[i], 1.0e-7);
            hits.Perform(ray, 0.0, nearest);
            for (int hit = 1; hits.IsDone() && hit <= hits.NbPnt(); ++hit) {
                if (hits.WParameter(hit) < nearest) {
                    nearest = hits.WParameter(hit);
                    best = {AreaItem(areas[i].sketchId, areas[i].index), nearest};
                }
            }
        }
        return best;
    }

    void AddLineActors() {
        gridLines.actor->GetProperty()->SetColor(0.80, 0.82, 0.85);
        gridAxes.actor->GetProperty()->SetColor(0.62, 0.65, 0.70);
        sketchLines.actor->GetProperty()->SetColor(0.15, 0.39, 0.92);
        sketchLines.actor->GetProperty()->SetLineWidth(2.5);
        trails.actor->GetProperty()->SetColor(0.52, 0.58, 0.64);
        trails.actor->GetProperty()->SetLineWidth(1.5);
        standInLines[1].actor->GetProperty()->SetLineWidth(2.0);
        standInLines[2].actor->GetProperty()->SetLineWidth(5.0);
        previewLines.actor->GetProperty()->SetColor(0.08, 0.40, 0.85);
        previewLines.actor->GetProperty()->SetLineWidth(3.0);
        helperLines.actor->GetProperty()->SetColor(0.72, 0.43, 0.0);
        helperLines.actor->GetProperty()->SetLineWidth(1.5);
        chosenLines.actor->GetProperty()->SetColor(0.93, 0.45, 0.05);
        chosenLines.actor->GetProperty()->SetLineWidth(5.0);
        guideDots.actor->GetProperty()->SetColor(0.08, 0.40, 0.85);
        guideDots.actor->GetProperty()->SetPointSize(8.0);
        chosenDots.actor->GetProperty()->SetColor(0.93, 0.45, 0.05);
        chosenDots.actor->GetProperty()->SetPointSize(11.0);
        for (LineActor* line : {&previewLines, &helperLines, &chosenLines, &guideDots, &chosenDots}) {
            // In front of the body that they lie on or in
            line->mapper->SetResolveCoincidentTopologyToPolygonOffset();
            line->mapper->SetRelativeCoincidentTopologyLineOffsetParameters(0.0, -33000.0);
            line->mapper->SetRelativeCoincidentTopologyPointOffsetParameter(-33000.0);
            renderer->AddActor(line->actor);
        }
        for (LineActor* line : {&gridLines, &gridAxes, &sketchLines, &trails, &standInLines[0], &standInLines[1], &standInLines[2]}) {
            renderer->AddActor(line->actor);
        }
        // The grid must neither shrink the model when fitting the view nor hide its base.
        gridLines.actor->UseBoundsOff();
        gridAxes.actor->UseBoundsOff();
    }

    [[nodiscard]] bool IsHidden(const std::string& bodyId) const { return standIn || hidden.contains(bodyId); }

    /// Puts the points of the stand-in where they are now.
    void PlaceStandIn() {
        for (std::size_t i = 0; i < standIn->points.size(); ++i) {
            standInPoints->SetPoint(static_cast<vtkIdType>(i), standIn->points[i].data());
            standInNormals->SetTypedTuple(static_cast<vtkIdType>(i), standIn->normals[i].data());
        }
        standInPoints->Modified();
        standInNormals->Modified();
    }

    /// Lines between points of the stand-in. They move along with its faces.
    void SetStandInLines(LineActor& line, const std::vector<std::vector<std::uint32_t>>& paths,
                         const std::vector<std::array<std::uint8_t, 3>>& colors) {
        vtkNew<vtkCellArray> cells;
        for (const auto& path : paths) {
            cells->InsertNextCell(static_cast<int>(path.size()));
            for (const auto point : path) {
                cells->InsertCellPoint(static_cast<vtkIdType>(point));
            }
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(standInPoints);
        data->SetLines(cells);
        if (!colors.empty()) {
            vtkNew<vtkUnsignedCharArray> shades;
            shades->SetNumberOfComponents(3);
            for (const auto& color : colors) {
                shades->InsertNextTypedTuple(color.data());
            }
            data->GetCellData()->SetScalars(shades);
        }
        line.mapper->SetInputData(data);
        line.actor->SetVisibility(paths.empty() ? 0 : 1);
    }

    void DrawSketches() {
        std::vector<std::vector<kernel::Vec3>> lines;
        for (const auto& sketch : sketches) {
            if (!standIn && sketch.id != openSketch) {
                lines.insert(lines.end(), sketch.lines.begin(), sketch.lines.end());
            }
        }
        sketchLines.SetLines(lines);
        sketchLines.actor->SetVisibility(lines.empty() || !kinds.sketches ? 0 : 1);
    }

    void ShowDatumLayer() {
        datums->SetVisible(datumsVisible);
        datums->SetOriginVisible(style != SceneStyle::Paper); // The grid stands for it.
    }

    /// Makes the planes and axes of the origin a little larger than the model.
    void UpdateDatumReach() {
        kernel::Vec3 low{};
        kernel::Vec3 high{};
        for (const auto& [id, entry] : bodies) {
            const double* b = entry.shadedActor->GetMapper()->GetBounds();
            if (b && vtkMath::AreBoundsInitialized(b)) {
                low = {std::min(low.x, b[0]), std::min(low.y, b[2]), std::min(low.z, b[4])};
                high = {std::max(high.x, b[1]), std::max(high.y, b[3]), std::max(high.z, b[5])};
            }
        }
        const double size = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
        const double margin = size > 0.0 ? 0.2 * size : kEmptyReach;
        datums->SetReach({low.x - margin, low.y - margin, low.z - margin}, {high.x + margin, high.y + margin, high.z + margin});
    }

    /// Moves the camera so that the model fits in the view, or the origin when there is no model.
    void FitCamera() {
        datums->SetCounted(false);
        std::array<double, 6> box{};
        renderer->ComputeVisiblePropBounds(box.data());
        if (!vtkMath::AreBoundsInitialized(box.data())) {
            datums->SetCounted(true);
            renderer->ComputeVisiblePropBounds(box.data());
        }
        if (!vtkMath::AreBoundsInitialized(box.data())) { // An empty part on paper shows only the grid.
            box = {-kEmptyReach, kEmptyReach, -kEmptyReach, kEmptyReach, -kEmptyReach, kEmptyReach};
        }
        renderer->ResetCamera(box.data());
        datums->SetCounted(true); // Or the planes would be cut off where the model ends.
        renderer->ResetCameraClippingRange();
    }

    /// Makes the grid reach well beyond the model.
    void UpdateGrid() {
        if (style != SceneStyle::Paper) {
            return;
        }
        double reach = 50.0;
        for (const auto& [id, entry] : bodies) {
            const double* b = entry.shadedActor->GetBounds();
            for (int i = 0; b && i < 4; ++i) {
                reach = std::max(reach, std::abs(b[i]));
            }
        }
        if (const double seen = 0.25 * renderer->GetActiveCamera()->GetDistance(); bodies.empty() && seen > 10.0 * reach) {
            reach = seen; // An empty building is seen from far away.
        }
        const double step = GridStep(reach);
        const double size = step * std::ceil(3.0 * reach / step);
        if (size == gridSize) {
            return;
        }
        gridSize = size;
        const auto at = [this](double u, double v) {
            const auto& [origin, n, x] = gridPlane;
            const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
            return kernel::Vec3{origin.x + u * x.x + v * y.x, origin.y + u * x.y + v * y.y, origin.z + u * x.z + v * y.z};
        };
        std::vector<std::vector<kernel::Vec3>> lines;
        const int count = static_cast<int>(std::lround(size / step));
        for (int i = -count; i <= count; ++i) {
            if (i != 0) {
                lines.push_back({at(i * step, -size), at(i * step, size)});
                lines.push_back({at(-size, i * step), at(size, i * step)});
            }
        }
        gridLines.SetLines(lines);
        gridAxes.SetLines({{at(0.0, -size), at(0.0, size)}, {at(-size, 0.0), at(size, 0.0)}});
    }

    void RemoveActors(BodyRenderEntry& entry) {
        shapePicker->RemoveSelectableActor(entry.shadedActor);
        renderer->RemoveActor(entry.shadedActor);
        renderer->RemoveActor(entry.edgeActor);
        for (const auto& actor : entry.decalActors) {
            renderer->RemoveActor(actor);
        }
        RemoveCut(entry);
    }

    void RemoveCut(BodyRenderEntry& entry) {
        if (entry.cutActor) {
            renderer->RemoveActor(entry.cutActor);
            renderer->RemoveActor(entry.cutBorder);
            entry.cutActor = nullptr;
            entry.cutBorder = nullptr;
        }
    }

    [[nodiscard]] Cut CurrentCut() const {
        Cut cut;
        if (section) {
            cut.planes.push_back(cutPlanes[0]);
            if (section->HasTwoPlanes()) {
                cut.planes.push_back(cutPlanes[1]);
            }
            cut.either = section->kind == SectionView::Kind::ThreeQuarter;
        }
        return cut;
    }

    /// The surface where one plane cuts a mesh, as far as the other plane leaves it there.
    vtkSmartPointer<vtkPolyData> CutSurface(vtkPolyData* mesh, vtkPlane* plane, vtkPlane* other, bool either) const {
        vtkNew<vtkCutter> outline;
        outline->SetInputData(mesh);
        outline->SetCutFunction(plane);
        outline->GenerateCutScalarsOff();
        // Every face has a mesh of its own, so the pieces of the outline have to be joined.
        vtkNew<vtkCleanPolyData> joined;
        joined->SetInputConnection(outline->GetOutputPort());
        joined->ToleranceIsAbsoluteOn();
        joined->SetAbsoluteTolerance(1.0e-6 * std::max(mesh->GetLength(), 1.0));
        vtkNew<vtkContourTriangulator> filled;
        filled->SetInputConnection(joined->GetOutputPort());
        filled->Update();
        if (!other || filled->GetOutput()->GetNumberOfCells() == 0) {
            return filled->GetOutput();
        }
        vtkNew<vtkClipPolyData> clipped;
        clipped->SetInputConnection(filled->GetOutputPort());
        clipped->SetClipFunction(other);
        clipped->SetInsideOut(either ? 1 : 0);
        vtkNew<vtkTriangleFilter> triangles;
        triangles->SetInputConnection(clipped->GetOutputPort());
        triangles->PassLinesOff();
        triangles->PassVertsOff();
        triangles->Update();
        return triangles->GetOutput();
    }

    /// Cuts one body open at the section planes, and fills the cut.
    void CutBody(BodyRenderEntry& entry) {
        RemoveCut(entry);
        const Cut cut = CurrentCut();
        CutActor(entry.shadedActor, cut);
        CutActor(entry.edgeActor, cut);
        for (const auto& actor : entry.decalActors) {
            CutActor(actor, cut);
        }
        layersChanged = true;
        if (cut.planes.empty()) {
            return;
        }
        entry.shadedMapper->GetInputAlgorithm()->Update();
        vtkNew<vtkPolyData> mesh;
        mesh->ShallowCopy(entry.shadedMapper->GetInput());
        if (mesh->GetNumberOfPoints() == 0) {
            return;
        }
        vtkNew<vtkAppendPolyData> filled;
        const bool isPair = cut.planes.size() == 2;
        for (std::size_t i = 0; i < cut.planes.size(); ++i) {
            filled->AddInputData(CutSurface(mesh, cut.planes[i], isPair ? cut.planes[1 - i] : nullptr, cut.either));
        }
        filled->Update();
        if (filled->GetOutput()->GetNumberOfCells() == 0) {
            return;
        }
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(filled->GetOutput());
        mapper->ScalarVisibilityOff();
        entry.cutActor = vtkSmartPointer<vtkActor>::New();
        entry.cutActor->SetMapper(mapper);
        entry.cutActor->PickableOff();
        entry.cutActor->UseBoundsOff();
        ColorCut(entry);
        entry.cutActor->GetProperty()->SetLighting(false);
        entry.cutActor->SetVisibility(entry.shadedActor->GetVisibility());
        renderer->AddActor(entry.cutActor);

        vtkNew<vtkCleanPolyData> whole;
        whole->SetInputData(filled->GetOutput());
        vtkNew<vtkFeatureEdges> border;
        border->SetInputConnection(whole->GetOutputPort());
        border->FeatureEdgesOff();
        border->ManifoldEdgesOff();
        border->NonManifoldEdgesOff();
        border->ColoringOff();
        border->Update();
        vtkNew<vtkPolyDataMapper> lineMapper;
        lineMapper->SetInputData(border->GetOutput());
        lineMapper->ScalarVisibilityOff();
        lineMapper->SetResolveCoincidentTopologyToPolygonOffset();
        lineMapper->SetRelativeCoincidentTopologyLineOffsetParameters(-2.0, -2.0);
        entry.cutBorder = vtkSmartPointer<vtkActor>::New();
        entry.cutBorder->SetMapper(lineMapper);
        entry.cutBorder->PickableOff();
        entry.cutBorder->UseBoundsOff();
        entry.cutBorder->GetProperty()->SetColor(0.12, 0.16, 0.22);
        entry.cutBorder->GetProperty()->SetLineWidth(1.25);
        entry.cutBorder->GetProperty()->SetLighting(false);
        renderer->AddActor(entry.cutBorder);
        ShowCut(entry, entry.cutActor->GetVisibility() != 0);
    }

    void ShowCut(const BodyRenderEntry& entry, bool on) const {
        if (entry.cutActor) {
            const StyleParts parts = PartsOf(displayMode);
            entry.cutActor->SetVisibility(on ? 1 : 0);
            entry.cutBorder->SetVisibility(on && (parts.edges || parts.outlines) ? 1 : 0);
        }
    }

    void ColorCut(const BodyRenderEntry& entry) const {
        if (entry.cutActor && PartsOf(displayMode).faces == FaceLook::Gray) {
            entry.cutActor->GetProperty()->SetColor(0.74, 0.74, 0.74);
        } else if (entry.cutActor) {
            entry.cutActor->GetProperty()->SetColor(0.95, 0.70, 0.42);
        }
    }

    /// Above zero for what stays, below zero for what is cut away.
    [[nodiscard]] double SideOf(double x, double y, double z) const {
        if (!section) {
            return 1.0;
        }
        const double first = cutPlanes[0]->EvaluateFunction(x, y, z);
        if (!section->HasTwoPlanes()) {
            return first;
        }
        const double second = cutPlanes[1]->EvaluateFunction(x, y, z);
        return section->kind == SectionView::Kind::ThreeQuarter ? std::max(first, second) : std::min(first, second);
    }

    [[nodiscard]] bool IsCutAway(const std::array<double, 3>& point) const {
        return SideOf(point[0], point[1], point[2]) < -1.0e-9;
    }

    /// The parts of a line that are not cut away, as distances from its start, from near to far.
    [[nodiscard]] std::vector<std::pair<double, double>> KeptParts(const gp_Pnt& start, const gp_Pnt& end) const {
        const double length = start.Distance(end);
        std::vector<double> ends{0.0};
        for (std::size_t i = 0; section && i < (section->HasTwoPlanes() ? 2U : 1U); ++i) {
            const double a = cutPlanes[i]->EvaluateFunction(start.X(), start.Y(), start.Z());
            const double b = cutPlanes[i]->EvaluateFunction(end.X(), end.Y(), end.Z());
            if ((a < 0.0) != (b < 0.0)) {
                ends.push_back(length * a / (a - b));
            }
        }
        ends.push_back(length);
        std::sort(ends.begin(), ends.end());
        std::vector<std::pair<double, double>> parts;
        for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
            const double t = 0.5 * (ends[i] + ends[i + 1]) / length;
            if (SideOf(start.X() + t * (end.X() - start.X()), start.Y() + t * (end.Y() - start.Y()),
                       start.Z() + t * (end.Z() - start.Z())) < 0.0) {
                continue;
            }
            if (!parts.empty() && parts.back().second == ends[i]) {
                parts.back().second = ends[i + 1];
            } else {
                parts.emplace_back(ends[i], ends[i + 1]);
            }
        }
        return parts;
    }

    /// Gives faces the colors that the look of the body has for them.
    void PaintFaces(const std::string& id, BodyRenderEntry& entry) {
        if (entry.hasOverlay) {
            return;
        }
        const auto own = looks.find(id);
        auto* mapper = entry.shadedMapper.Get();
        if (own == looks.end() || own->second.faces.empty()) {
            mapper->ScalarVisibilityOff();
            return;
        }
        mapper->Update();
        vtkPolyData* mesh = mapper->GetInput();
        const auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
        if (!parts) {
            return;
        }
        const auto bytes = [](const double* color) {
            std::array<unsigned char, 3> made{};
            for (std::size_t i = 0; i < 3; ++i) {
                made[i] = static_cast<unsigned char>(std::lround(255.0 * std::clamp(color[i], 0.0, 1.0)));
            }
            return made;
        };
        std::map<vtkIdType, std::array<unsigned char, 3>> colorOf;
        for (const auto& [face, color] : own->second.faces) {
            if (face >= 0 && face < entry.faceMap.Extent()) {
                colorOf[entry.ivtkShape->GetSubShapeId(entry.faceMap.FindKey(face + 1))] = bytes(color.data());
            }
        }
        const auto rest = bytes(entry.shadedActor->GetProperty()->GetColor());
        vtkNew<vtkUnsignedCharArray> colors;
        colors->SetName("FaceColors");
        colors->SetNumberOfComponents(3);
        colors->SetNumberOfTuples(mesh->GetNumberOfPoints());
        for (vtkIdType i = 0; i < mesh->GetNumberOfPoints(); ++i) {
            colors->SetTypedTuple(i, rest.data());
        }
        // Every face has points of its own, so the color ends at its border.
        for (vtkIdType cell = 0; cell < mesh->GetNumberOfCells(); ++cell) {
            const auto found = colorOf.find(parts->GetValue(cell));
            if (found == colorOf.end()) {
                continue;
            }
            auto* points = mesh->GetCell(cell)->GetPointIds();
            for (vtkIdType i = 0; i < points->GetNumberOfIds(); ++i) {
                colors->SetTypedTuple(points->GetId(i), found->second.data());
            }
        }
        mesh->GetPointData()->AddArray(colors);
        mapper->SetScalarModeToUsePointFieldData();
        mapper->SelectColorArray("FaceColors");
        mapper->SetColorModeToDirectScalars();
        mapper->ScalarVisibilityOn();
    }

    /// Lays the pictures of the body onto its faces.
    void DrawDecals(const std::string& id, BodyRenderEntry& entry) {
        const auto own = looks.find(id);
        const auto wanted = own == looks.end() ? std::vector<DecalLook>{} : own->second.decals;
        if (entry.decals == wanted) {
            return;
        }
        for (const auto& actor : entry.decalActors) {
            renderer->RemoveActor(actor);
        }
        entry.decalActors.clear();
        entry.decalOpacities.clear();
        entry.decals = wanted;
        entry.shadedMapper->Update();
        vtkPolyData* mesh = entry.shadedMapper->GetInput();
        const auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
        for (const auto& decal : parts ? wanted : std::vector<DecalLook>{}) {
            std::unordered_set<vtkIdType> below;
            for (const int face : decal.faces) {
                if (face >= 0 && face < entry.faceMap.Extent()) {
                    below.insert(entry.ivtkShape->GetSubShapeId(entry.faceMap.FindKey(face + 1)));
                }
            }
            const auto actor = MakeDecalActor(mesh, [&](vtkIdType cell) { return below.contains(parts->GetValue(cell)); }, decal,
                                              static_cast<int>(entry.decalActors.size()));
            if (actor) {
                actor->SetUserMatrix(entry.shadedActor->GetUserMatrix());
                CutActor(actor, CurrentCut());
                renderer->AddActor(actor);
                entry.decalActors.push_back(actor);
                entry.decalOpacities.push_back(decal.opacity);
            }
        }
        ShowDecals(id, entry);
    }

    /// They are there when the faces have their own look.
    void ShowDecals(const std::string& id, const BodyRenderEntry& entry) const {
        const FaceLook look = PartsOf(displayMode).faces;
        const bool shown = (look == FaceLook::Plain || look == FaceLook::Realistic) && entry.shadedActor->GetVisibility() != 0 && !entry.hasOverlay &&
                           std::find(ghosts.begin(), ghosts.end(), id) == ghosts.end();
        for (const auto& actor : entry.decalActors) {
            actor->SetVisibility(shown ? 1 : 0);
        }
    }

    void ApplyCurrentAppearance(const std::string& id, BodyRenderEntry& entry) {
        ApplyLook(id, entry);
        entry.opacity = entry.shadedActor->GetProperty()->GetOpacity();
        PaintFaces(id, entry);
        DrawDecals(id, entry);
        Fade(id, entry);
    }

    /// Makes a body see-through whose look asks for it.
    void Fade(const std::string& id, BodyRenderEntry& entry) const {
        const auto own = looks.find(id);
        const double share = own == looks.end() ? 1.0 : std::clamp(own->second.opacity, 0.0, 1.0);
        if (share >= 1.0 && !entry.faded) {
            return;
        }
        entry.faded = share < 1.0;
        entry.shadedActor->GetProperty()->SetOpacity(entry.opacity * share);
        if (entry.edgeActor) {
            entry.edgeActor->GetProperty()->SetOpacity(share);
        }
        for (std::size_t i = 0; i < entry.decalActors.size(); ++i) {
            entry.decalActors[i]->GetProperty()->SetOpacity(entry.decalOpacities[i] * share);
        }
    }

    void ApplyLook(const std::string& id, BodyRenderEntry& entry) {
        vtkProperty* prop = entry.shadedActor->GetProperty();
        const auto own = looks.find(id);
        const bool colored = own != looks.end() && own->second.color;
        const auto* preset = appearance;
        if (own != looks.end()) {
            const auto& wanted = own->second.preset;
            const bool onlyFaces = !colored && wanted.empty() && (!own->second.faces.empty() || !own->second.decals.empty() || own->second.opacity < 1.0);
            preset = onlyFaces ? appearance : colored || wanted.empty() || wanted == "default" ? nullptr : FindMaterialPreset(wanted);
        }
        const FaceLook look = PartsOf(displayMode).faces;
        const bool isFinish = look == FaceLook::Realistic || (look == FaceLook::Plain && preset);
        ShadeFaces(entry.shadedActor, look, isFinish ? finishLight : std::nullopt);
        if (isFinish) {
            ApplyPbrMaterial(prop, preset ? *preset : PlainFinish());
            if (colored) {
                const auto& [red, green, blue] = *own->second.color;
                prop->SetColor(red, green, blue);
            }
            return;
        }
        prop->SetInterpolationToGouraud();
        prop->SetColor(0.76, 0.80, 0.85);
        if (preset) {
            prop->SetColor(preset->baseColorRgb[0], preset->baseColorRgb[1], preset->baseColorRgb[2]);
        }
        prop->SetOpacity(1.0);
        // The light comes from the camera. Together these stay below white, so that a face seen
        // head-on keeps its color and the lines drawn on it stand out.
        prop->SetSpecular(0.05);
        prop->SetSpecularPower(28.0);
        prop->SetDiffuse(0.78);
        prop->SetAmbient(0.20);
        if (style == SceneStyle::Paper && !preset) {
            // Light bodies on the light background
            prop->SetColor(0.90, 0.92, 0.95);
            prop->SetAmbient(0.60);
            prop->SetDiffuse(0.36);
            prop->SetSpecular(0.02);
        }
        if (colored) {
            const auto& [red, green, blue] = *own->second.color;
            prop->SetColor(red, green, blue);
        }
    }

    /// What the copies of a part have in common. The first one makes it.
    std::shared_ptr<const SharedLook> SharedBy(const BodyGeometry& body) {
        const auto* origin = kernel::OriginOf(body.shape);
        if (!origin) {
            return nullptr;
        }
        auto& known = sharedLooks[origin->original.Impl().get()];
        if (auto shared = known.lock()) {
            return shared;
        }
        auto made = std::make_shared<SharedLook>();
        made->original = origin->original;
        made->occtShape = body.display ? kernel::OcctShape(body.display) : CopyForDisplay(origin->original);
        if (made->occtShape.IsNull()) {
            return nullptr;
        }
        vtkNew<IVtkTools_ShapeDataSource> source;
        source->SetShape(new IVtkOCC_Shape(made->occtShape));
        const auto faces = FacesOf(source, kernel::IsMesh(origin->original));
        const auto edges = EdgesOf(source);
        faces->Update();
        edges->Update();
        made->faces = vtkPolyData::SafeDownCast(faces->GetOutputDataObject(0));
        made->edges = vtkPolyData::SafeDownCast(edges->GetOutputDataObject(0));
        known = made;
        return made;
    }

    static void DrawRipples(BodyRenderEntry& entry) {
        if (entry.bead.empty()) {
            return;
        }
        entry.shadedMapper->Update();
        vtkPolyData* mesh = entry.shadedMapper->GetInput();
        std::vector<TopoDS_Face> faces;
        for (int i = 1; i <= entry.faceMap.Extent(); ++i) {
            faces.push_back(TopoDS::Face(entry.faceMap.FindKey(i)));
        }
        const auto rippled = WithRipples(mesh, entry.bead, faces, [&](const TopoDS_Face& face) { return entry.ivtkShape->GetSubShapeId(face); });
        if (rippled != mesh) {
            entry.shadedMapper->SetInputData(rippled);
            ShadeRipples(entry.shadedActor);
        }
    }

    void DrawThreads(BodyRenderEntry& entry) const {
        if (entry.threads.empty()) {
            return;
        }
        entry.shadedMapper->Update();
        vtkPolyData* mesh = entry.shadedMapper->GetInput();
        const auto faceOf = [&](int face) { return face >= 0 && face < entry.faceMap.Extent() ? TopoDS::Face(entry.faceMap.FindKey(face + 1)) : TopoDS_Face(); };
        const auto threaded = WithThreads(mesh, entry.threads, faceOf, [&](const TopoDS_Face& face) { return entry.ivtkShape->GetSubShapeId(face); });
        if (threaded != mesh) {
            entry.shadedMapper->SetInputData(threaded);
            ShadeThreads(entry.shadedActor);
        }
    }

    BodyRenderEntry BuildEntry(const BodyGeometry& body, const TopoDS_Shape& occt, const std::shared_ptr<const SharedLook>& shared = nullptr) {
        BodyRenderEntry entry;
        entry.shared = shared;
        entry.source = body.shape;
        entry.occtShape = occt;
        entry.isMesh = kernel::IsMesh(body.shape);
        entry.isSurface = !entry.isMesh && !TopExp_Explorer(occt, TopAbs_SOLID).More();
        entry.ivtkShape = new IVtkOCC_Shape(occt);
        entry.ivtkShape->SetId(nextShapeId++);
        TopExp::MapShapes(occt, TopAbs_FACE, entry.faceMap);
        TopExp::MapShapes(occt, TopAbs_EDGE, entry.edgeMap);
        TopExp::MapShapes(occt, TopAbs_VERTEX, entry.vertexMap);
        for (int i = 1; i <= entry.vertexMap.Extent(); ++i) {
            entry.corners.push_back(ToPoint(BRep_Tool::Pnt(TopoDS::Vertex(entry.vertexMap.FindKey(i)))));
        }
        entry.faceRefs = body.faces;
        entry.edgeRefs = body.edges;
        entry.threads = body.threads;
        entry.bead = body.bead;

        entry.dataSource = vtkSmartPointer<IVtkTools_ShapeDataSource>::New();
        entry.dataSource->SetShape(entry.ivtkShape);
        if (!shared) {
            entry.dataSource->Update();
        }

        entry.shadedMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        if (shared) {
            entry.shadedMapper->SetInputData(MovedMesh(shared->faces, kernel::OriginOf(body.shape)->place));
        } else {
            entry.shadedMapper->SetInputConnection(FacesOf(entry.dataSource, entry.isMesh)->GetOutputPort());
        }
        entry.shadedMapper->SetResolveCoincidentTopologyToPolygonOffset();
        entry.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);

        entry.shadedActor = vtkSmartPointer<FaceActor>::New();
        entry.shadedActor->SetMapper(entry.shadedMapper);
        DrawThreads(entry);
        DrawRipples(entry);
        ApplyCurrentAppearance(body.id, entry);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.shadedActor);

        entry.edgeMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        if (shared) {
            entry.edgeMapper->SetInputData(MovedMesh(shared->edges, kernel::OriginOf(body.shape)->place));
        } else {
            entry.edgeMapper->SetInputConnection(EdgesOf(entry.dataSource)->GetOutputPort());
        }
        entry.edgeMapper->SetResolveCoincidentTopologyToPolygonOffset();
        entry.edgeMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.5, -1.5);
        entry.edgeMapper->SetRelativeCoincidentTopologyLineOffsetParameters(-2.0, -2.0);

        entry.edgeActor = vtkSmartPointer<FaceActor>::New();
        entry.edgeActor->SetMapper(entry.edgeMapper);
        entry.edgeActor->GetProperty()->SetColor(0.12, 0.16, 0.22);
        entry.edgeActor->GetProperty()->SetLineWidth(1.25);
        entry.edgeActor->GetProperty()->SetLighting(false);
        IVtkTools_ShapeObject::SetShapeSource(entry.dataSource, entry.edgeActor);

        ApplyDisplayMode(body.id, entry);
        Fade(body.id, entry);
        renderer->AddActor(entry.shadedActor);
        renderer->AddActor(entry.edgeActor);
        CutBody(entry);
        return entry;
    }

    void MakePickable(const BodyRenderEntry& entry) {
        shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, true);
        shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, true);
    }

    void ClearPreview() {
        datums->SetPreview(std::nullopt);
        for (auto& entry : preview) {
            renderer->RemoveActor(entry.shadedActor);
            renderer->RemoveActor(entry.edgeActor);
            RemoveCut(entry);
        }
        previewLines.actor->VisibilityOff();
        const bool hadPreview = !preview.empty();
        preview.clear();
        DrawFrames(previewFrame, {});
        if (hadPreview) {
            UpdateHighlightForSelection();
        }
        for (const auto& id : std::exchange(ghosts, {})) {
            if (const auto it = bodies.find(id); it != bodies.end()) {
                it->second.edgeActor->GetProperty()->SetOpacity(1.0);
                it->second.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
                ApplyCurrentAppearance(id, it->second);
                ApplyDisplayMode(id, it->second);
            }
        }
        layersChanged = true;
    }

    void MakeGhost(const std::string& id) {
        if (const auto it = bodies.find(id); it != bodies.end()) {
            it->second.shadedActor->GetProperty()->SetOpacity(0.18);
            it->second.edgeActor->GetProperty()->SetOpacity(0.35);
            // Behind the result, whose faces are mostly in the same place
            it->second.shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(1.5, 8.0);
            ShowCut(it->second, false);
            ghosts.push_back(id);
            ShowDecals(id, it->second);
            layersChanged = true;
        }
    }

    /// Follows a selected face or edge to its new index. False when it is gone.
    bool Follow(SelectionInfo& item, bool bodyRebuilt) const {
        if (item.kind == SelectionKind::Area) {
            return AreaFace(item) != nullptr;
        }
        if (item.kind == SelectionKind::Sketch) {
            return DrawnSketch(item.bodyId) != nullptr;
        }
        const auto it = bodies.find(item.bodyId);
        if (it == bodies.end()) {
            return false;
        }
        if (item.kind == SelectionKind::Body) {
            return true;
        }
        if (item.kind == SelectionKind::Vertex) {
            // Nothing says which corner of the new shape it is.
            return !bodyRebuilt && item.occtIndex >= 0 && item.occtIndex < it->second.vertexMap.Extent();
        }
        if (item.subId.empty()) {
            return !bodyRebuilt;
        }
        const auto follow = [&item](const auto& refs) {
            const auto ref = std::find_if(refs.begin(), refs.end(), [&item](const auto& r) {
                return r.id == item.subId && r.currentIndex >= 0;
            });
            if (ref != refs.end()) {
                item.occtIndex = ref->currentIndex;
            }
            return ref != refs.end();
        };
        return item.kind == SelectionKind::Face ? follow(it->second.faceRefs) : follow(it->second.edgeRefs);
    }

    void Select(std::vector<SelectionInfo> wanted) {
        items = std::move(wanted);
        std::erase_if(items, [](const auto& item) { return item.kind == SelectionKind::None; });
        selection = items.empty() ? SelectionInfo{} : items.back();
    }

    void ApplyDisplayMode(const std::string& bodyId, BodyRenderEntry& entry) {
        ApplyVisibility(bodyId, entry);
        ShowDecals(bodyId, entry);
    }

    void ApplyVisibility(const std::string& bodyId, BodyRenderEntry& entry) {
        if (IsHidden(bodyId)) {
            entry.shadedActor->VisibilityOff();
            entry.edgeActor->VisibilityOff();
            ShowCut(entry, false);
            return;
        }
        ShowCut(entry, true);
        // While a result is shown, the other bodies are outlines too, so that they don't cover it.
        if (!replaced.empty()) {
            entry.shadedActor->VisibilityOff();
            entry.edgeActor->VisibilityOn();
            entry.edgeActor->GetProperty()->SetOpacity(0.35);
            ShowCut(entry, false);
            return;
        }
        const StyleParts parts = PartsOf(displayMode);
        // The edges of a mesh say little, so its triangles are drawn when there are no faces.
        const bool showsTriangles = entry.isMesh && parts.faces == FaceLook::None && parts.hidden == HiddenLines::Solid;
        entry.shadedActor->VisibilityOn();
        entry.shadedActor->SetDrawn(parts.faces != FaceLook::None || showsTriangles);
        if (showsTriangles) {
            entry.shadedActor->GetProperty()->SetRepresentationToWireframe();
        } else {
            entry.shadedActor->GetProperty()->SetRepresentationToSurface();
        }
        entry.edgeActor->SetVisibility(parts.edges ? 1 : 0);
        ColorCut(entry);
    }

    /// Whether what lies behind a face is in the picture too.
    [[nodiscard]] bool SeesThrough() const {
        const StyleParts parts = PartsOf(displayMode);
        return parts.faces == FaceLook::None && parts.hidden != HiddenLines::None;
    }

    void UpdateHidden() {
        hidden = askedToHide;
        for (const auto& [id, entry] : bodies) {
            if (entry.isSurface && !kinds.surfaces) {
                hidden.insert(id);
            }
        }
        for (auto& [id, entry] : bodies) {
            ApplyDisplayMode(id, entry);
        }
    }

    void UpdateLayers() {
        const StyleParts parts = PartsOf(displayMode);
        std::vector<LineLayer::Body> lined;
        std::vector<vtkSmartPointer<FaceActor>> standing;
        const auto add = [&](BodyRenderEntry& entry, bool isGhost, bool isPreview) {
            if (entry.shadedActor->GetVisibility() == 0) {
                return;
            }
            if (!isGhost) {
                standing.push_back(entry.shadedActor);
            }
            if (!parts.outlines) {
                return;
            }
            entry.shadedMapper->Update();
            if (!entry.lines) {
                entry.edgeMapper->Update();
                entry.lines = std::make_shared<const BodyLines>(entry.edgeMapper->GetInput(), entry.shadedMapper->GetInput(), entry.isMesh);
            }
            LineLayer::Body body{entry.lines, entry.shadedActor};
            body.covers = !isGhost;
            body.opacity = isGhost ? 0.35 : 1.0;
            if (isPreview) {
                body.color = {0.02, 0.45, 0.72};
            }
            lined.push_back(std::move(body));
        };
        std::vector<vtkSmartPointer<FaceActor>> faces;
        std::vector<vtkSmartPointer<FaceActor>> edges;
        for (auto& [id, entry] : bodies) {
            faces.push_back(entry.shadedActor);
            edges.push_back(entry.edgeActor);
            add(entry, std::find(ghosts.begin(), ghosts.end(), id) != ghosts.end(), false);
        }
        for (auto& entry : preview) {
            if (!entry.isChange) {
                add(entry, false, true);
            }
        }
        faceGroups->Set(faces);
        edgeGroups->Set(edges);
        const Cut cut = CurrentCut();
        bodyLines->SetCut(cut);
        bodyLines->Set(std::move(lined), parts);
        const auto isCutAway = [this](const kernel::Vec3& p) { return IsCutAway({p.x, p.y, p.z}); };
        maps->SetBodies(standing, section ? isCutAway : std::function<bool(const kernel::Vec3&)>());
        ground->SetBodies(std::move(standing), cut, isCutAway);
        layersChanged = false;
    }

    /// The box around the bodies in the picture. Empty without one.
    [[nodiscard]] std::optional<std::array<double, 6>> ModelBox() const {
        std::optional<std::array<double, 6>> box;
        for (const auto& [id, entry] : bodies) {
            const double* b = IsHidden(id) ? nullptr : entry.shadedActor->GetBounds();
            if (!b || !vtkMath::AreBoundsInitialized(b)) {
                continue;
            }
            if (!box) {
                box = {b[0], b[1], b[2], b[3], b[4], b[5]};
            }
            for (std::size_t i = 0; i < 6; i += 2) {
                (*box)[i] = std::min((*box)[i], b[i]);
                (*box)[i + 1] = std::max((*box)[i + 1], b[i + 1]);
            }
        }
        return box;
    }

    void BeforeRender() {
        if (layersChanged) {
            UpdateLayers();
        }
        annotations->FaceCamera();
        bodyLines->BeforeRender();
        handle->BeforeRender();
        maps->Set(shadows.objectShadows, shadows.ambientShadows);
        maps->BeforeRender();
        RaiseNearPlane(renderer);
        if (ground->BeforeRender()) {
            MakeRoomForGround();
        }
        faceGroups->BeforeRender();
        edgeGroups->BeforeRender();
    }

    /// Lets the camera see the floor as well, which reaches beyond the model. It takes no more depth than
    /// needed, because lines behind a face shine through when there is a lot of it.
    void MakeRoomForGround() {
        vtkCamera* camera = renderer->GetActiveCamera();
        const auto floor = ground->Box();
        const double level = floor[4];
        std::array<double, 3> eye{};
        std::array<double, 3> forward{};
        std::array<double, 2> range{};
        camera->GetPosition(eye.data());
        camera->GetDirectionOfProjection(forward.data());
        camera->GetClippingRange(range.data());
        const auto depthOf = [&](double x, double y, double z) {
            return (x - eye[0]) * forward[0] + (y - eye[1]) * forward[1] + (z - eye[2]) * forward[2];
        };
        double closest = range[0];
        double farthest = range[1];
        for (std::size_t i = 0; i < 4; ++i) {
            farthest = std::max(farthest, depthOf(floor[i % 2], floor[2 + i / 2], level));
        }
        const int* size = renderer->GetSize();
        for (const double x : {0.0, 0.5, 1.0}) {
            const auto world = [&](double z) {
                renderer->SetDisplayPoint(x * size[0], 0.0, z);
                renderer->DisplayToWorld();
                std::array<double, 4> p{};
                renderer->GetWorldPoint(p.data());
                return std::array<double, 3>{p[0] / p[3], p[1] / p[3], p[2] / p[3]};
            };
            const auto a = world(0.0);
            const auto b = world(1.0);
            if (std::abs(b[2] - a[2]) < 1.0e-9) {
                continue;
            }
            const double t = (level - a[2]) / (b[2] - a[2]);
            const std::array<double, 3> p{a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), level};
            const double reach = 0.5 * (floor[1] - floor[0]);
            const double depth = depthOf(p[0], p[1], p[2]);
            if (std::hypot(p[0] - 0.5 * (floor[0] + floor[1]), p[1] - 0.5 * (floor[2] + floor[3])) < 1.2 * reach) {
                closest = std::min(closest, 0.95 * depth);
            } else if (camera->GetParallelProjection() != 0 || depth > 0.0) {
                // The border of the floor is in sight.
                for (int i = 0; i < 24; ++i) {
                    const double angle = 2.0 * vtkMath::Pi() * i / 24.0;
                    const double edge = depthOf(0.5 * (floor[0] + floor[1]) + reach * std::cos(angle),
                                                0.5 * (floor[2] + floor[3]) + reach * std::sin(angle), level);
                    closest = std::min(closest, camera->GetParallelProjection() != 0 ? edge : std::max(edge, 0.05 * range[0]));
                }
            }
        }
        if (camera->GetParallelProjection() == 0) {
            closest = std::max(closest, 1.0e-3 * farthest);
        }
        camera->SetClippingRange(closest, farthest);
    }

    TopoDS_Shape ShapeOf(const SelectionInfo& item) const {
        if (item.kind == SelectionKind::Area) {
            const TopoDS_Face* face = AreaFace(item);
            return face ? TopoDS_Shape(*face) : TopoDS_Shape();
        }
        const auto it = bodies.find(item.bodyId);
        if (it == bodies.end()) {
            return {};
        }
        const BodyRenderEntry& entry = it->second;
        if (item.kind == SelectionKind::Face && item.occtIndex >= 0 && item.occtIndex < entry.faceMap.Extent()) {
            return entry.faceMap.FindKey(item.occtIndex + 1);
        }
        if (item.kind == SelectionKind::Edge && item.occtIndex >= 0 && item.occtIndex < entry.edgeMap.Extent()) {
            return entry.edgeMap.FindKey(item.occtIndex + 1);
        }
        if (item.kind == SelectionKind::Vertex && item.occtIndex >= 0 && item.occtIndex < entry.vertexMap.Extent()) {
            return entry.vertexMap.FindKey(item.occtIndex + 1);
        }
        return item.kind == SelectionKind::Body ? entry.occtShape : TopoDS_Shape();
    }

    /// Draws `shownItems` with one of the highlight actors.
    void ShowHighlight(vtkActor* actor, vtkPolyDataMapper* mapper, const std::vector<SelectionInfo>& shownItems,
                       double strength) const {
        vtkNew<vtkAppendPolyData> all;
        bool any = false;
        for (const auto& item : shownItems) {
            if (item.kind == SelectionKind::Vertex || item.kind == SelectionKind::Sketch) {
                if (const auto own = OwnPicture(item)) {
                    all->AddInputData(own);
                    any = true;
                }
                continue;
            }
            const TopoDS_Shape shape = ShapeOf(item);
            if (shape.IsNull() || IsHidden(item.bodyId)) {
                continue;
            }
            const auto moved = shifted.find(item.bodyId);
            IVtkOCC_Shape::Handle ivtkSub =
                new IVtkOCC_Shape(moved == shifted.end() ? shape : shape.Moved(TopLoc_Location(moved->second)));
            vtkNew<IVtkTools_ShapeDataSource> source;
            source->SetShape(ivtkSub);
            source->Update();
            // Face and outline, without the helper lines that OCCT draws across faces
            vtkNew<IVtkTools_DisplayModeFilter> shown;
            shown->SetInputConnection(source->GetOutputPort());
            shown->SetDisplayMode(DM_Wireframe);
            auto types = shown->MeshTypesForMode(DM_Wireframe);
            types.Remove(MT_IsoLine);
            // A preview stands on the chosen areas, so their outline is enough then.
            if (item.kind == SelectionKind::Face || (item.kind == SelectionKind::Area && preview.empty())) {
                types.Add(MT_ShadedFace);
            }
            shown->SetMeshTypesForMode(DM_Wireframe, types);
            shown->Update();
            all->AddInputData(shown->GetOutput());
            any = true;
        }
        if (!any) {
            actor->VisibilityOff();
            return;
        }
        all->Update();
        mapper->SetInputData(all->GetOutput());
        vtkProperty* look = actor->GetProperty();
        look->SetColor(0.0, 0.47, 0.84);
        const auto has = [&shownItems](SelectionKind kind) {
            return std::any_of(shownItems.begin(), shownItems.end(), [kind](const auto& item) { return item.kind == kind; });
        };
        look->SetLineWidth(has(SelectionKind::Edge) || has(SelectionKind::Sketch) ? 5.0F : 2.5F);
        look->SetPointSize(static_cast<float>(std::min(4.5 * pickRadius, 18.0))); // A corner is a square of this many pixels.
        if (has(SelectionKind::Face) || has(SelectionKind::Area)) {
            look->SetRepresentationToSurface();
            look->SetOpacity(0.55 * strength);
        } else {
            look->SetRepresentationToWireframe();
            look->SetOpacity(strength);
        }
        actor->VisibilityOn();
    }

    void UpdateHighlightForSelection() {
        ShowHighlight(highlightActor, highlightMapper, items, 1.0);
    }

    void UpdateHover() {
        const bool selected = std::find(items.begin(), items.end(), hover) != items.end();
        ShowHighlight(hoverActor, hoverMapper, selected ? std::vector<SelectionInfo>{} : std::vector{hover}, 0.55);
    }

    /// The sketch with this ID when it is drawn, or null.
    [[nodiscard]] const SketchGeometry* DrawnSketch(const std::string& id) const {
        if (standIn || id == openSketch || !kinds.sketches) {
            return nullptr;
        }
        const auto it = std::find_if(sketches.begin(), sketches.end(), [&id](const auto& sketch) { return sketch.id == id; });
        return it == sketches.end() ? nullptr : &*it;
    }

    /// Takes the sketches that are no longer drawn out of the selection. True when there was one.
    bool DropLostSketches() {
        const auto isSketch = [](const SelectionInfo& item) { return item.kind == SelectionKind::Sketch; };
        const bool hadAny = isSketch(hover) || std::any_of(items.begin(), items.end(), isSketch);
        auto kept = items;
        std::erase_if(kept, [&](const SelectionInfo& item) { return isSketch(item) && !DrawnSketch(item.bodyId); });
        const bool changed = kept.size() != items.size();
        if (changed) {
            Select(std::move(kept));
        }
        if (hadAny) {
            if (isSketch(hover) && !DrawnSketch(hover.bodyId)) {
                hover = {};
            }
            UpdateHighlightForSelection(); // Their lines may have moved.
            UpdateHover();
        }
        return changed;
    }

    /// Where a body is drawn when that is not its own place, or null.
    [[nodiscard]] const gp_Trsf* ShiftOf(const std::string& bodyId) const {
        const auto moved = shifted.find(bodyId);
        return moved == shifted.end() ? nullptr : &moved->second;
    }

    [[nodiscard]] static Point Moved(const Point& p, const gp_Trsf* move) {
        return move ? ToPoint(gp_Pnt(p[0], p[1], p[2]).Transformed(*move)) : p;
    }

    /// Where a corner point of a body is drawn.
    [[nodiscard]] std::optional<Point> CornerPoint(const SelectionInfo& item) const {
        const auto it = bodies.find(item.bodyId);
        if (item.kind != SelectionKind::Vertex || it == bodies.end() || item.occtIndex < 0 ||
            static_cast<std::size_t>(item.occtIndex) >= it->second.corners.size()) {
            return std::nullopt;
        }
        return Moved(it->second.corners[static_cast<std::size_t>(item.occtIndex)], ShiftOf(item.bodyId));
    }

    /// The picture of a selected corner or sketch, which have no shape of OCCT. Null when it is not drawn.
    [[nodiscard]] vtkSmartPointer<vtkPolyData> OwnPicture(const SelectionInfo& item) const {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        auto data = vtkSmartPointer<vtkPolyData>::New();
        data->SetPoints(points);
        if (item.kind == SelectionKind::Vertex) {
            const auto at = CornerPoint(item);
            if (!at || IsHidden(item.bodyId)) {
                return nullptr;
            }
            cells->InsertNextCell(1);
            cells->InsertCellPoint(points->InsertNextPoint(at->data()));
            data->SetVerts(cells);
            return data;
        }
        const SketchGeometry* sketch = DrawnSketch(item.bodyId);
        if (!sketch) {
            return nullptr;
        }
        for (const auto& line : sketch->lines) {
            cells->InsertNextCell(static_cast<int>(line.size()));
            for (const auto& p : line) {
                cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
            }
        }
        data->SetLines(cells);
        return data;
    }

    [[nodiscard]] const PickShapes& ShapesOf(BodyRenderEntry& entry) const {
        if (!entry.shapes) {
            entry.shapes = MakePickShapes(entry.faceMap, entry.edgeMap);
        }
        return *entry.shapes;
    }

    /// The bodies that are drawn, in alphabetical order.
    [[nodiscard]] std::vector<std::string> ShownBodies() const {
        std::vector<std::string> ids;
        for (const auto& [bodyId, entry] : bodies) {
            if (!IsHidden(bodyId)) {
                ids.push_back(bodyId);
            }
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    /// How the camera brings the model to the screen now.
    [[nodiscard]] select::View CurrentView() const {
        select::View view;
        vtkCamera* camera = renderer->GetActiveCamera();
        vtkMatrix4x4* matrix = camera->GetCompositeProjectionTransformMatrix(renderer->GetTiledAspectRatio(), -1.0, 1.0);
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                view.toClip[static_cast<std::size_t>(4 * row + column)] = matrix->GetElement(row, column);
            }
        }
        const double* part = renderer->GetViewport(); // Of the window
        vtkRenderWindow* window = renderer->GetRenderWindow();
        const int* size = window ? window->GetSize() : renderer->GetSize();
        const double width = window ? size[0] : size[0] / std::max(part[2] - part[0], 1.0e-9);
        const double height = window ? size[1] : size[1] / std::max(part[3] - part[1], 1.0e-9);
        view.halfWidth = 0.5 * width * (part[2] - part[0]);
        view.halfHeight = 0.5 * height * (part[3] - part[1]);
        view.left = width * part[0];
        view.bottom = height * part[1];
        view.perspective = camera->GetParallelProjection() == 0;
        camera->GetPosition(view.eye.data());
        camera->GetDirectionOfProjection(view.forward.data());
        if (section) {
            view.cutCount = section->HasTwoPlanes() ? 2 : 1;
            view.either = section->HasTwoPlanes() && section->kind == SectionView::Kind::ThreeQuarter;
            for (std::size_t i = 0; i < cutPlanes.size(); ++i) {
                cutPlanes[i]->GetOrigin(view.cuts[i].origin.data());
                cutPlanes[i]->GetNormal(view.cuts[i].normal.data());
            }
        }
        return view;
    }

    /// Where a box is in the window, when its corners are enough to tell.
    [[nodiscard]] static std::optional<select::Fit> FitOfBox(const Box& box, const gp_Trsf* move, const select::View& view,
                                                             const select::Window& window) {
        using select::Fit;
        if (box.empty) {
            return Fit::Gone;
        }
        bool allBehind = true;
        std::array<bool, 2> allCut{true, true}; // By each plane
        std::array<bool, 2> allKept{true, true};
        bool allInFront = true;
        select::Window around{};
        for (int corner = 0; corner < 8; ++corner) {
            const Point at{(corner & 1) != 0 ? box.high[0] : box.low[0], (corner & 2) != 0 ? box.high[1] : box.low[1],
                           (corner & 4) != 0 ? box.high[2] : box.low[2]};
            const select::Seen seen = view.See(Moved(at, move));
            allBehind = allBehind && seen.front < 0.0;
            allCut = {allCut[0] && seen.side < 0.0, allCut[1] && seen.side2 < 0.0};
            allKept = {allKept[0] && seen.side >= 0.0, allKept[1] && seen.side2 >= 0.0};
            allInFront = allInFront && seen.front >= 0.0;
            if (!allInFront) {
                continue;
            }
            const select::ScreenPoint p = view.OnScreen(seen);
            around = corner == 0 ? select::Window{p.x, p.y, p.x, p.y}
                                 : select::Window{std::min(around.x0, p.x), std::min(around.y0, p.y), std::max(around.x1, p.x),
                                                  std::max(around.y1, p.y)};
        }
        if (allBehind || (view.either ? allCut[0] && allCut[1] : allCut[0] || allCut[1])) {
            return Fit::Gone;
        }
        if (!allInFront || !(view.either ? allKept[0] || allKept[1] : allKept[0] && allKept[1])) {
            return std::nullopt;
        }
        if (around.x0 >= window.x0 && around.x1 <= window.x1 && around.y0 >= window.y0 && around.y1 <= window.y1) {
            return Fit::In;
        }
        if (around.x1 < window.x0 || around.x0 > window.x1 || around.y1 < window.y0 || around.y0 > window.y1) {
            return Fit::Out;
        }
        return std::nullopt;
    }

    /// Where the triangles of a face or the line of an edge are in the window. See select::FitOf.
    [[nodiscard]] select::Fit FitOfPart(const PickPart& part, const gp_Trsf* move, const select::View& view,
                                        const select::Window& window, bool touching) {
        using select::Fit;
        if (const auto quick = FitOfBox(part.box, move, view, window)) {
            return *quick;
        }
        scratch.clear();
        for (const Point& p : part.points) {
            scratch.push_back(view.See(Moved(p, move)));
        }
        bool any = false;
        // True when the answer is clear.
        const auto decides = [&](const select::Seen* corners, int count) {
            const Fit fit = select::FitOf(corners, count, view, window, touching);
            any = any || fit == Fit::In;
            return fit == (touching ? Fit::In : Fit::Out);
        };
        const Fit decided = touching ? Fit::In : Fit::Out;
        for (const auto& triangle : part.triangles) {
            const std::array<select::Seen, 3> corners{scratch[static_cast<std::size_t>(triangle[0])],
                                                      scratch[static_cast<std::size_t>(triangle[1])],
                                                      scratch[static_cast<std::size_t>(triangle[2])]};
            if (decides(corners.data(), 3)) {
                return decided;
            }
        }
        for (std::size_t i = 0; part.triangles.empty() && i + 1 < scratch.size(); ++i) {
            if (decides(&scratch[i], 2)) {
                return decided;
            }
        }
        if (part.triangles.empty() && scratch.size() == 1 && decides(scratch.data(), 1)) {
            return decided;
        }
        return any ? Fit::In : touching ? Fit::Out : Fit::Gone;
    }

    /// The same for all parts together, such as the faces of a body.
    [[nodiscard]] select::Fit FitOfParts(const std::vector<PickPart>& parts, const gp_Trsf* move, const select::View& view,
                                         const select::Window& window, bool touching) {
        using select::Fit;
        bool any = false;
        for (const PickPart& part : parts) {
            if (part.points.empty()) {
                continue;
            }
            const Fit fit = FitOfPart(part, move, view, window, touching);
            if (fit == (touching ? Fit::In : Fit::Out)) {
                return fit;
            }
            any = any || fit == Fit::In;
        }
        return any ? Fit::In : touching ? Fit::Out : Fit::Gone;
    }

    [[nodiscard]] static std::vector<PickPart> LinesOf(const SketchGeometry& sketch) {
        std::vector<PickPart> parts;
        for (const auto& line : sketch.lines) {
            PickPart part;
            for (const auto& p : line) {
                part.points.push_back({p.x, p.y, p.z});
                part.box.Add(part.points.back());
            }
            parts.push_back(std::move(part));
        }
        return parts;
    }

    /// What `wanted` asks for.
    struct Wanted {
        bool faces = false;
        bool edges = false;
        bool bodies = false;
        bool corners = false;
        bool sketches = false;
        bool chosenAreas = false;
    };

    /// `underPoint` is false for a window, which gives no corners unless they alone are asked for.
    [[nodiscard]] static Wanted WantedBy(SelectionFilter wanted, bool underPoint) {
        const bool everything = wanted == SelectionFilter::Everything;
        Wanted out;
        out.faces = everything || wanted == SelectionFilter::FacesAndEdges || wanted == SelectionFilter::Faces ||
                    wanted == SelectionFilter::AreasAndFaces;
        out.edges = everything || wanted == SelectionFilter::FacesAndEdges || wanted == SelectionFilter::Edges;
        out.bodies = wanted == SelectionFilter::Bodies;
        out.corners = wanted == SelectionFilter::Vertices || (everything && underPoint);
        out.sketches = everything || wanted == SelectionFilter::Sketches;
        out.chosenAreas = wanted == SelectionFilter::Areas || wanted == SelectionFilter::AreasAndFaces;
        return out;
    }

    [[nodiscard]] static SelectionInfo BodyItem(const std::string& bodyId) {
        return {SelectionKind::Body, bodyId, {}, -1, bodyId};
    }

    /// What a window on the screen selects. See ModelScene::ItemsInWindow.
    std::vector<SelectionInfo> InWindow(const select::Window& window, bool touching, SelectionFilter wanted) {
        using select::Fit;
        const Wanted want = WantedBy(wanted, false);
        renderer->ResetCameraClippingRange(); // As before every picture, or the near plane may be an old one.
        const select::View view = CurrentView();
        select::View uncut = view; // A section cuts only bodies.
        uncut.cutCount = 0;
        std::vector<SelectionInfo> result;
        for (const std::string& bodyId : ShownBodies()) {
            BodyRenderEntry& entry = bodies.at(bodyId);
            const gp_Trsf* move = ShiftOf(bodyId);
            for (std::size_t i = 0; want.corners && i < entry.corners.size(); ++i) {
                const select::Seen seen = view.See(Moved(entry.corners[i], move));
                if (select::FitOf(&seen, 1, view, window, touching) == Fit::In) {
                    result.push_back(VertexItem(bodyId, static_cast<int>(i)));
                }
            }
            if (!want.faces && !want.edges && !want.bodies) {
                continue;
            }
            const PickShapes& shapes = ShapesOf(entry);
            // Most bodies are completely inside or outside, and then their parts are too.
            const auto whole = FitOfBox(shapes.box, move, view, window);
            if (whole && *whole != Fit::In) {
                continue;
            }
            if (want.bodies) {
                const bool hasFaces = std::any_of(shapes.faces.begin(), shapes.faces.end(), [](const PickPart& part) { return !part.points.empty(); });
                if (whole || FitOfParts(hasFaces ? shapes.faces : shapes.edges, move, view, window, touching) == Fit::In) {
                    result.push_back(BodyItem(bodyId));
                }
                continue;
            }
            const auto collect = [&](const std::vector<PickPart>& parts, bool isFace) {
                for (std::size_t i = 0; i < parts.size(); ++i) {
                    if (!parts[i].points.empty() && (whole || FitOfPart(parts[i], move, view, window, touching) == Fit::In)) {
                        result.push_back(ItemOf(bodyId, entry, static_cast<int>(i), isFace));
                    }
                }
            };
            if (want.faces) {
                collect(shapes.faces, true);
            }
            if (want.edges) {
                collect(shapes.edges, false);
            }
        }
        for (std::size_t i = 0; want.chosenAreas && i < areas.size(); ++i) {
            if (areaFaces[i].IsNull()) {
                continue;
            }
            const PickPart part = PartOfFace(areaFaces[i]);
            if (!part.points.empty() && FitOfPart(part, nullptr, uncut, window, touching) == Fit::In) {
                result.push_back(AreaItem(areas[i].sketchId, areas[i].index));
            }
        }
        for (const auto& sketch : sketches) {
            if (want.sketches && DrawnSketch(sketch.id) && FitOfParts(LinesOf(sketch), nullptr, uncut, window, touching) == Fit::In) {
                result.push_back(SketchItem(sketch.id));
            }
        }
        return result;
    }

    [[nodiscard]] gp_Pnt WorldAt(double x, double y, double z) const {
        renderer->SetDisplayPoint(x, y, z);
        renderer->DisplayToWorld();
        std::array<double, 4> at{};
        renderer->GetWorldPoint(at.data());
        return gp_Pnt(at[0] / at[3], at[1] / at[3], at[2] / at[3]);
    }

    /// How far beside the lines of a sketch or an edge a point of the screen is, and how deep they are there.
    [[nodiscard]] std::optional<select::Beside> BesidePart(const PickPart& part, const gp_Trsf* move, const select::View& view,
                                                           double x, double y) {
        scratch.clear();
        for (const Point& p : part.points) {
            scratch.push_back(view.See(Moved(p, move)));
        }
        std::optional<select::Beside> best;
        for (std::size_t i = 0; i + 1 < scratch.size(); ++i) {
            const auto beside = select::BesideLine(scratch[i], scratch[i + 1], view, x, y);
            if (beside && (!best || beside->distance < best->distance)) {
                best = beside;
            }
        }
        return best;
    }

    [[nodiscard]] std::optional<select::Beside> BesideSketch(const SketchGeometry& sketch, const select::View& view, double x, double y) {
        std::optional<select::Beside> best;
        for (const PickPart& part : LinesOf(sketch)) {
            const auto beside = BesidePart(part, nullptr, view, x, y);
            if (beside && (!best || beside->distance < best->distance)) {
                best = beside;
            }
        }
        return best;
    }

    // How far beside a corner or a line a pick may land, in framebuffer pixels. They are small targets.
    [[nodiscard]] double CornerReach() const { return 2.0 * pickRadius + 2.0; }
    [[nodiscard]] double LineReach() const { return pickRadius + 1.0; }
    [[nodiscard]] double SketchReach() const { return pickRadius + 2.0; }

    /// Everything under a point of the screen. See ModelScene::ItemsUnder.
    std::vector<SelectionInfo> Under(double x, double y, SelectionFilter wanted) {
        const Wanted want = WantedBy(wanted, true);
        renderer->ResetCameraClippingRange();
        const select::View view = CurrentView();
        select::View uncut = view;
        uncut.cutCount = 0;
        const gp_Pnt nearPoint = WorldAt(x, y, 0.0);
        const gp_Pnt farPoint = WorldAt(x, y, 1.0);
        const double reach = nearPoint.Distance(farPoint);
        if (reach <= 0.0) {
            return {};
        }
        const gp_Lin ray(nearPoint, gp_Dir(gp_Vec(nearPoint, farPoint)));
        const auto place = [&ray](double distance) { return ToPoint(ray.Location().Translated(gp_Vec(ray.Direction()) * distance)); };
        const auto isKept = [&](double distance) { return !IsCutAway(place(distance)); };
        std::vector<select::Found> found;
        for (const std::string& bodyId : ShownBodies()) {
            BodyRenderEntry& entry = bodies.at(bodyId);
            const gp_Trsf* move = ShiftOf(bodyId);
            for (std::size_t i = 0; want.corners && i < entry.corners.size(); ++i) {
                const select::Seen seen = view.See(Moved(entry.corners[i], move));
                if (!view.Shows(seen)) {
                    continue;
                }
                const select::ScreenPoint at = view.OnScreen(seen);
                if (std::hypot(at.x - x, at.y - y) <= CornerReach()) {
                    found.push_back({VertexItem(bodyId, static_cast<int>(i)), seen.depth, 0});
                }
            }
            if (!want.faces && !want.edges && !want.bodies) {
                continue;
            }
            const PickShapes& shapes = ShapesOf(entry);
            for (std::size_t i = 0; want.edges && i < shapes.edges.size(); ++i) {
                const auto beside = BesidePart(shapes.edges[i], move, view, x, y);
                if (beside && beside->distance <= LineReach()) {
                    found.push_back({ItemOf(bodyId, entry, static_cast<int>(i), false), beside->depth, 1});
                }
            }
            if (!want.faces && !want.bodies) {
                continue;
            }
            // A body that is drawn elsewhere meets the line where its own place would meet it moved back.
            const gp_Lin own = move ? ray.Transformed(move->Inverted()) : ray;
            double nearest = -1.0;
            for (std::size_t i = 0; i < shapes.faces.size(); ++i) {
                const double distance = NearestHit(shapes.faces[i], own, reach, isKept);
                if (distance < 0.0) {
                    continue;
                }
                nearest = nearest < 0.0 ? distance : std::min(nearest, distance);
                if (want.faces) {
                    found.push_back({ItemOf(bodyId, entry, static_cast<int>(i), true), view.See(place(distance)).depth, 3});
                }
            }
            if (want.bodies && nearest >= 0.0) {
                found.push_back({BodyItem(bodyId), view.See(place(nearest)).depth, 3});
            }
        }
        for (std::size_t i = 0; want.chosenAreas && i < areas.size(); ++i) {
            if (areaFaces[i].IsNull()) {
                continue;
            }
            const double distance = NearestHit(PartOfFace(areaFaces[i]), ray, reach, [](double) { return true; });
            if (distance >= 0.0) {
                found.push_back({AreaItem(areas[i].sketchId, areas[i].index), view.See(place(distance)).depth, 3});
            }
        }
        for (const auto& sketch : sketches) {
            const auto beside = want.sketches && DrawnSketch(sketch.id) ? BesideSketch(sketch, uncut, x, y) : std::nullopt;
            if (beside && beside->distance <= SketchReach()) {
                found.push_back({SketchItem(sketch.id), beside->depth, 2});
            }
        }
        // A face that is seen at an angle meets the line of sight a little nearer than its own edge
        // beside that line. The edge still belongs in front of it, and so does a corner of an edge.
        const auto isPartOf = [this](const select::Found& part, const select::Found& whole) {
            if (part.item.bodyId != whole.item.bodyId) {
                return false;
            }
            const TopoDS_Shape large = ShapeOf(whole.item);
            const TopoDS_Shape small = ShapeOf(part.item);
            for (TopExp_Explorer it(large, small.IsNull() ? TopAbs_SHAPE : small.ShapeType()); !small.IsNull() && it.More(); it.Next()) {
                if (it.Current().IsSame(small)) {
                    return true;
                }
            }
            return false;
        };
        constexpr double kBeside = 0.05; // Of the distance to the eye
        for (const int size : {1, 0}) {
            for (auto& part : found) {
                if (part.size != size) {
                    continue;
                }
                double depth = part.depth;
                for (const auto& whole : found) {
                    const bool larger = whole.item.kind == SelectionKind::Face || (size == 0 && whole.item.kind == SelectionKind::Edge);
                    if (larger && whole.depth < depth && part.depth - whole.depth <= kBeside * std::abs(whole.depth) && isPartOf(part, whole)) {
                        depth = whole.depth;
                    }
                }
                part.depth = depth;
            }
        }
        select::SortByDepth(found);
        std::vector<SelectionInfo> result;
        for (auto& one : found) {
            result.push_back(std::move(one.item));
        }
        return result;
    }

    /// True when a face hides something that is this deep at a point of the screen. `corner` is a
    /// corner at that point, which its own faces do not hide.
    bool IsBehindFace(double x, double y, double depth, const SelectionInfo* corner) {
        if (SeesThrough()) {
            return false;
        }
        const RayHit hit = PickFace(x, y);
        if (!hit.any) {
            return false;
        }
        if (corner && hit.item.kind == SelectionKind::Face && hit.item.bodyId == corner->bodyId) {
            const TopoDS_Shape own = ShapeOf(*corner);
            for (TopExp_Explorer it(ShapeOf(hit.item), TopAbs_VERTEX); it.More(); it.Next()) {
                if (it.Current().IsSame(own)) {
                    return false;
                }
            }
        }
        constexpr double kSlack = 0.002; // As for edges
        return depth - hit.depth > kSlack * std::abs(hit.depth);
    }

    /// The corner point of a body that is nearest to a point of the screen and can be seen, or nothing.
    SelectionInfo PickCorner(double x, double y) {
        struct Candidate {
            SelectionInfo item;
            double beside = 0.0;
            select::Seen seen;
        };
        const select::View view = CurrentView();
        std::vector<Candidate> candidates;
        for (const std::string& bodyId : ShownBodies()) {
            const BodyRenderEntry& entry = bodies.at(bodyId);
            const gp_Trsf* move = ShiftOf(bodyId);
            for (std::size_t i = 0; i < entry.corners.size(); ++i) {
                const select::Seen seen = view.See(Moved(entry.corners[i], move));
                if (!view.Shows(seen)) {
                    continue;
                }
                const select::ScreenPoint at = view.OnScreen(seen);
                if (const double beside = std::hypot(at.x - x, at.y - y); beside <= CornerReach()) {
                    candidates.push_back({VertexItem(bodyId, static_cast<int>(i)), beside, seen});
                }
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return a.beside != b.beside ? a.beside < b.beside : a.seen.depth < b.seen.depth;
        });
        for (const Candidate& candidate : candidates) {
            const select::ScreenPoint at = view.OnScreen(candidate.seen);
            if (!IsBehindFace(at.x, at.y, candidate.seen.depth, &candidate.item)) {
                return candidate.item;
            }
        }
        return {};
    }

    /// The sketch whose lines are nearest to a point of the screen and not behind a body, or nothing.
    SelectionInfo PickSketch(double x, double y) {
        select::View view = CurrentView();
        view.cutCount = 0;
        std::vector<std::pair<select::Beside, std::string>> candidates;
        for (const auto& sketch : sketches) {
            const auto beside = DrawnSketch(sketch.id) ? BesideSketch(sketch, view, x, y) : std::nullopt;
            if (beside && beside->distance <= SketchReach()) {
                candidates.emplace_back(*beside, sketch.id);
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first.distance < b.first.distance; });
        for (const auto& [beside, id] : candidates) {
            if (bodies.empty() || !IsBehindFace(x, y, beside.depth, nullptr)) {
                return SketchItem(id);
            }
        }
        return {};
    }

    /// What a line of sight meets first behind the section plane.
    struct RayHit {
        SelectionInfo item; // Nothing for a cut surface
        double depth = 0.0; // From the eye, along the direction that the camera looks in
        bool any = false;
        gp_Pnt point;
    };

    /// What a part of a line of sight meets first. It may start on a cut surface.
    RayHit CastRay(const gp_Lin& ray, double from, double to, bool isCut, bool onlyMeshes) const {
        RayHit best;
        double nearest = to;
        const auto place = [&ray](double distance) { return ray.Location().Translated(gp_Vec(ray.Direction()) * distance); };
        for (const auto& [bodyId, entry] : bodies) {
            if (IsHidden(bodyId)) {
                continue;
            }
            // A body that is drawn elsewhere meets the line where its own place would meet it moved back.
            gp_Trsf back;
            if (const auto moved = shifted.find(bodyId); moved != shifted.end()) {
                back = moved->second.Inverted();
            }
            if (entry.isMesh) {
                const MeshHit hit = CastRayAtMesh(entry.occtShape, ray.Transformed(back), from, nearest);
                if (isCut && entry.cutActor && hit.startsInside) {
                    best = {};
                    best.any = true;
                    nearest = from;
                    break;
                }
                if (hit.face >= 0) {
                    nearest = hit.distance;
                    best.any = true;
                    best.item = ItemOf(bodyId, entry, hit.face, true);
                }
                continue;
            }
            if (onlyMeshes) {
                continue;
            }
            if (isCut && entry.cutActor) {
                const BRepClass3d_SolidClassifier where(entry.occtShape, place(from).Transformed(back), 1.0e-7);
                if (where.State() == TopAbs_IN) {
                    best = {};
                    best.any = true;
                    nearest = from;
                    break; // Nothing is closer than the cut itself.
                }
            }
            IntCurvesFace_ShapeIntersector faces;
            faces.Load(entry.occtShape, 1.0e-7);
            faces.Perform(ray.Transformed(back), from, nearest);
            for (int i = 1; faces.IsDone() && i <= faces.NbPnt(); ++i) {
                const double at = faces.WParameter(i);
                const int index = entry.faceMap.FindIndex(faces.Face(i)) - 1;
                if (at >= nearest || index < 0) {
                    continue;
                }
                nearest = at;
                best.any = true;
                best.item = ItemOf(bodyId, entry, index, true);
            }
        }
        best.point = place(nearest);
        return best;
    }

    RayHit CastRay(double x, double y, bool onlyMeshes) const {
        const auto toWorld = [&](double z) {
            renderer->SetDisplayPoint(x, y, z);
            renderer->DisplayToWorld();
            std::array<double, 4> at{};
            renderer->GetWorldPoint(at.data());
            return gp_Pnt(at[0] / at[3], at[1] / at[3], at[2] / at[3]);
        };
        const gp_Pnt nearPoint = toWorld(0.0);
        const gp_Pnt farPoint = toWorld(1.0);
        const double reach = nearPoint.Distance(farPoint);
        RayHit best;
        if (reach <= 0.0) {
            return best;
        }
        const gp_Lin ray(nearPoint, gp_Dir(gp_Vec(nearPoint, farPoint)));
        for (const auto& [from, to] : KeptParts(nearPoint, farPoint)) {
            best = CastRay(ray, from, to, from > 0.0, onlyMeshes);
            if (best.any) {
                break;
            }
        }
        std::array<double, 3> eye{};
        std::array<double, 3> forward{};
        renderer->GetActiveCamera()->GetPosition(eye.data());
        renderer->GetActiveCamera()->GetDirectionOfProjection(forward.data());
        const gp_Pnt& hit = best.point;
        best.depth = (hit.X() - eye[0]) * forward[0] + (hit.Y() - eye[1]) * forward[1] + (hit.Z() - eye[2]) * forward[2];
        return best;
    }

    SelectionInfo ItemOf(const std::string& bodyId, const BodyRenderEntry& entry, int index, bool isFace) const {
        SelectionInfo result;
        result.kind = isFace ? SelectionKind::Face : SelectionKind::Edge;
        result.bodyId = bodyId;
        result.occtIndex = index;
        result.subId = FindStableSubId(entry, index, isFace);
        result.label = result.subId.empty()
                           ? bodyId + (isFace ? "/face/" : "/edge/") + std::to_string(index)
                           : result.subId;
        return result;
    }

    /// The picker does not know what is cut away or drawn at another place.
    bool NeedsRay() const { return section || !shifted.empty(); }

    /// The face or edge under a point, or nothing.
    SelectionInfo PickKind(double x, double y, bool isFace) {
        for (const auto& [bodyId, entry] : bodies) {
            const bool shown = !IsHidden(bodyId) && !shifted.contains(bodyId);
            shapePicker->SetSelectionMode(entry.shadedActor, SM_Face, shown && isFace);
            shapePicker->SetSelectionMode(entry.shadedActor, SM_Edge, shown && !isFace);
        }
        shapePicker->Pick(x, y, 0.0, renderer);
        if (section) {
            std::array<double, 3> at{};
            shapePicker->GetPickPosition(at.data());
            if (IsCutAway(at)) {
                return {};
            }
        }
        const NCollection_List<IVtk_IdType> shapes = shapePicker->GetPickedShapesIds();
        if (shapes.IsEmpty()) {
            return {};
        }
        const NCollection_List<IVtk_IdType> subIds = shapePicker->GetPickedSubShapesIds(shapes.First());
        if (subIds.IsEmpty()) {
            return {};
        }
        for (const auto& [bodyId, entry] : bodies) {
            if (!entry.ivtkShape || entry.ivtkShape->GetId() != shapes.First()) {
                continue;
            }
            const int index = ResolveSubShapeIndex(entry, subIds.First(), isFace);
            if (index < 0) {
                continue;
            }
            return ItemOf(bodyId, entry, index, isFace);
        }
        return {};
    }

    /// How far from the eye the picker found something, along the direction that the camera looks in.
    double PickedDepth() const {
        std::array<double, 3> at{};
        std::array<double, 3> eye{};
        std::array<double, 3> forward{};
        shapePicker->GetPickPosition(at.data());
        renderer->GetActiveCamera()->GetPosition(eye.data());
        renderer->GetActiveCamera()->GetDirectionOfProjection(forward.data());
        return (at[0] - eye[0]) * forward[0] + (at[1] - eye[1]) * forward[1] + (at[2] - eye[2]) * forward[2];
    }

    RayHit PickFace(double x, double y) {
        if (NeedsRay()) {
            return CastRay(x, y, false);
        }
        RayHit hit;
        hit.item = PickKind(x, y, true);
        hit.any = hit.item.kind != SelectionKind::None;
        hit.depth = hit.any ? PickedDepth() : 0.0;
        const RayHit mesh = CastRay(x, y, true); // The picker does not find faces without a surface.
        return mesh.any && (!hit.any || mesh.depth < hit.depth) ? mesh : hit;
    }

    /// The point of an edge that is nearest to a point of the screen, and how deep it is there.
    std::optional<std::pair<select::ScreenPoint, double>> NearestOnEdge(const SelectionInfo& edge, double x, double y) {
        const auto body = bodies.find(edge.bodyId);
        if (body == bodies.end()) {
            return std::nullopt;
        }
        const PickShapes& shapes = ShapesOf(body->second);
        const auto index = static_cast<std::size_t>(edge.occtIndex);
        if (edge.occtIndex < 0 || index >= shapes.edges.size()) {
            return std::nullopt;
        }
        const select::View view = CurrentView();
        const gp_Trsf* move = ShiftOf(edge.bodyId);
        std::optional<std::pair<select::ScreenPoint, double>> best;
        double closest = 0.0;
        const auto& points = shapes.edges[index].points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const select::Seen from = view.See(Moved(points[i], move));
            const select::Seen to = view.See(Moved(points[i + 1], move));
            if (!view.Shows(from) || !view.Shows(to)) {
                continue;
            }
            const select::ScreenPoint a = view.OnScreen(from);
            const select::ScreenPoint b = view.OnScreen(to);
            const double length = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
            const double t = length > 0.0 ? std::clamp(((x - a.x) * (b.x - a.x) + (y - a.y) * (b.y - a.y)) / length, 0.0, 1.0) : 0.0;
            const select::ScreenPoint at{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
            const double beside = std::hypot(at.x - x, at.y - y);
            if (!best || beside < closest) {
                closest = beside;
                // Perspective makes the far half of a line shorter on the screen than the near one.
                const double along = t * from.w / (t * from.w + (1.0 - t) * to.w);
                best = {at, from.depth + along * (to.depth - from.depth)};
            }
        }
        return best;
    }

    /// True for an edge near a point of the screen that lies behind a face.
    bool IsCovered(const SelectionInfo& edge, double x, double y) {
        if (SeesThrough()) {
            return false;
        }
        const auto nearest = NearestOnEdge(edge, x, y);
        const double edgeDepth = nearest ? nearest->second : PickedDepth();
        const RayHit hit = nearest ? PickFace(nearest->first.x, nearest->first.y) : PickFace(x, y);
        if (!hit.any) {
            return false;
        }
        double slack = 0.002; // Of the distance to the eye: rounding, and faces seen at an angle
        const TopoDS_Shape faceShape = ShapeOf(hit.item);
        const TopoDS_Shape edgeShape = ShapeOf(edge);
        for (TopExp_Explorer it(faceShape, TopAbs_EDGE); it.More(); it.Next()) {
            if (it.Current().IsSame(edgeShape)) {
                slack = 0.01; // The border of this face, but a round one may hide its own far side.
                break;
            }
        }
        return edgeDepth - hit.depth > slack * std::abs(hit.depth);
    }

    int ResolveSubShapeIndex(const BodyRenderEntry& entry, IVtk_IdType subId, bool isFace) const {
        if (!entry.ivtkShape) {
            return -1;
        }
        const TopoDS_Shape picked = entry.ivtkShape->GetSubShape(subId);
        if (picked.IsNull()) {
            return -1;
        }
        const ShapeIndexedMap& map = isFace ? entry.faceMap : entry.edgeMap;
        const int idx = map.FindIndex(picked);
        return idx > 0 ? (idx - 1) : -1;
    }

    std::string FindStableSubId(const BodyRenderEntry& entry, int occtIdx, bool isFace) const {
        if (isFace) {
            for (const auto& f : entry.faceRefs) {
                if (f.currentIndex == occtIdx) {
                    return f.id;
                }
            }
        } else {
            for (const auto& e : entry.edgeRefs) {
                if (e.currentIndex == occtIdx) {
                    return e.id;
                }
            }
        }
        return {};
    }
};

std::vector<BodyGeometry> CaptureBodies(const document::ICommandSession& session) {
    std::vector<BodyGeometry> out;
    auto threads = document::NotedThreads(session);
    std::map<std::string, document::FeatureNode> welds;
    for (auto& f : session.ListFeatures()) {
        if (f.type == document::FeatureType::Weld) {
            welds.emplace(f.outputBodyId, std::move(f));
        }
    }
    for (const auto& summary : session.ListBodies()) {
        const auto shape = session.GetBodyShape(summary.id);
        if (!shape || shape.value.IsNull()) {
            continue;
        }
        out.push_back({summary.id, shape.value, session.ListFaces(summary.id), session.ListEdges(summary.id), {}, {}});
        if (const auto own = threads.find(summary.id); own != threads.end()) {
            out.back().threads = std::move(own->second);
        }
        if (const auto weld = welds.find(summary.id); weld != welds.end()) {
            if (auto facts = document::DescribeWeld(session, weld->second)) {
                out.back().bead = std::move(facts.value.sections);
            }
        }
    }
    return out;
}

void PrepareForDisplay(std::vector<BodyGeometry>& bodies) {
    EnsureMesher();
    std::unordered_map<const kernel::ShapeImpl*, kernel::Shape> originals;
    for (auto& body : bodies) {
        const auto* origin = kernel::OriginOf(body.shape);
        if (origin && originals.contains(origin->original.Impl().get())) {
            body.display = originals.at(origin->original.Impl().get());
            continue;
        }
        const TopoDS_Shape occt = CopyForDisplay(origin ? origin->original : body.shape);
        if (occt.IsNull()) {
            continue;
        }
        // The same source as in the scene, so that the triangles are as fine.
        vtkNew<IVtkTools_ShapeDataSource> source;
        source->SetShape(new IVtkOCC_Shape(occt));
        source->Update();
        body.display = kernel::FromOcctShape(occt);
        if (origin) {
            originals.emplace(origin->original.Impl().get(), body.display);
        }
    }
}

std::vector<drawing::ModelAnnotation> CaptureAnnotations(const document::ICommandSession& session) {
    const auto features = session.ListFeatures();
    const bool hasWelds = std::any_of(features.begin(), features.end(), [](const auto& f) { return f.type == document::FeatureType::Weld; });
    std::vector<drawing::ModelAnnotation> out;
    if (hasWelds || !session.Record(mbd::kAnnotationsRecord).empty()) {
        const mbd::PartFeatures part(session);
        if (const auto set = mbd::AnnotationsOf(session, part); set && set.value.shown) {
            out = mbd::Shown(set.value, part);
        }
    }
    const auto sizes = mbd::SketchSizes(session);
    out.insert(out.end(), sizes.begin(), sizes.end());
    return out;
}

SelectionInfo AreaItem(const std::string& sketchId, int index) {
    return {SelectionKind::Area, sketchId, std::to_string(index), index, sketchId};
}

SelectionInfo VertexItem(const std::string& bodyId, int index) {
    const std::string name = "vertex/" + std::to_string(index);
    return {SelectionKind::Vertex, bodyId, name, index, name};
}

SelectionInfo SketchItem(const std::string& sketchId) {
    return {SelectionKind::Sketch, sketchId, {}, -1, sketchId};
}

std::vector<SelectionInfo> Toggled(std::vector<SelectionInfo> items, const SelectionInfo& item) {
    if (const auto it = std::find(items.begin(), items.end(), item); it != items.end()) {
        items.erase(it);
        return items;
    }
    std::erase_if(items, [&](const auto& other) {
        const bool anyBody = item.kind == SelectionKind::Body || item.kind == SelectionKind::Sketch;
        return other.kind != item.kind || (!anyBody && other.bodyId != item.bodyId);
    });
    items.push_back(item);
    return items;
}

bool operator==(const SketchGeometry& a, const SketchGeometry& b) {
    const auto samePoint = [](const kernel::Vec3& p, const kernel::Vec3& q) {
        return p.x == q.x && p.y == q.y && p.z == q.z;
    };
    return a.id == b.id && std::equal(a.lines.begin(), a.lines.end(), b.lines.begin(), b.lines.end(),
                                      [&](const auto& s, const auto& t) {
                                          return std::equal(s.begin(), s.end(), t.begin(), t.end(), samePoint);
                                      });
}

std::vector<SketchGeometry> CaptureSketches(const document::ICommandSession& session) {
    const auto features = session.ListFeatures();
    const auto notes = document::ReadBrowserNotes(session);
    std::vector<SketchGeometry> out;
    for (const auto& feature : features) {
        if (feature.type == document::FeatureType::Sketch3D && document::IsActive(feature) &&
            document::IsSketchShown(notes, features, feature.id)) {
            out.push_back({feature.id, kernel::SampleEdges(feature.curves)});
            continue;
        }
        if (feature.type != document::FeatureType::Sketch || !feature.sketch || feature.suppressed ||
            !document::IsSketchShown(notes, features, feature.id)) {
            continue;
        }
        const kernel::Vec3& o = feature.plane.origin;
        const kernel::Vec3& n = feature.plane.normal;
        const kernel::Vec3& x = feature.plane.xDir;
        const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        SketchGeometry sketch{feature.id, {}};
        for (const auto& curve : document::ProfileOf(*feature.sketch)) {
            std::vector<kernel::Vec3> line;
            for (const auto& p : kernel::SampleCurve(curve)) {
                line.push_back({o.x + p.u * x.x + p.v * y.x, o.y + p.u * x.y + p.v * y.y,
                                o.z + p.u * x.z + p.v * y.z});
            }
            sketch.lines.push_back(std::move(line));
        }
        out.push_back(std::move(sketch));
    }
    return out;
}

void UseDirectBlending(vtkRenderer* renderer) {
    vtkNew<vtkTranslucentPass> blending;
    vtkNew<vtkRenderStepsPass> steps;
    steps->SetTranslucentPass(blending);
    renderer->SetPass(steps);
}

ModelScene::ModelScene(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    ConfigurePolygonOffset();
    EnsureMesher();
    impl_->renderer = renderer;
    impl_->annotations = std::make_unique<AnnotationLayer>(renderer);
    impl_->datums = std::make_unique<DatumLayer>(renderer);
    impl_->bodyLines = std::make_unique<LineLayer>(renderer);
    impl_->faceGroups = std::make_unique<BodyGroups>(renderer);
    impl_->edgeGroups = std::make_unique<BodyGroups>(renderer);
    impl_->ground = std::make_unique<GroundLayer>(renderer);
    impl_->clouds = std::make_unique<CloudLayer>(renderer);
    impl_->coloredParts = std::make_unique<PartLayer>(renderer);
    impl_->handle = std::make_unique<SectionHandle>(renderer);
    impl_->maps = std::make_unique<ShadowMaps>(renderer);
    impl_->beforeRender = renderer->AddObserver(vtkCommand::StartEvent, impl_.get(), &Impl::BeforeRender);
    impl_->handles = std::make_unique<HandleLayer>(renderer);
    impl_->shapePicker = vtkSmartPointer<IVtkTools_ShapePicker>::New();
    impl_->shapePicker->SetRenderer(renderer);
    impl_->shapePicker->SetPixelTolerance(4);
    impl_->BuildHighlight(impl_->highlightActor, impl_->highlightMapper);
    impl_->BuildHighlight(impl_->hoverActor, impl_->hoverMapper);
    impl_->AddLineActors();
}

ModelScene::~ModelScene() {
    impl_->renderer->RemoveObserver(impl_->beforeRender);
}

SceneSyncResult ModelScene::Sync(const std::vector<BodyGeometry>& bodies) {
    ClearPreview();
    SceneSyncResult result;
    const std::vector<SelectionInfo> selectedBefore = impl_->items;

    std::unordered_set<std::string> present;
    for (const auto& body : bodies) {
        present.insert(body.id);
    }
    for (auto it = impl_->bodies.begin(); it != impl_->bodies.end();) {
        if (present.contains(it->first)) {
            ++it;
            continue;
        }
        impl_->RemoveActors(it->second);
        it = impl_->bodies.erase(it);
        ++result.removed;
    }

    std::unordered_set<std::string> rebuilt;
    for (const auto& body : bodies) {
        const auto it = impl_->bodies.find(body.id);
        if (it != impl_->bodies.end() && it->second.source.Impl() == body.shape.Impl() && it->second.threads == body.threads) {
            it->second.faceRefs = body.faces;
            it->second.edgeRefs = body.edges;
            ++result.unchanged;
            continue;
        }
        if (it != impl_->bodies.end()) {
            impl_->RemoveActors(it->second);
            impl_->bodies.erase(it);
        }
        rebuilt.insert(body.id);
        const auto shared = impl_->SharedBy(body);
        const TopoDS_Shape occt = shared         ? shared->occtShape.Moved(TopLoc_Location(kernel::OriginOf(body.shape)->place))
                                  : body.display ? kernel::OcctShape(body.display)
                                                 : CopyForDisplay(body.shape);
        if (occt.IsNull()) {
            continue;
        }
        auto entry = impl_->BuildEntry(body, occt, shared);
        impl_->MakePickable(entry);
        impl_->bodies[body.id] = std::move(entry);
        ++result.rebuilt;
    }

    std::erase_if(impl_->sharedLooks, [](const auto& known) { return known.second.expired(); });

    impl_->layersChanged = true;
    impl_->UpdateHidden();
    impl_->UpdateGrid();
    impl_->UpdateDatumReach();
    if (!impl_->hasCamera && !impl_->bodies.empty()) {
        SetStandardView(StandardView::Isometric);
    }

    std::vector<SelectionInfo> kept;
    for (auto item : impl_->items) {
        if (impl_->Follow(item, rebuilt.contains(item.bodyId))) {
            kept.push_back(std::move(item));
        }
    }
    if (result.rebuilt + result.removed > 0 || kept.size() != impl_->items.size()) {
        SetHover({}); // Its outline may show the old shape.
    }
    impl_->Select(std::move(kept));
    result.selectionChanged = impl_->items != selectedBefore;
    SetBodyShifts({}); // Also places the new actors of an exploded view.
    impl_->UpdateHighlightForSelection();
    if (!impl_->framePlaces.empty()) {
        impl_->DrawFrames(impl_->frames, impl_->framePlaces); // As long as the model needs it
    }
    return result;
}

bool ModelScene::SetSketches(const std::vector<SketchGeometry>& sketches) {
    if (impl_->sketches == sketches) {
        return false;
    }
    impl_->sketches = sketches;
    impl_->DrawSketches();
    return impl_->DropLostSketches();
}

void ModelScene::SetPointClouds(const std::vector<PointCloudGeometry>& clouds) {
    impl_->clouds->Set(clouds);
}

void ModelScene::SetColoredParts(const ColoredParts& parts) {
    impl_->coloredParts->Set(parts);
}

std::string ModelScene::ColoredPartAt(double x, double y) const {
    return impl_->coloredParts->PartAt(x, y);
}

void ModelScene::SetGuides(const Guides& guides) {
    impl_->guideDots.SetDots(guides.points);
    impl_->chosenDots.SetDots(guides.chosenPoints);
    impl_->chosenLines.SetLines(guides.chosenLines);
    impl_->helperLines.SetLines(guides.helperLines);
    impl_->guideDots.actor->SetVisibility(!guides.points.empty());
    impl_->chosenDots.actor->SetVisibility(!guides.chosenPoints.empty());
    impl_->chosenLines.actor->SetVisibility(!guides.chosenLines.empty());
    impl_->helperLines.actor->SetVisibility(!guides.helperLines.empty());
}

void ModelScene::SetAreas(const std::vector<AreaGeometry>& areas) {
    if (areas.empty() && impl_->areas.empty()) {
        return;
    }
    impl_->areas = areas;
    impl_->DrawAreas();
    impl_->UpdateHighlightForSelection();
}

HandleLayer& ModelScene::Handles() noexcept {
    return *impl_->handles;
}

void ModelScene::SetOpenSketch(const std::string& id) {
    if (impl_->openSketch != id) {
        impl_->openSketch = id;
        impl_->DrawSketches();
        impl_->UpdateHighlightForSelection(); // An open sketch has no outline.
        impl_->UpdateHover();
    }
}

void ModelScene::SetAnnotations(const std::vector<drawing::ModelAnnotation>& annotations) {
    impl_->annotated = annotations;
    impl_->annotations->Set(impl_->standIn ? std::vector<drawing::ModelAnnotation>{} : annotations);
}

void ModelScene::SelectAnnotation(int id) {
    impl_->annotations->Select(id);
}

int ModelScene::PickAnnotation(double x, double y) {
    const auto hit = impl_->annotations->Pick(x, y, 2.0 * impl_->pickRadius);
    if (hit.id == 0) {
        return 0;
    }
    const auto at = impl_->annotations->OnPlane(hit.id, x, y);
    const auto body = impl_->CastRay(x, y, false);
    if (!at || !body.any || impl_->SeesThrough()) {
        return hit.id;
    }
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    impl_->renderer->GetActiveCamera()->GetPosition(eye.data());
    impl_->renderer->GetActiveCamera()->GetDirectionOfProjection(forward.data());
    const double depth = (at->x - eye[0]) * forward[0] + (at->y - eye[1]) * forward[1] + (at->z - eye[2]) * forward[2];
    return depth - body.depth > 0.002 * std::abs(body.depth) ? 0 : hit.id;
}

void ModelScene::SetDatums(const std::vector<document::Datum>& datums) {
    impl_->datums->Set(datums);
    if (!impl_->hasCamera && impl_->bodies.empty() && !std::exchange(impl_->originFramed, true)) {
        SetStandardView(StandardView::Isometric);
        impl_->hasCamera = false; // The first bodies still get framed.
    }
}

void ModelScene::SetChoosingPlane(bool on) {
    impl_->datums->SetChoosing(on);
}

void ModelScene::SetGridPlane(const kernel::Plane3& plane) {
    impl_->gridPlane = plane;
    impl_->gridSize = 0.0; // Draws it again
    impl_->UpdateGrid();
}

void ModelScene::SetDatumsVisible(bool on) {
    impl_->datumsVisible = on;
    impl_->ShowDatumLayer();
}

bool ModelScene::DatumsVisible() const noexcept {
    return impl_->datumsVisible;
}

void ModelScene::SelectDatum(const std::string& id) {
    impl_->datums->Select(id);
}

const std::string& ModelScene::SelectedDatum() const noexcept {
    return impl_->datums->Selected();
}

bool ModelScene::SetDatumHover(const std::string& id) {
    return impl_->datums->SetHover(id);
}

bool ModelScene::IsDatumDrawn(const std::string& id) const {
    return impl_->datums->IsDrawn(id);
}

std::string ModelScene::PickDatum(double x, double y, const SelectionInfo& item) {
    if (item.kind == SelectionKind::Edge || item.kind == SelectionKind::Vertex || item.kind == SelectionKind::Sketch) {
        return {}; // An axis often runs along one.
    }
    const auto hit = impl_->datums->Pick(x, y, 2.0 * impl_->pickRadius);
    if (hit.id.empty()) {
        return {};
    }
    const auto body = impl_->CastRay(x, y, false);
    if (!body.any) {
        return hit.id;
    }
    // Through a plane one sees the model, and means that.
    return hit.onLine && hit.depth < body.depth - 0.002 * std::abs(body.depth) ? hit.id : std::string();
}

std::optional<kernel::Vec3> ModelScene::OnAnnotationPlane(int id, double x, double y) const {
    return impl_->annotations->OnPlane(id, x, y);
}

void ModelScene::ShowPreview(const document::FeaturePreview& preview) {
    using kernel::BooleanOp;
    impl_->ClearPreview();
    const auto add = [this](const kernel::Shape& source, const std::string& id) -> BodyRenderEntry* {
        const TopoDS_Shape shape = CopyForDisplay(source);
        if (shape.IsNull()) {
            return nullptr;
        }
        auto entry = impl_->BuildEntry({id, source, {}, {}, {}}, shape);
        entry.shadedActor->PickableOff();
        entry.edgeActor->PickableOff();
        entry.edgeActor->GetProperty()->SetColor(0.02, 0.45, 0.72);
        impl_->preview.push_back(std::move(entry));
        return &impl_->preview.back();
    };
    for (const auto& body : preview.bodies) {
        const bool isNew = !impl_->bodies.contains(body.id);
        impl_->MakeGhost(body.id);
        if (auto* entry = add(body.shape, body.id); entry && isNew) {
            entry->tint = {0.93, 0.82, 0.52};
            entry->shadedActor->GetProperty()->SetColor(entry->tint->data());
        }
    }
    for (const auto& change : preview.changes) {
        auto* entry = add(change.shape, {});
        if (!entry) {
            continue;
        }
        const std::array<double, 3> color = change.op == BooleanOp::Fuse  ? std::array{0.20, 0.72, 0.30}
                                            : change.op == BooleanOp::Cut ? std::array{0.88, 0.20, 0.16}
                                                                          : std::array{0.16, 0.42, 0.90};
        // Over the result, whose faces often lie in the same place
        entry->shadedMapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-1.0, -1.0);
        entry->isChange = true;
        ShadeFaces(entry->shadedActor, FaceLook::Plain);
        entry->shadedActor->SetDrawn(true); // In a wireframe too
        entry->edgeActor->VisibilityOn();
        vtkProperty* look = entry->shadedActor->GetProperty();
        look->SetRepresentationToSurface();
        look->SetInterpolationToGouraud();
        look->SetColor(color[0], color[1], color[2]);
        look->SetAmbient(0.35);
        look->SetDiffuse(0.65);
        look->SetOpacity(0.45);
        entry->edgeActor->GetProperty()->SetColor(0.7 * color[0], 0.7 * color[1], 0.7 * color[2]);
        if (change.op == BooleanOp::Cut) {
            // In front of the body, which would hide most of it
            for (auto* mapper : {entry->shadedActor->GetMapper(), entry->edgeActor->GetMapper()}) {
                mapper->SetResolveCoincidentTopologyToPolygonOffset();
                mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(0.0, -33000.0);
                mapper->SetRelativeCoincidentTopologyLineOffsetParameters(0.0, -33000.0);
            }
        }
    }
    for (const auto& id : preview.removedBodyIds) {
        impl_->MakeGhost(id);
    }
    if (preview.jointOrigin) {
        impl_->DrawFrames(impl_->previewFrame, {*preview.jointOrigin});
    }
    if (!preview.lines.empty()) {
        impl_->previewLines.SetLines(preview.lines);
        impl_->previewLines.actor->VisibilityOn();
    }
    if (preview.place) {
        using document::DatumKind;
        using document::FeatureType;
        const auto kind = preview.type == FeatureType::WorkPlane  ? DatumKind::Plane
                          : preview.type == FeatureType::WorkAxis ? DatumKind::Axis
                                                                  : DatumKind::Point;
        impl_->datums->SetPreview(document::Datum{"preview", {}, kind, *preview.place, true});
    }
    impl_->layersChanged = true;
    impl_->UpdateHighlightForSelection();
    if (!impl_->hasCamera && !impl_->preview.empty()) {
        SetStandardView(StandardView::Isometric); // The first body of the document
    }
}

void ModelScene::SetFrames(const std::vector<kernel::Plane3>& frames) {
    impl_->framePlaces = frames;
    impl_->DrawFrames(impl_->frames, frames);
}

void ModelScene::SetSurroundings(const std::vector<kernel::Shape>& shapes) {
    for (auto& entry : impl_->surroundings) {
        impl_->renderer->RemoveActor(entry.shadedActor);
        impl_->renderer->RemoveActor(entry.edgeActor);
        impl_->RemoveCut(entry);
    }
    impl_->surroundings.clear();
    for (const auto& shape : shapes) {
        const TopoDS_Shape occt = CopyForDisplay(shape);
        if (occt.IsNull()) {
            continue;
        }
        auto entry = impl_->BuildEntry({{}, shape, {}, {}, {}}, occt);
        entry.shadedActor->PickableOff();
        entry.edgeActor->PickableOff();
        entry.shadedActor->GetProperty()->SetColor(0.72, 0.76, 0.82);
        entry.shadedActor->GetProperty()->SetOpacity(0.22);
        entry.edgeActor->GetProperty()->SetOpacity(0.35);
        impl_->surroundings.push_back(std::move(entry));
    }
}

void ModelScene::SetHanging(const std::vector<kernel::Shape>& shapes, const kernel::Plane3& place) {
    for (auto& entry : impl_->hanging) {
        impl_->renderer->RemoveActor(entry.shadedActor);
        impl_->renderer->RemoveActor(entry.edgeActor);
        impl_->RemoveCut(entry);
    }
    impl_->hanging.clear();
    for (const auto& shape : shapes) {
        const TopoDS_Shape occt = CopyForDisplay(shape);
        if (occt.IsNull()) {
            continue;
        }
        auto entry = impl_->BuildEntry({{}, shape, {}, {}, {}}, occt);
        entry.shadedActor->PickableOff();
        entry.edgeActor->PickableOff();
        entry.shadedActor->GetProperty()->SetOpacity(0.7);
        impl_->hanging.push_back(std::move(entry));
    }
    MoveHanging(place);
}

void ModelScene::MoveHanging(const kernel::Plane3& place) {
    if (impl_->hanging.empty()) {
        return;
    }
    impl_->layersChanged = true;
    const auto matrix = MatrixOf(place);
    for (auto& entry : impl_->hanging) {
        entry.shadedActor->SetUserMatrix(matrix);
        entry.edgeActor->SetUserMatrix(matrix);
    }
}

void ModelScene::ClearPreview() {
    impl_->ClearPreview();
}

void ModelScene::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    impl_->askedToHide = {bodyIds.begin(), bodyIds.end()};
    impl_->UpdateHidden();
    impl_->layersChanged = true;
    impl_->UpdateHighlightForSelection();
}

std::vector<std::string> ModelScene::HiddenBodies() const {
    std::vector<std::string> ids(impl_->askedToHide.begin(), impl_->askedToHide.end());
    std::sort(ids.begin(), ids.end());
    return ids;
}

void ModelScene::SetReplacedBody(const std::string& bodyId) {
    if (impl_->replaced == bodyId) {
        return;
    }
    impl_->replaced = bodyId;
    impl_->layersChanged = true;
    for (auto& [id, entry] : impl_->bodies) {
        entry.edgeActor->GetProperty()->SetOpacity(1.0);
        impl_->ApplyDisplayMode(id, entry);
    }
}

void ModelScene::SetExplodedView(const std::vector<BodyShift>& shifts, bool trails) {
    impl_->exploded = shifts;
    impl_->showsTrails = trails;
    SetBodyShifts({});
}

void ModelScene::SetBodyShifts(const std::vector<BodyShift>& wanted) {
    const auto& shifts = wanted.empty() ? impl_->exploded : wanted;
    const auto place = [this](const std::string& id, vtkMatrix4x4* matrix) {
        if (const auto it = impl_->bodies.find(id); it != impl_->bodies.end()) {
            for (vtkActor* actor : std::initializer_list<vtkActor*>{it->second.shadedActor.Get(), it->second.edgeActor.Get(), it->second.cutActor.Get(), it->second.cutBorder.Get()}) {
                if (actor) {
                    actor->SetUserMatrix(matrix);
                }
            }
            for (const auto& actor : it->second.decalActors) {
                actor->SetUserMatrix(matrix);
            }
        }
    };
    if (shifts.empty() && impl_->shifted.empty()) {
        return;
    }
    impl_->layersChanged = true;
    for (const auto& [id, motion] : impl_->shifted) {
        place(id, nullptr);
    }
    impl_->shifted.clear();
    for (const auto& shift : shifts) {
        const auto& [o, z, x] = shift.motion;
        const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
        place(shift.bodyId, MatrixOf(shift.motion));
        gp_Trsf motion;
        motion.SetValues(x.x, y.x, z.x, o.x, x.y, y.y, z.y, o.y, x.z, y.z, z.z, o.z);
        impl_->shifted[shift.bodyId] = motion;
    }
    std::vector<std::vector<kernel::Vec3>> trails;
    for (const auto& shift : impl_->exploded) {
        const auto body = impl_->bodies.find(shift.bodyId);
        if (!impl_->showsTrails || body == impl_->bodies.end() || impl_->IsHidden(shift.bodyId)) {
            continue;
        }
        const auto* box = body->second.shadedActor->GetMapper()->GetBounds(); // Not moved
        const kernel::Vec3 from{0.5 * (box[0] + box[1]), 0.5 * (box[2] + box[3]), 0.5 * (box[4] + box[5])};
        const gp_Pnt to = gp_Pnt(from.x, from.y, from.z).Transformed(impl_->shifted[shift.bodyId]);
        trails.push_back({from, {to.X(), to.Y(), to.Z()}});
    }
    impl_->trails.SetLines(trails);
    impl_->trails.actor->SetVisibility(trails.empty() ? 0 : 1);
    impl_->UpdateHighlightForSelection();
    impl_->UpdateHover();
}

std::optional<std::pair<std::string, kernel::Vec3>> ModelScene::BodyPointAt(double x, double y) const {
    const auto hit = impl_->CastRay(x, y, false);
    if (hit.item.kind == SelectionKind::None) {
        return std::nullopt;
    }
    return std::pair{hit.item.bodyId, kernel::Vec3{hit.point.X(), hit.point.Y(), hit.point.Z()}};
}

kernel::Vec3 ModelScene::PointAtDepthOf(double x, double y, const kernel::Vec3& depth) const {
    vtkRenderer* renderer = impl_->renderer;
    std::array<double, 3> display{};
    renderer->SetWorldPoint(depth.x, depth.y, depth.z, 1.0);
    renderer->WorldToDisplay();
    renderer->GetDisplayPoint(display.data());
    std::array<double, 4> at{};
    renderer->SetDisplayPoint(x, y, display[2]);
    renderer->DisplayToWorld();
    renderer->GetWorldPoint(at.data());
    return {at[0] / at[3], at[1] / at[3], at[2] / at[3]};
}

void ModelScene::SetStyle(SceneStyle style) {
    if (impl_->style == style) {
        return;
    }
    impl_->style = style;
    vtkRenderer* renderer = impl_->renderer;
    const bool isPaper = style == SceneStyle::Paper;
    if (isPaper) {
        renderer->GetBackground(impl_->backdrop[0]);
        renderer->GetBackground2(impl_->backdrop[1]);
        impl_->backdropGradient = renderer->GetGradientBackground();
        renderer->GradientBackgroundOff();
        renderer->SetBackground(0.945, 0.949, 0.957);
        impl_->UpdateGrid();
    } else {
        renderer->SetBackground(impl_->backdrop[0]);
        renderer->SetBackground2(impl_->backdrop[1]);
        renderer->SetGradientBackground(impl_->backdropGradient);
    }
    impl_->ShowDatumLayer();
    impl_->gridLines.actor->SetVisibility(isPaper ? 1 : 0);
    impl_->gridAxes.actor->SetVisibility(isPaper ? 1 : 0);
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(id, entry);
    }
    impl_->UpdateHighlightForSelection();
}

void ModelScene::SetFinishLight(LightingPreset preset) {
    if (impl_->finishLight == preset) {
        return;
    }
    impl_->finishLight = preset;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(id, entry);
    }
    impl_->UpdateHighlightForSelection();
}

SceneStyle ModelScene::Style() const noexcept {
    return impl_->style;
}

void ModelScene::SetSection(const std::optional<kernel::Plane3>& plane) {
    SetSectionView(plane ? std::optional(SectionView{SectionView::Kind::Half, *plane}) : std::nullopt);
}

void ModelScene::SetSectionView(const std::optional<SectionView>& view) {
    impl_->section = view;
    impl_->firstPlane = view ? std::optional(view->first) : std::nullopt;
    const auto place = [](vtkPlane* to, const kernel::Plane3& from) {
        to->SetOrigin(from.origin.x, from.origin.y, from.origin.z);
        to->SetNormal(-from.normal.x, -from.normal.y, -from.normal.z);
    };
    if (view) {
        place(impl_->cutPlanes[0], view->first);
    }
    if (view && view->HasTwoPlanes()) {
        place(impl_->cutPlanes[1], *view->second);
    }
    for (auto& [id, entry] : impl_->bodies) {
        impl_->CutBody(entry);
        impl_->ApplyDisplayMode(id, entry);
    }
    for (auto* others : {&impl_->preview, &impl_->surroundings}) {
        for (auto& entry : *others) {
            impl_->CutBody(entry);
        }
    }
    const Cut cut = impl_->CurrentCut();
    CutActor(impl_->highlightActor, cut);
    CutActor(impl_->hoverActor, cut);
    impl_->annotations->SetCut(cut);
    impl_->clouds->SetCut(cut);
    impl_->coloredParts->SetCut(cut);
    if (impl_->shifted.empty()) {
        return;
    }
    for (auto& [id, entry] : impl_->bodies) {
        if (entry.cutActor) {
            entry.cutActor->SetUserMatrix(entry.shadedActor->GetUserMatrix());
            entry.cutBorder->SetUserMatrix(entry.shadedActor->GetUserMatrix());
        }
    }
}

const std::optional<SectionView>& ModelScene::CurrentSectionView() const noexcept {
    return impl_->section;
}

const std::optional<kernel::Plane3>& ModelScene::Section() const noexcept {
    return impl_->firstPlane;
}

void ModelScene::SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns) {
    const auto box = impl_->ModelBox();
    if (!plane || !box) {
        impl_->handle->Set(std::nullopt, turns, 0.0);
        return;
    }
    // The handle belongs in the middle of the model, wherever the plane has its origin.
    const auto& b = *box;
    const kernel::Vec3 middle{0.5 * (b[0] + b[1]), 0.5 * (b[2] + b[3]), 0.5 * (b[4] + b[5])};
    kernel::Plane3 placed = *plane;
    const auto& [o, n, x] = *plane;
    const double away = (middle.x - o.x) * n.x + (middle.y - o.y) * n.y + (middle.z - o.z) * n.z;
    placed.origin = {middle.x - away * n.x, middle.y - away * n.y, middle.z - away * n.z};
    impl_->handle->Set(placed, turns, 1.1 * std::hypot(b[1] - b[0], b[3] - b[2], b[5] - b[4]));
}

SectionGrip ModelScene::PickSectionHandle(double x, double y) const {
    return impl_->handle->Pick(x, y, 4.0 * impl_->pickRadius);
}

bool ModelScene::SetSectionHandleHover(SectionGrip grip) {
    return impl_->handle->SetHover(grip);
}

std::optional<double> ModelScene::SectionDrag(const kernel::Plane3& start, SectionGrip grip, const std::array<double, 2>& from,
                                              const std::array<double, 2>& to) const {
    return DragOfSection(impl_->renderer, start, grip, from, to);
}

bool ModelScene::SetObjectVisibility(const ObjectVisibility& kinds) {
    impl_->kinds = kinds;
    impl_->UpdateHidden();
    impl_->layersChanged = true;
    impl_->DrawSketches();
    impl_->datums->SetKinds(kinds);
    impl_->annotations->SetShown(kinds.annotations, kinds.welds);
    const bool lost = impl_->DropLostSketches();
    impl_->UpdateHighlightForSelection();
    return lost;
}

const ObjectVisibility& ModelScene::CurrentObjectVisibility() const noexcept {
    return impl_->kinds;
}

void ModelScene::SetGroundAndShadows(const GroundAndShadows& wanted) {
    impl_->shadows = wanted;
    impl_->ground->Set(wanted);
}

const GroundAndShadows& ModelScene::CurrentGroundAndShadows() const noexcept {
    return impl_->shadows;
}

double ModelScene::CutArea(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    if (it == impl_->bodies.end() || !it->second.cutActor) {
        return 0.0;
    }
    auto* cut = vtkPolyData::SafeDownCast(it->second.cutActor->GetMapper()->GetInputDataObject(0, 0));
    double area = 0.0;
    for (vtkIdType i = 0; i < cut->GetNumberOfCells(); ++i) {
        if (auto* triangle = vtkTriangle::SafeDownCast(cut->GetCell(i))) {
            area += triangle->ComputeArea();
        }
    }
    return area;
}

void ModelScene::SetPickRadius(double pixels) {
    impl_->pickRadius = pixels;
    impl_->shapePicker->SetPixelTolerance(static_cast<int>(std::lround(2.0 * pixels))); // The size of a square
}

SelectionInfo ModelScene::Pick(double x, double y) {
    return Pick(x, y, impl_->filter);
}

SelectionInfo ModelScene::Pick(double x, double y, SelectionFilter filter) {
    if (filter == SelectionFilter::Areas || filter == SelectionFilter::AreasAndFaces) {
        const auto [area, away] = impl_->PickArea(x, y);
        if (area.kind != SelectionKind::None || filter == SelectionFilter::Areas) {
            return area;
        }
        filter = SelectionFilter::Faces;
    }
    impl_->shapePicker->SetRenderer(impl_->renderer);
    const bool everything = filter == SelectionFilter::Everything;
    if (filter == SelectionFilter::Sketches) {
        return impl_->PickSketch(x, y);
    }
    // The smaller target wins: a corner over the edges that end in it.
    if (everything || filter == SelectionFilter::Vertices) {
        const SelectionInfo corner = impl_->PickCorner(x, y);
        if (corner.kind != SelectionKind::None || !everything) {
            return corner;
        }
    }
    // An edge wins over the faces beside it, because it is the smaller target.
    if (!impl_->bodies.empty() && (everything || filter == SelectionFilter::FacesAndEdges || filter == SelectionFilter::Edges)) {
        const SelectionInfo edge = impl_->PickKind(x, y, false);
        const bool seen = edge.kind != SelectionKind::None && !impl_->IsCovered(edge, x, y);
        if (seen || filter == SelectionFilter::Edges) {
            return seen ? edge : SelectionInfo{};
        }
    }
    if (everything) {
        if (const SelectionInfo sketch = impl_->PickSketch(x, y); sketch.kind != SelectionKind::None) {
            return sketch;
        }
    }
    if (impl_->bodies.empty()) {
        return {};
    }
    SelectionInfo face = impl_->PickFace(x, y).item;
    if (filter == SelectionFilter::Bodies && face.kind != SelectionKind::None) {
        return {SelectionKind::Body, face.bodyId, {}, -1, face.bodyId};
    }
    return face;
}

std::vector<SelectionInfo> ModelScene::ItemsUnder(double x, double y, SelectionFilter filter) {
    return impl_->Under(x, y, filter);
}

std::vector<SelectionInfo> ModelScene::ItemsInWindow(double x0, double y0, double x1, double y1, bool touching,
                                                     SelectionFilter filter) {
    return impl_->InWindow({std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)}, touching, filter);
}

std::optional<kernel::Vec3> ModelScene::VertexPoint(const SelectionInfo& item) const {
    const auto at = impl_->CornerPoint(item);
    return at ? std::optional(kernel::Vec3{(*at)[0], (*at)[1], (*at)[2]}) : std::nullopt;
}

void ModelScene::SetSelection(const SelectionInfo& selection) {
    SetSelectedItems({selection});
}

void ModelScene::ToggleSelection(const SelectionInfo& item) {
    if (item.kind != SelectionKind::None) {
        SetSelectedItems(Toggled(impl_->items, item));
    }
}

void ModelScene::SetSelectedItems(const std::vector<SelectionInfo>& items) {
    impl_->Select(items);
    impl_->UpdateHighlightForSelection();
    impl_->UpdateHover();
}

const std::vector<SelectionInfo>& ModelScene::SelectedItems() const noexcept {
    return impl_->items;
}

void ModelScene::SetSelectionFilter(SelectionFilter filter) {
    impl_->filter = filter;
}

SelectionFilter ModelScene::CurrentSelectionFilter() const noexcept {
    return impl_->filter;
}

bool ModelScene::SetHover(const SelectionInfo& item) {
    if (impl_->hover == item) {
        return false;
    }
    impl_->hover = item;
    impl_->UpdateHover();
    return true;
}

const SelectionInfo& ModelScene::Hover() const noexcept {
    return impl_->hover;
}

const SelectionInfo& ModelScene::Selection() const noexcept {
    return impl_->selection;
}

void ModelScene::SetDisplayMode(DisplayMode mode) {
    if (impl_->displayMode == mode) {
        return;
    }
    impl_->displayMode = mode;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(id, entry);
        impl_->ApplyDisplayMode(id, entry);
    }
    for (auto& entry : impl_->preview) {
        if (entry.isChange) {
            continue;
        }
        impl_->ApplyCurrentAppearance({}, entry);
        if (entry.tint) {
            entry.shadedActor->GetProperty()->SetColor(entry.tint->data());
        }
        impl_->ApplyDisplayMode({}, entry);
    }
    const auto ghosts = std::exchange(impl_->ghosts, {});
    for (const auto& id : ghosts) {
        impl_->MakeGhost(id);
    }
    impl_->layersChanged = true;
    const bool onPaper = PartsOf(mode).paper;
    if (onPaper && !impl_->paper) {
        impl_->paper = MakePaper();
    }
    if (impl_->paper) {
        impl_->renderer->SetBackgroundTexture(onPaper ? impl_->paper.Get() : nullptr);
        impl_->renderer->SetTexturedBackground(onPaper);
    }
}

DisplayMode ModelScene::CurrentDisplayMode() const noexcept {
    return impl_->displayMode;
}

void ModelScene::SetBodyLooks(const std::vector<BodyLook>& looks) {
    impl_->looks.clear();
    for (const auto& look : looks) {
        impl_->looks[look.bodyId] = look;
    }
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(id, entry);
    }
    for (const auto& id : std::vector<std::string>(impl_->ghosts)) {
        impl_->MakeGhost(id); // It lost its see-through look.
    }
}

void ModelScene::SetCenterMark(const std::optional<kernel::Vec3>& at) {
    for (auto& actor : impl_->centerMark) {
        if (actor) {
            impl_->renderer->RemoveViewProp(actor);
            actor = nullptr;
        }
    }
    if (!at) {
        return;
    }
    // The usual sign: a circle with two dark and two white quarters.
    // Pixels, more of them on a sharp screen
    auto* window = impl_->renderer->GetRenderWindow();
    const double radius = 9.0 * std::max(1.0, window ? window->GetDPI() / 72.0 : 1.0);
    constexpr int kSteps = 12;      // Of a quarter
    for (std::size_t dark = 0; dark < 2; ++dark) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> sectors;
        for (int quarter = dark == 1 ? 0 : 1; quarter < 4; quarter += 2) {
            std::vector<vtkIdType> corners{points->InsertNextPoint(0.0, 0.0, 0.0)};
            for (int i = 0; i <= kSteps; ++i) {
                const double angle = 0.5 * std::numbers::pi * (quarter + static_cast<double>(i) / kSteps);
                corners.push_back(points->InsertNextPoint(radius * std::cos(angle), radius * std::sin(angle), 0.0));
            }
            sectors->InsertNextCell(static_cast<vtkIdType>(corners.size()), corners.data());
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetPolys(sectors);
        vtkNew<vtkPolyDataMapper2D> mapper;
        mapper->SetInputData(data);
        auto actor = vtkSmartPointer<vtkActor2D>::New();
        actor->SetMapper(mapper);
        actor->GetPositionCoordinate()->SetCoordinateSystemToWorld();
        actor->GetPositionCoordinate()->SetValue(at->x, at->y, at->z);
        const double shade = dark == 1 ? 0.08 : 1.0;
        actor->GetProperty()->SetColor(shade, shade, shade);
        actor->PickableOff();
        impl_->renderer->AddViewProp(actor);
        impl_->centerMark[dark] = actor;
    }
}

bool ModelScene::ApplyAppearance(const std::string& presetId) {
    const PbrMaterialSpec* preset = nullptr;
    if (!presetId.empty() && presetId != "default") {
        preset = FindMaterialPreset(presetId);
        if (!preset) {
            return false;
        }
    }
    impl_->appearance = preset;
    for (auto& [id, entry] : impl_->bodies) {
        impl_->ApplyCurrentAppearance(id, entry);
    }
    return true;
}

vtkScalarsToColors* ModelScene::ShowOverlay(
    const std::string& bodyId,
    const std::vector<double>& pointScalars) {
    const auto it = impl_->bodies.find(bodyId);
    if (it == impl_->bodies.end() || pointScalars.empty()) {
        return nullptr;
    }
    BodyRenderEntry& entry = it->second;
    entry.shadedMapper->Update();
    vtkPolyData* poly = vtkPolyData::SafeDownCast(entry.shadedMapper->GetInput());
    if (!poly) {
        return nullptr;
    }
    const vtkIdType numPts = poly->GetNumberOfPoints();
    if (pointScalars.size() != static_cast<std::size_t>(numPts)) {
        return nullptr; // Repeating or truncating values would draw a false result.
    }
    vtkNew<vtkDoubleArray> arr;
    arr->SetName("SimScalar");
    arr->SetNumberOfTuples(numPts);
    for (vtkIdType i = 0; i < numPts; ++i) {
        arr->SetValue(i, pointScalars[static_cast<std::size_t>(i)]);
    }
    poly->GetPointData()->SetScalars(arr);

    double range[2]{};
    arr->GetRange(range);
    vtkNew<vtkLookupTable> lut;
    lut->SetHueRange(0.667, 0.0); // Classic FEA blue -> red colormap
    lut->SetRange(range[0], range[1] > range[0] ? range[1] : range[0] + 1.0);
    lut->Build();

    entry.shadedMapper->SetScalarModeToDefault();
    entry.shadedMapper->SetColorModeToDefault();
    entry.shadedMapper->SetLookupTable(lut);
    entry.shadedMapper->SetScalarRange(range);
    entry.shadedMapper->ScalarVisibilityOn();
    entry.hasOverlay = true;
    impl_->ShowDecals(bodyId, entry);
    return entry.shadedMapper->GetLookupTable();
}

void ModelScene::ClearOverlay() {
    for (auto& [id, entry] : impl_->bodies) {
        entry.shadedMapper->ScalarVisibilityOff();
        entry.hasOverlay = false;
        impl_->PaintFaces(id, entry);
        impl_->ShowDecals(id, entry);
    }
}

bool ModelScene::HasOverlay() const noexcept {
    return std::any_of(impl_->bodies.begin(), impl_->bodies.end(), [](const auto& body) {
        return body.second.hasOverlay;
    });
}

namespace {

/// Colors each pixel by the direction in which its surface reflects the view.
std::string StripeShader(double count, bool upright) {
    std::ostringstream code;
    code.imbue(std::locale::classic());
    code << "//VTK::Light::Impl\n"
            "  vec3 stripeRay = cameraParallel != 0 ? vec3(0.0, 0.0, -1.0) : normalize(vertexVC.xyz);\n"
            "  vec3 stripeOut = reflect(stripeRay, normalize(normalVCVSOutput));\n"
         << "  float stripeAt = asin(clamp(stripeOut." << (upright ? 'x' : 'y') << ", -1.0, 1.0)) / 3.14159265 * " << std::fixed
         << count << ";\n"
         // The edge of a stripe is as wide as a pixel, so that it is neither blurred nor jagged.
         << "  float stripeWave = abs(fract(stripeAt) - 0.5) - 0.25;\n"
            "  float stripeEdge = max(fwidth(stripeAt), 1.0e-5);\n"
            "  float stripe = clamp(stripeWave / stripeEdge + 0.5, 0.0, 1.0);\n"
            "  gl_FragData[0].rgb = mix(vec3(0.06), vec3(0.96), stripe);\n";
    return code.str();
}

/// Colors each pixel by what its surface would mirror. The program shares `normalMatrix` with the
/// vertex shader. It turns the model into the view, and used from the other side, back again.
std::string MirrorShader(Surroundings around, double turnDegrees) {
    const double turn = turnDegrees * vtkMath::Pi() / 180.0;
    std::ostringstream code;
    code.imbue(std::locale::classic());
    code << std::fixed
         << "//VTK::Light::Impl\n"
            "  vec3 mirrorRay = cameraParallel != 0 ? vec3(0.0, 0.0, -1.0) : normalize(vertexVC.xyz);\n"
            "  vec3 mirrorWay = normalize(reflect(mirrorRay, normalize(normalVCVSOutput)) * normalMatrix);\n"
         << "  mirrorWay.xy = mat2(" << std::cos(turn) << ", " << -std::sin(turn) << ", " << std::sin(turn) << ", " << std::cos(turn)
         << ") * mirrorWay.xy;\n"
            "  float mirrorAround = atan(mirrorWay.y, mirrorWay.x);\n"
            "  float mirrorUp = asin(clamp(mirrorWay.z, -1.0, 1.0));\n";
    if (around == Surroundings::Studio) {
        // A dark room with a long lamp above, upright lamps at the walls, and a window with four panes
        code << "  vec3 mirrored = mix(vec3(0.05), vec3(0.24), smoothstep(-0.9, 1.0, mirrorWay.z));\n"
                "  float mirrorLamp = 0.0;\n"
                "  if (mirrorWay.z > 0.05) {\n"
                "    vec2 mirrorAt = abs(mirrorWay.xy / mirrorWay.z);\n"
                "    mirrorLamp = (1.0 - smoothstep(1.15, 1.2, mirrorAt.x)) * (1.0 - smoothstep(0.28, 0.32, mirrorAt.y));\n"
                "  }\n"
                "  float mirrorTall = smoothstep(-0.35, -0.32, mirrorUp) * (1.0 - smoothstep(0.62, 0.65, mirrorUp));\n"
                "  for (int i = 0; i < 3; ++i) {\n"
                "    float mirrorSide = abs(mirrorAround - (float(i) * 1.5 - 0.4));\n"
                "    mirrorLamp = max(mirrorLamp, mirrorTall * (1.0 - smoothstep(0.09, 0.11, mirrorSide)));\n"
                "  }\n"
                "  vec2 mirrorPane = abs(vec2(mirrorAround + 1.7, mirrorUp - 0.25));\n"
                "  float mirrorGlass = smoothstep(0.02, 0.03, min(mirrorPane.x, mirrorPane.y)) * (1.0 - smoothstep(0.36, 0.38, max(mirrorPane.x, mirrorPane.y)));\n"
                "  mirrorLamp = max(mirrorLamp, 0.9 * mirrorGlass);\n"
                "  mirrored = mix(mirrored, vec3(1.0, 0.99, 0.96), mirrorLamp);\n";
    } else {
        // A clear sky with the sun, hills at the horizon, and land that gets darker towards the viewer
        code << "  float mirrorHills = 0.05 + 0.035 * sin(mirrorAround * 5.0) + 0.02 * sin(mirrorAround * 13.0 + 1.0);\n"
                "  vec3 mirrored = mix(vec3(0.93, 0.95, 0.97), vec3(0.16, 0.40, 0.76), smoothstep(0.0, 1.1, mirrorUp));\n"
                "  vec3 mirrorSun = normalize(vec3(-0.5, -0.6, 0.62));\n"
                "  mirrored = mix(mirrored, vec3(1.0, 0.98, 0.88), smoothstep(0.985, 0.99, dot(mirrorWay, mirrorSun)));\n"
                "  mirrored = mix(vec3(0.25, 0.33, 0.36), mirrored, smoothstep(mirrorHills - 0.005, mirrorHills + 0.005, mirrorUp));\n"
                "  vec3 mirrorLand = mix(vec3(0.46, 0.42, 0.32), vec3(0.14, 0.12, 0.09), smoothstep(0.0, 1.2, -mirrorUp));\n"
                "  mirrored = mix(mirrorLand, mirrored, smoothstep(-0.004, 0.004, mirrorUp));\n";
    }
    code << "  gl_FragData[0].rgb = mirrored;\n";
    return code.str();
}

} // namespace

void ModelScene::SetPainting(const std::optional<Painting>& painting) {
    if (impl_->painting) {
        impl_->renderer->RemoveActor(impl_->painting);
        impl_->painting = nullptr;
    }
    if (!painting || painting->triangles.empty()) {
        return;
    }
    const std::size_t count = painting->points.size();
    const bool isSmooth = painting->normals.size() == count;
    const bool hasStripes = painting->stripes > 0.0 && isSmooth;
    const bool isMirror = painting->mirrors != Surroundings::None && isSmooth;
    const bool hasShader = hasStripes || isMirror; // It makes the colors.
    const bool byPoint = painting->pointColors.size() == count;
    if (!hasShader && !byPoint && painting->colors.size() != painting->triangles.size()) {
        return;
    }
    vtkNew<vtkPoints> points;
    points->SetNumberOfPoints(static_cast<vtkIdType>(painting->points.size()));
    for (std::size_t i = 0; i < painting->points.size(); ++i) {
        points->SetPoint(static_cast<vtkIdType>(i), painting->points[i].data());
    }
    vtkNew<vtkCellArray> cells;
    vtkNew<vtkUnsignedCharArray> colors;
    colors->SetNumberOfComponents(3);
    for (std::size_t i = 0; i < painting->triangles.size(); ++i) {
        cells->InsertNextCell(3);
        for (const auto corner : painting->triangles[i]) {
            cells->InsertCellPoint(static_cast<vtkIdType>(corner));
        }
        if (!hasShader && !byPoint) {
            colors->InsertNextTypedTuple(painting->colors[i].data());
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetPolys(cells);
    if (isSmooth) {
        vtkNew<vtkFloatArray> normals;
        normals->SetNumberOfComponents(3);
        for (const auto& normal : painting->normals) {
            normals->InsertNextTypedTuple(normal.data());
        }
        data->GetPointData()->SetNormals(normals);
    }
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    if (hasShader) {
        mapper->ScalarVisibilityOff();
    } else if (byPoint) {
        for (const auto& color : painting->pointColors) {
            colors->InsertNextTypedTuple(color.data());
        }
        data->GetPointData()->SetScalars(colors);
        mapper->SetScalarModeToUsePointData();
    } else {
        data->GetCellData()->SetScalars(colors);
        mapper->SetScalarModeToUseCellData();
    }
    // Above the surface of the body, and below its edges and the selection
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-0.5, -0.5);
    impl_->painting = vtkSmartPointer<vtkActor>::New();
    impl_->painting->SetMapper(mapper);
    impl_->painting->PickableOff();
    if (isSmooth) {
        impl_->painting->GetProperty()->SetInterpolationToPhong();
    } else {
        impl_->painting->GetProperty()->SetInterpolationToFlat();
    }
    impl_->painting->GetProperty()->SetAmbient(0.6);
    impl_->painting->GetProperty()->SetDiffuse(0.45);
    if (hasStripes) {
        impl_->painting->GetShaderProperty()->AddFragmentShaderReplacement(
            "//VTK::Light::Impl", true, StripeShader(painting->stripes, painting->uprightStripes), false);
    } else if (isMirror) {
        impl_->painting->GetShaderProperty()->AddFragmentShaderReplacement(
            "//VTK::Light::Impl", true, MirrorShader(painting->mirrors, painting->turnDegrees), false);
    }
    impl_->renderer->AddActor(impl_->painting);
}

void ModelScene::SetStandIn(const std::optional<StandIn>& standIn) {
    Impl& own = *impl_;
    if (own.standInFaces) {
        own.renderer->RemoveActor(own.standInFaces);
        own.standInFaces = nullptr;
    }
    const bool shown = standIn && !standIn->triangles.empty() && standIn->normals.size() == standIn->points.size();
    own.standIn = shown ? standIn : std::nullopt;
    if (shown) {
        const auto count = static_cast<vtkIdType>(standIn->points.size());
        own.standInPoints = vtkSmartPointer<vtkPoints>::New();
        own.standInPoints->SetNumberOfPoints(count);
        own.standInNormals = vtkSmartPointer<vtkFloatArray>::New();
        own.standInNormals->SetNumberOfComponents(3);
        own.standInNormals->SetNumberOfTuples(count);
        own.PlaceStandIn();
        vtkNew<vtkCellArray> cells;
        for (const auto& triangle : standIn->triangles) {
            cells->InsertNextCell(3);
            for (const auto corner : triangle) {
                cells->InsertCellPoint(static_cast<vtkIdType>(corner));
            }
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(own.standInPoints);
        data->SetPolys(cells);
        data->GetPointData()->SetNormals(own.standInNormals);
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(data);
        mapper->ScalarVisibilityOff();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        own.standInFaces = vtkSmartPointer<vtkActor>::New();
        own.standInFaces->SetMapper(mapper);
        own.standInFaces->PickableOff();
        if (const auto body = own.bodies.find(standIn->bodyId); body != own.bodies.end()) {
            own.standInFaces->GetProperty()->DeepCopy(body->second.shadedActor->GetProperty());
            own.standInLines[0].actor->GetProperty()->DeepCopy(body->second.edgeActor->GetProperty());
            own.standInLines[0].actor->GetProperty()->SetLighting(false);
        }
        own.renderer->AddActor(own.standInFaces);

        own.SetStandInLines(own.standInLines[0], standIn->edges, {});
        for (const bool strong : {false, true}) {
            std::vector<std::vector<std::uint32_t>> paths;
            std::vector<std::array<std::uint8_t, 3>> colors;
            for (const auto& mark : standIn->marks) {
                if (mark.strong == strong) {
                    paths.push_back({mark.from, mark.to});
                    colors.push_back(mark.color);
                }
            }
            own.SetStandInLines(own.standInLines[strong ? 2 : 1], paths, colors);
        }
    } else {
        for (auto& line : own.standInLines) {
            line.actor->VisibilityOff();
        }
    }
    own.layersChanged = true;
    own.DrawSketches();
    SetAnnotations(std::vector<drawing::ModelAnnotation>(own.annotated));
    SetHover({});
    for (auto& [id, entry] : own.bodies) {
        own.ApplyDisplayMode(id, entry);
    }
    own.UpdateHighlightForSelection();
}

void ModelScene::MoveStandIn(
    const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals) {
    auto& standIn = impl_->standIn;
    if (!standIn || points.size() != standIn->points.size() || normals.size() != points.size()) {
        return;
    }
    standIn->points = points;
    standIn->normals = normals;
    impl_->PlaceStandIn();
}

bool ModelScene::HasStandIn() const noexcept {
    return impl_->standIn.has_value();
}

bool ModelScene::HasPainting() const noexcept {
    return impl_->painting != nullptr;
}

CameraState ModelScene::Camera() const {
    CameraState state;
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return state;
    }
    cam->GetPosition(state.position.data());
    cam->GetFocalPoint(state.focalPoint.data());
    cam->GetViewUp(state.viewUp.data());
    state.parallelScale = cam->GetParallelScale();
    state.viewAngle = cam->GetViewAngle();
    state.parallelProjection = cam->GetParallelProjection() != 0;
    return state;
}

void ModelScene::SetCamera(const CameraState& state) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    ApplyCamera(*cam, state);
    impl_->renderer->ResetCameraClippingRange();
    if (impl_->bodies.empty()) {
        impl_->UpdateGrid();
    }
    // A camera set over an empty scene shows nothing yet, so the first bodies still get framed.
    impl_->hasCamera = impl_->hasCamera || !impl_->bodies.empty();
}

void ModelScene::SetStandardView(StandardView view) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    double pos[3] = {1.0, -1.0, 0.8};
    double up[3] = {0.0, 0.0, 1.0};
    switch (view) {
    case StandardView::Front:
        pos[0] = 0.0; pos[1] = -1.0; pos[2] = 0.0;
        break;
    case StandardView::Back:
        pos[0] = 0.0; pos[1] = 1.0; pos[2] = 0.0;
        break;
    case StandardView::Right:
        pos[0] = 1.0; pos[1] = 0.0; pos[2] = 0.0;
        break;
    case StandardView::Left:
        pos[0] = -1.0; pos[1] = 0.0; pos[2] = 0.0;
        break;
    case StandardView::Top:
        pos[0] = 0.0; pos[1] = 0.0; pos[2] = 1.0;
        up[0] = 0.0; up[1] = 1.0; up[2] = 0.0;
        break;
    case StandardView::Bottom:
        pos[0] = 0.0; pos[1] = 0.0; pos[2] = -1.0;
        up[0] = 0.0; up[1] = 1.0; up[2] = 0.0;
        break;
    case StandardView::Isometric:
        pos[0] = 1.0; pos[1] = -1.0; pos[2] = 0.8;
        break;
    }
    cam->SetFocalPoint(0.0, 0.0, 0.0);
    cam->SetPosition(pos);
    cam->SetViewUp(up);
    impl_->FitCamera();
    impl_->hasCamera = true;
}

void ModelScene::FitAll() {
    impl_->FitCamera();
    impl_->hasCamera = true;
}

std::optional<kernel::BoundingBox> ModelScene::VisibleBox() const {
    std::array<double, 6> box{};
    impl_->datums->SetCounted(false); // The planes and axes of the origin are not part of the model.
    impl_->renderer->ComputeVisiblePropBounds(box.data());
    impl_->datums->SetCounted(true);
    if (box[0] > box[1]) {
        return std::nullopt;
    }
    return kernel::BoundingBox{{box[0], box[2], box[4]}, {box[1], box[3], box[5]}};
}

void ModelScene::OrbitBy(double azimuthDegrees, double elevationDegrees) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Azimuth(azimuthDegrees);
    cam->Elevation(elevationDegrees);
    cam->OrthogonalizeViewUp();
    impl_->renderer->ResetCameraClippingRange();
}

void ModelScene::OrbitUpright(double azimuthDegrees, double elevationDegrees) {
    SetCamera(UprightCamera(Camera(), azimuthDegrees, elevationDegrees));
}

void ModelScene::PanByPixels(double right, double up) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    const int height = impl_->renderer->GetSize()[1];
    if (!cam || height <= 0) {
        return;
    }
    const double visibleHeight = cam->GetParallelProjection()
                                     ? 2.0 * cam->GetParallelScale()
                                     : 2.0 * cam->GetDistance() *
                                           std::tan(vtkMath::RadiansFromDegrees(cam->GetViewAngle()) / 2.0);
    const double perPixel = visibleHeight / height;
    double xAxis[3]{};
    double yAxis[3]{};
    vtkMath::Cross(cam->GetDirectionOfProjection(), cam->GetViewUp(), xAxis);
    vtkMath::Normalize(xAxis);
    vtkMath::Cross(xAxis, cam->GetDirectionOfProjection(), yAxis);

    double focal[3]{};
    double position[3]{};
    cam->GetFocalPoint(focal);
    cam->GetPosition(position);
    for (int i = 0; i < 3; ++i) {
        const double shift = -(right * xAxis[i] + up * yAxis[i]) * perPixel;
        focal[i] += shift;
        position[i] += shift;
    }
    cam->SetFocalPoint(focal);
    cam->SetPosition(position);
    impl_->renderer->ResetCameraClippingRange();
}

void ModelScene::ZoomAt(double x, double y, double factor) {
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam || factor <= 0.01) {
        return;
    }
    if (cam->GetParallelProjection()) {
        cam->SetParallelScale(cam->GetParallelScale() / factor);
    } else {
        cam->Dolly(factor);
    }
    // Zooming moved the point away from the center of the view. Move it back.
    const int* size = impl_->renderer->GetSize();
    PanByPixels((x - size[0] / 2.0) * (1.0 - factor), (y - size[1] / 2.0) * (1.0 - factor));
}

void ModelScene::ZoomToWindow(double x0, double y0, double x1, double y1) {
    const double width = std::abs(x1 - x0);
    const double height = std::abs(y1 - y0);
    const int* size = impl_->renderer->GetSize();
    if (width < 1.0 || height < 1.0) {
        return;
    }
    PanByPixels(0.5 * (size[0] - x0 - x1), 0.5 * (size[1] - y0 - y1));
    ZoomAt(0.5 * size[0], 0.5 * size[1], std::min(size[0] / width, size[1] / height));
}

CameraState ModelScene::FittedCamera(const CameraState& state) const {
    vtkCamera* own = impl_->renderer->GetActiveCamera();
    if (!own) {
        return state;
    }
    const CameraState before = Camera();
    ApplyCamera(*own, state);
    impl_->FitCamera();
    const CameraState fitted = Camera();
    ApplyCamera(*own, before);
    impl_->renderer->ResetCameraClippingRange();
    return fitted;
}

bool ModelScene::HasCamera() const noexcept {
    return impl_->hasCamera;
}

vtkActor* ModelScene::BodyActor(const std::string& bodyId) const {
    const auto it = impl_->bodies.find(bodyId);
    return it == impl_->bodies.end() ? nullptr : it->second.shadedActor.Get();
}

} // namespace spark3d::viewport
