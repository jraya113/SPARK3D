#include "scene_state.hpp"

#include "view_styles.hpp"

#include <vtkCamera.h>
#include <vtkMatrix4x4.h>
#include <vtkRenderWindow.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace spark3d::viewport {

bool SceneState::IsHidden(const std::string& bodyId) const {
    return hasStandIn || hidden.contains(bodyId);
}

const gp_Trsf* SceneState::ShiftOf(const std::string& bodyId) const {
    const auto moved = shifted.find(bodyId);
    return moved == shifted.end() ? nullptr : &moved->second;
}

std::optional<Point> SceneState::CornerPoint(const SelectionInfo& item) const {
    const auto it = bodies.find(item.bodyId);
    if (item.kind != SelectionKind::Vertex || it == bodies.end() || item.occtIndex < 0 ||
        static_cast<std::size_t>(item.occtIndex) >= it->second.corners.size()) {
        return std::nullopt;
    }
    return Moved(it->second.corners[static_cast<std::size_t>(item.occtIndex)], ShiftOf(item.bodyId));
}

const SketchGeometry* SceneState::DrawnSketch(const std::string& id) const {
    if (hasStandIn || id == openSketch || !kinds.sketches) {
        return nullptr;
    }
    const auto it = std::find_if(sketches.begin(), sketches.end(), [&id](const auto& sketch) { return sketch.id == id; });
    return it == sketches.end() ? nullptr : &*it;
}

TopoDS_Shape SceneState::ShapeOf(const SelectionInfo& item) const {
    if (item.kind == SelectionKind::Area) {
        const TopoDS_Face* face = areas->FaceOf(item);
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

std::vector<std::string> SceneState::ShownBodies() const {
    std::vector<std::string> ids;
    for (const auto& [bodyId, entry] : bodies) {
        if (!IsHidden(bodyId)) {
            ids.push_back(bodyId);
        }
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

bool SceneState::SeesThrough() const {
    const StyleParts parts = PartsOf(displayMode);
    return parts.faces == FaceLook::None && parts.hidden != HiddenLines::None;
}

select::View SceneState::CurrentView() const {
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
    section.CutOut(view);
    return view;
}

gp_Pnt SceneState::WorldAt(double x, double y, double z) const {
    renderer->SetDisplayPoint(x, y, z);
    renderer->DisplayToWorld();
    std::array<double, 4> at{};
    renderer->GetWorldPoint(at.data());
    return gp_Pnt(at[0] / at[3], at[1] / at[3], at[2] / at[3]);
}

} // namespace spark3d::viewport
