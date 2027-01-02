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

/// Finds what lies at a place of the picture
class PlaceSearch {
public:
    PlaceSearch(ScenePicker& picker, double x, double y, SelectionFilter wanted) : picker_(picker), x_(x), y_(y), wanted_(wanted) {}

    std::vector<SelectionInfo> Run();

private:
    Point Place(double distance);
    bool IsKept(double distance);
    void FindInBodies();
    void FindRest();
    /// A face that is seen at an angle meets the line of sight a little nearer than its own edge beside that line. The edge still belongs in front of it, and so does a corner of an edge.
    bool IsPartOf(const select::Found& part, const select::Found& whole);

    ScenePicker& picker_;
    double x_;
    double y_;
    SelectionFilter wanted_;
    Wanted want_;
    select::View view_;
    select::View uncut_;
    double reach_ = 0.0;
    gp_Lin ray_;
    std::vector<select::Found> found_;
};

std::vector<SelectionInfo> PlaceSearch::Run() {
    want_ = WantedBy(wanted_, true);
    picker_.scene_.renderer->ResetCameraClippingRange();
    view_ = picker_.scene_.CurrentView();
    uncut_ = view_;
    uncut_.cutCount = 0;
    const gp_Pnt nearPoint = picker_.scene_.WorldAt(x_, y_, 0.0);
    const gp_Pnt farPoint = picker_.scene_.WorldAt(x_, y_, 1.0);
    reach_ = nearPoint.Distance(farPoint);
    if (reach_ <= 0.0) {
        return {};
    }
    ray_ = gp_Lin(nearPoint, gp_Dir(gp_Vec(nearPoint, farPoint)));
    FindInBodies();
    FindRest();
    select::SortByDepth(found_);
    std::vector<SelectionInfo> result;
    for (auto& one : found_) {
        result.push_back(std::move(one.item));
    }
    return result;
}

Point PlaceSearch::Place(double distance) {
    return ToPoint(ray_.Location().Translated(gp_Vec(ray_.Direction()) * distance));
}

bool PlaceSearch::IsKept(double distance) {
    return !picker_.scene_.section.IsCutAway(Place(distance));
}

void PlaceSearch::FindInBodies() {
    for (const std::string& bodyId : picker_.scene_.ShownBodies()) {
        BodyRenderEntry& entry = picker_.scene_.bodies.at(bodyId);
        const gp_Trsf* move = picker_.scene_.ShiftOf(bodyId);
        for (std::size_t i = 0; want_.corners && i < entry.corners.size(); ++i) {
            const select::Seen seen = view_.See(Moved(entry.corners[i], move));
            if (!view_.Shows(seen)) {
                continue;
            }
            const select::ScreenPoint at = view_.OnScreen(seen);
            if (std::hypot(at.x - x_, at.y - y_) <= picker_.CornerReach()) {
                found_.push_back({VertexItem(bodyId, static_cast<int>(i)), seen.depth, 0});
            }
        }
        if (!want_.faces && !want_.edges && !want_.bodies) {
            continue;
        }
        const PickShapes& shapes = ShapesOf(entry);
        for (std::size_t i = 0; want_.edges && i < shapes.edges.size(); ++i) {
            const auto beside = picker_.fitter_.BesidePart(shapes.edges[i], move, view_, x_, y_);
            if (beside && beside->distance <= picker_.LineReach()) {
                found_.push_back({picker_.ItemOf(bodyId, entry, static_cast<int>(i), false), beside->depth, 1});
            }
        }
        if (!want_.faces && !want_.bodies) {
            continue;
        }
        // A body that is drawn elsewhere meets the line where its own place would meet it moved back.
        const gp_Lin own = move ? ray_.Transformed(move->Inverted()) : ray_;
        double nearest = -1.0;
        for (std::size_t i = 0; i < shapes.faces.size(); ++i) {
            const double distance = NearestHit(shapes.faces[i], own, reach_, [this](double distance) { return IsKept(distance); });
            if (distance < 0.0) {
                continue;
            }
            nearest = nearest < 0.0 ? distance : std::min(nearest, distance);
            if (want_.faces) {
                found_.push_back({picker_.ItemOf(bodyId, entry, static_cast<int>(i), true), view_.See(Place(distance)).depth, 3});
            }
        }
        if (want_.bodies && nearest >= 0.0) {
            found_.push_back({BodyItem(bodyId), view_.See(Place(nearest)).depth, 3});
        }
    }
}

void PlaceSearch::FindRest() {
    for (std::size_t i = 0; want_.chosenAreas && i < picker_.scene_.areas->Areas().size(); ++i) {
        if (picker_.scene_.areas->Faces()[i].IsNull()) {
            continue;
        }
        const double distance = NearestHit(PartOfFace(picker_.scene_.areas->Faces()[i]), ray_, reach_, [](double) { return true; });
        if (distance >= 0.0) {
            found_.push_back({AreaItem(picker_.scene_.areas->Areas()[i].sketchId, picker_.scene_.areas->Areas()[i].index),
                              view_.See(Place(distance)).depth, 3});
        }
    }
    for (const auto& sketch : picker_.scene_.sketches) {
        const auto beside = want_.sketches && picker_.scene_.DrawnSketch(sketch.id)
                                ? picker_.fitter_.BesideSketch(sketch, uncut_, x_, y_)
                                : std::nullopt;
        if (beside && beside->distance <= picker_.SketchReach()) {
            found_.push_back({SketchItem(sketch.id), beside->depth, 2});
        }
    }
    constexpr double kBeside = 0.05; // Of the distance to the eye
    for (const int size : {1, 0}) {
        for (auto& part : found_) {
            if (part.size != size) {
                continue;
            }
            double depth = part.depth;
            for (const auto& whole : found_) {
                const bool larger = whole.item.kind == SelectionKind::Face || (size == 0 && whole.item.kind == SelectionKind::Edge);
                if (larger && whole.depth < depth && part.depth - whole.depth <= kBeside * std::abs(whole.depth) && IsPartOf(part, whole)) {
                    depth = whole.depth;
                }
            }
            part.depth = depth;
        }
    }
}

bool PlaceSearch::IsPartOf(const select::Found& part, const select::Found& whole) {
    if (part.item.bodyId != whole.item.bodyId) {
        return false;
    }
    const TopoDS_Shape large = picker_.scene_.ShapeOf(whole.item);
    const TopoDS_Shape small = picker_.scene_.ShapeOf(part.item);
    for (TopExp_Explorer it(large, small.IsNull() ? TopAbs_SHAPE : small.ShapeType()); !small.IsNull() && it.More(); it.Next()) {
        if (it.Current().IsSame(small)) {
            return true;
        }
    }
    return false;
}

std::vector<SelectionInfo> ScenePicker::Under(double x, double y, SelectionFilter wanted) {
    return PlaceSearch(*this, x, y, wanted).Run();
}

} // namespace spark3d::viewport
