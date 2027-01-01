#include "scene_picker.hpp"

#include "spark3d/viewport/model_scene.hpp"

#include <BRepClass3d_SolidClassifier.hxx>
#include <IVtk_Types.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <NCollection_List.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Dir.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <vtkCamera.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace spark3d::viewport {

namespace {

int ResolveSubShapeIndex(const BodyRenderEntry& entry, IVtk_IdType subId, bool isFace) {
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

std::string FindStableSubId(const BodyRenderEntry& entry, int occtIdx, bool isFace) {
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

} // namespace

const PickShapes& ShapesOf(BodyRenderEntry& entry) {
    if (!entry.shapes) {
        entry.shapes = MakePickShapes(entry.faceMap, entry.edgeMap);
    }
    return *entry.shapes;
}

ScenePicker::ScenePicker(SceneState& scene) : scene_(scene), picker_(vtkSmartPointer<IVtkTools_ShapePicker>::New()) {
    picker_->SetRenderer(scene.renderer);
    picker_->SetPixelTolerance(4);
}

void ScenePicker::SetRadius(double pixels) {
    scene_.pickRadius = pixels;
    picker_->SetPixelTolerance(static_cast<int>(std::lround(2.0 * pixels))); // The size of a square
}

void ScenePicker::Forget(const BodyRenderEntry& entry) {
    picker_->RemoveSelectableActor(entry.shadedActor);
}

void ScenePicker::MakePickable(const BodyRenderEntry& entry) {
    picker_->SetSelectionMode(entry.shadedActor, SM_Face, true);
    picker_->SetSelectionMode(entry.shadedActor, SM_Edge, true);
}

SelectionInfo ScenePicker::Pick(double x, double y, SelectionFilter filter) {
    if (filter == SelectionFilter::Areas || filter == SelectionFilter::AreasAndFaces) {
        const auto [area, away] = scene_.areas->Pick(x, y);
        if (area.kind != SelectionKind::None || filter == SelectionFilter::Areas) {
            return area;
        }
        filter = SelectionFilter::Faces;
    }
    picker_->SetRenderer(scene_.renderer);
    const bool everything = filter == SelectionFilter::Everything;
    if (filter == SelectionFilter::Sketches) {
        return PickSketch(x, y);
    }
    // The smaller target wins: a corner over the edges that end in it.
    if (everything || filter == SelectionFilter::Vertices) {
        const SelectionInfo corner = PickCorner(x, y);
        if (corner.kind != SelectionKind::None || !everything) {
            return corner;
        }
    }
    // An edge wins over the faces beside it, because it is the smaller target.
    if (!scene_.bodies.empty() && (everything || filter == SelectionFilter::FacesAndEdges || filter == SelectionFilter::Edges)) {
        const SelectionInfo edge = PickKind(x, y, false);
        const bool seen = edge.kind != SelectionKind::None && !IsCovered(edge, x, y);
        if (seen || filter == SelectionFilter::Edges) {
            return seen ? edge : SelectionInfo{};
        }
    }
    if (everything) {
        if (const SelectionInfo sketch = PickSketch(x, y); sketch.kind != SelectionKind::None) {
            return sketch;
        }
    }
    if (scene_.bodies.empty()) {
        return {};
    }
    SelectionInfo face = PickFace(x, y).item;
    if (filter == SelectionFilter::Bodies && face.kind != SelectionKind::None) {
        return {SelectionKind::Body, face.bodyId, {}, -1, face.bodyId};
    }
    return face;
}

bool ScenePicker::IsBehindFace(double x, double y, double depth, const SelectionInfo* corner) {
    if (scene_.SeesThrough()) {
        return false;
    }
    const RayHit hit = PickFace(x, y);
    if (!hit.any) {
        return false;
    }
    if (corner && hit.item.kind == SelectionKind::Face && hit.item.bodyId == corner->bodyId) {
        const TopoDS_Shape own = scene_.ShapeOf(*corner);
        for (TopExp_Explorer it(scene_.ShapeOf(hit.item), TopAbs_VERTEX); it.More(); it.Next()) {
            if (it.Current().IsSame(own)) {
                return false;
            }
        }
    }
    constexpr double kSlack = 0.002; // As for edges
    return depth - hit.depth > kSlack * std::abs(hit.depth);
}

SelectionInfo ScenePicker::PickCorner(double x, double y) {
    struct Candidate {
        SelectionInfo item;
        double beside = 0.0;
        select::Seen seen;
    };
    const select::View view = scene_.CurrentView();
    std::vector<Candidate> candidates;
    for (const std::string& bodyId : scene_.ShownBodies()) {
        const BodyRenderEntry& entry = scene_.bodies.at(bodyId);
        const gp_Trsf* move = scene_.ShiftOf(bodyId);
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

SelectionInfo ScenePicker::PickSketch(double x, double y) {
    select::View view = scene_.CurrentView();
    view.cutCount = 0;
    std::vector<std::pair<select::Beside, std::string>> candidates;
    for (const auto& sketch : scene_.sketches) {
        const auto beside = scene_.DrawnSketch(sketch.id) ? fitter_.BesideSketch(sketch, view, x, y) : std::nullopt;
        if (beside && beside->distance <= SketchReach()) {
            candidates.emplace_back(*beside, sketch.id);
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first.distance < b.first.distance; });
    for (const auto& [beside, id] : candidates) {
        if (scene_.bodies.empty() || !IsBehindFace(x, y, beside.depth, nullptr)) {
            return SketchItem(id);
        }
    }
    return {};
}

ScenePicker::RayHit ScenePicker::CastRay(const gp_Lin& ray, double from, double to, bool isCut, bool onlyMeshes) const {
    RayHit best;
    double nearest = to;
    const auto place = [&ray](double distance) { return ray.Location().Translated(gp_Vec(ray.Direction()) * distance); };
    for (const auto& [bodyId, entry] : scene_.bodies) {
        if (scene_.IsHidden(bodyId)) {
            continue;
        }
        // A body that is drawn elsewhere meets the line where its own place would meet it moved back.
        gp_Trsf back;
        if (const auto moved = scene_.shifted.find(bodyId); moved != scene_.shifted.end()) {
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

ScenePicker::RayHit ScenePicker::CastRay(double x, double y, bool onlyMeshes) const {
    const auto toWorld = [&](double z) {
        scene_.renderer->SetDisplayPoint(x, y, z);
        scene_.renderer->DisplayToWorld();
        std::array<double, 4> at{};
        scene_.renderer->GetWorldPoint(at.data());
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
    for (const auto& [from, to] : scene_.section.KeptParts(nearPoint, farPoint)) {
        best = CastRay(ray, from, to, from > 0.0, onlyMeshes);
        if (best.any) {
            break;
        }
    }
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    scene_.renderer->GetActiveCamera()->GetPosition(eye.data());
    scene_.renderer->GetActiveCamera()->GetDirectionOfProjection(forward.data());
    const gp_Pnt& hit = best.point;
    best.depth = (hit.X() - eye[0]) * forward[0] + (hit.Y() - eye[1]) * forward[1] + (hit.Z() - eye[2]) * forward[2];
    return best;
}

SelectionInfo ScenePicker::ItemOf(const std::string& bodyId, const BodyRenderEntry& entry, int index, bool isFace) const {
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

bool ScenePicker::NeedsRay() const {
    return scene_.section.IsOn() || !scene_.shifted.empty();
}

SelectionInfo ScenePicker::PickKind(double x, double y, bool isFace) {
    for (const auto& [bodyId, entry] : scene_.bodies) {
        const bool shown = !scene_.IsHidden(bodyId) && !scene_.shifted.contains(bodyId);
        picker_->SetSelectionMode(entry.shadedActor, SM_Face, shown && isFace);
        picker_->SetSelectionMode(entry.shadedActor, SM_Edge, shown && !isFace);
    }
    picker_->Pick(x, y, 0.0, scene_.renderer);
    if (scene_.section.IsOn()) {
        std::array<double, 3> at{};
        picker_->GetPickPosition(at.data());
        if (scene_.section.IsCutAway(at)) {
            return {};
        }
    }
    const NCollection_List<IVtk_IdType> shapes = picker_->GetPickedShapesIds();
    if (shapes.IsEmpty()) {
        return {};
    }
    const NCollection_List<IVtk_IdType> subIds = picker_->GetPickedSubShapesIds(shapes.First());
    if (subIds.IsEmpty()) {
        return {};
    }
    for (const auto& [bodyId, entry] : scene_.bodies) {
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

double ScenePicker::PickedDepth() const {
    std::array<double, 3> at{};
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    picker_->GetPickPosition(at.data());
    scene_.renderer->GetActiveCamera()->GetPosition(eye.data());
    scene_.renderer->GetActiveCamera()->GetDirectionOfProjection(forward.data());
    return (at[0] - eye[0]) * forward[0] + (at[1] - eye[1]) * forward[1] + (at[2] - eye[2]) * forward[2];
}

ScenePicker::RayHit ScenePicker::PickFace(double x, double y) {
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

std::optional<std::pair<select::ScreenPoint, double>> ScenePicker::NearestOnEdge(const SelectionInfo& edge, double x, double y) {
    const auto body = scene_.bodies.find(edge.bodyId);
    if (body == scene_.bodies.end()) {
        return std::nullopt;
    }
    const PickShapes& shapes = ShapesOf(body->second);
    const auto index = static_cast<std::size_t>(edge.occtIndex);
    if (edge.occtIndex < 0 || index >= shapes.edges.size()) {
        return std::nullopt;
    }
    const select::View view = scene_.CurrentView();
    const gp_Trsf* move = scene_.ShiftOf(edge.bodyId);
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

bool ScenePicker::IsCovered(const SelectionInfo& edge, double x, double y) {
    if (scene_.SeesThrough()) {
        return false;
    }
    const auto nearest = NearestOnEdge(edge, x, y);
    const double edgeDepth = nearest ? nearest->second : PickedDepth();
    const RayHit hit = nearest ? PickFace(nearest->first.x, nearest->first.y) : PickFace(x, y);
    if (!hit.any) {
        return false;
    }
    double slack = 0.002; // Of the distance to the eye: rounding, and faces seen at an angle
    const TopoDS_Shape faceShape = scene_.ShapeOf(hit.item);
    const TopoDS_Shape edgeShape = scene_.ShapeOf(edge);
    for (TopExp_Explorer it(faceShape, TopAbs_EDGE); it.More(); it.Next()) {
        if (it.Current().IsSame(edgeShape)) {
            slack = 0.01; // The border of this face, but a round one may hide its own far side.
            break;
        }
    }
    return edgeDepth - hit.depth > slack * std::abs(hit.depth);
}

} // namespace spark3d::viewport
