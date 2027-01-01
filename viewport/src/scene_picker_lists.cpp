// Everything in a window or under a point of the screen.
#include "scene_picker.hpp"

#include "spark3d/viewport/model_scene.hpp"

#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Dir.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <vtkRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

namespace {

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
Wanted WantedBy(SelectionFilter wanted, bool underPoint) {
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

SelectionInfo BodyItem(const std::string& bodyId) {
    return {SelectionKind::Body, bodyId, {}, -1, bodyId};
}

} // namespace

std::vector<SelectionInfo> ScenePicker::InWindow(const select::Window& window, bool touching, SelectionFilter wanted) {
    using select::Fit;
    const Wanted want = WantedBy(wanted, false);
    scene_.renderer->ResetCameraClippingRange(); // As before every picture, or the near plane may be an old one.
    const select::View view = scene_.CurrentView();
    select::View uncut = view; // A section cuts only scene_.bodies.
    uncut.cutCount = 0;
    std::vector<SelectionInfo> result;
    for (const std::string& bodyId : scene_.ShownBodies()) {
        BodyRenderEntry& entry = scene_.bodies.at(bodyId);
        const gp_Trsf* move = scene_.ShiftOf(bodyId);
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
        // Most scene_.bodies are completely inside or outside, and then their parts are too.
        const auto whole = FitOfBox(shapes.box, move, view, window);
        if (whole && *whole != Fit::In) {
            continue;
        }
        if (want.bodies) {
            const bool hasFaces = std::any_of(shapes.faces.begin(), shapes.faces.end(), [](const PickPart& part) { return !part.points.empty(); });
            if (whole || fitter_.FitOfParts(hasFaces ? shapes.faces : shapes.edges, move, view, window, touching) == Fit::In) {
                result.push_back(BodyItem(bodyId));
            }
            continue;
        }
        const auto collect = [&](const std::vector<PickPart>& parts, bool isFace) {
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (!parts[i].points.empty() && (whole || fitter_.FitOfPart(parts[i], move, view, window, touching) == Fit::In)) {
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
    for (std::size_t i = 0; want.chosenAreas && i < scene_.areas->Areas().size(); ++i) {
        if (scene_.areas->Faces()[i].IsNull()) {
            continue;
        }
        const PickPart part = PartOfFace(scene_.areas->Faces()[i]);
        if (!part.points.empty() && fitter_.FitOfPart(part, nullptr, uncut, window, touching) == Fit::In) {
            result.push_back(AreaItem(scene_.areas->Areas()[i].sketchId, scene_.areas->Areas()[i].index));
        }
    }
    for (const auto& sketch : scene_.sketches) {
        if (want.sketches && scene_.DrawnSketch(sketch.id) && fitter_.FitOfParts(LinesOf(sketch), nullptr, uncut, window, touching) == Fit::In) {
            result.push_back(SketchItem(sketch.id));
        }
    }
    return result;
}

std::vector<SelectionInfo> ScenePicker::Under(double x, double y, SelectionFilter wanted) {
    const Wanted want = WantedBy(wanted, true);
    scene_.renderer->ResetCameraClippingRange();
    const select::View view = scene_.CurrentView();
    select::View uncut = view;
    uncut.cutCount = 0;
    const gp_Pnt nearPoint = scene_.WorldAt(x, y, 0.0);
    const gp_Pnt farPoint = scene_.WorldAt(x, y, 1.0);
    const double reach = nearPoint.Distance(farPoint);
    if (reach <= 0.0) {
        return {};
    }
    const gp_Lin ray(nearPoint, gp_Dir(gp_Vec(nearPoint, farPoint)));
    const auto place = [&ray](double distance) { return ToPoint(ray.Location().Translated(gp_Vec(ray.Direction()) * distance)); };
    const auto isKept = [&](double distance) { return !scene_.section.IsCutAway(place(distance)); };
    std::vector<select::Found> found;
    for (const std::string& bodyId : scene_.ShownBodies()) {
        BodyRenderEntry& entry = scene_.bodies.at(bodyId);
        const gp_Trsf* move = scene_.ShiftOf(bodyId);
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
            const auto beside = fitter_.BesidePart(shapes.edges[i], move, view, x, y);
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
    for (std::size_t i = 0; want.chosenAreas && i < scene_.areas->Areas().size(); ++i) {
        if (scene_.areas->Faces()[i].IsNull()) {
            continue;
        }
        const double distance = NearestHit(PartOfFace(scene_.areas->Faces()[i]), ray, reach, [](double) { return true; });
        if (distance >= 0.0) {
            found.push_back({AreaItem(scene_.areas->Areas()[i].sketchId, scene_.areas->Areas()[i].index), view.See(place(distance)).depth, 3});
        }
    }
    for (const auto& sketch : scene_.sketches) {
        const auto beside = want.sketches && scene_.DrawnSketch(sketch.id) ? fitter_.BesideSketch(sketch, uncut, x, y) : std::nullopt;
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
        const TopoDS_Shape large = scene_.ShapeOf(whole.item);
        const TopoDS_Shape small = scene_.ShapeOf(part.item);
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

} // namespace spark3d::viewport
