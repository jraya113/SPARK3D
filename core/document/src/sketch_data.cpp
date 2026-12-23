#include "spark3d/document/sketch_data.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

namespace spark3d::document {

namespace {

template <typename Items>
auto Find(const Items& items, int id) -> decltype(items.data()) {
    const auto it = std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

struct Needs {
    std::size_t points;
    std::size_t curves;
};

bool HasRightInputs(const SketchConstraint& c) {
    const auto is = [&](Needs needs) {
        return c.points.size() == needs.points && c.curves.size() == needs.curves;
    };
    switch (c.kind) {
    case SketchConstraintKind::Coincident:
    case SketchConstraintKind::Distance:
    case SketchConstraintKind::HorizontalDistance:
    case SketchConstraintKind::VerticalDistance:
        return is({2, 0});
    case SketchConstraintKind::PointOnCurve:
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::LineDiameter:
    case SketchConstraintKind::Midpoint:
        return is({1, 1});
    case SketchConstraintKind::Horizontal:
    case SketchConstraintKind::Vertical:
        return is({0, 1}) || is({2, 0});
    case SketchConstraintKind::Parallel:
    case SketchConstraintKind::Perpendicular:
    case SketchConstraintKind::Tangent:
    case SketchConstraintKind::Concentric:
    case SketchConstraintKind::Equal:
    case SketchConstraintKind::Angle:
        return is({0, 2});
    case SketchConstraintKind::Symmetric:
        return is({2, 1});
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::Radius:
        return is({0, 1});
    case SketchConstraintKind::Fixed:
        return is({1, 0}) || is({0, 1});
    }
    return false;
}

} // namespace

bool IsDimension(SketchConstraintKind kind) {
    switch (kind) {
    case SketchConstraintKind::Distance:
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::Angle:
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::LineDiameter:
    case SketchConstraintKind::HorizontalDistance:
    case SketchConstraintKind::VerticalDistance: return true;
    default: return false;
    }
}

const SketchPoint* FindPoint(const SketchData& sketch, int id) {
    return Find(sketch.points, id);
}

const SketchCurve* FindCurve(const SketchData& sketch, int id) {
    return Find(sketch.curves, id);
}

kernel::ProfileCurve GeometryOf(const SketchData& sketch, const SketchCurve& curve) {
    kernel::ProfileCurve out;
    out.kind = curve.kind;
    out.radius = curve.radius;
    for (const int id : curve.points) {
        if (const auto* point = FindPoint(sketch, id)) {
            out.points.push_back(point->at);
        }
    }
    return out;
}

void SetCurvePlaces(SketchData& sketch, int curve, const std::vector<kernel::Vec2>& places) {
    const auto found = std::find_if(sketch.curves.begin(), sketch.curves.end(), [&](const auto& c) { return c.id == curve; });
    if (found == sketch.curves.end() || places.size() < 2 || found->points.size() < 2) {
        return;
    }
    auto& ids = found->points;
    while (ids.size() > places.size()) {
        const int gone = ids[ids.size() - 2];
        ids.erase(ids.end() - 2);
        std::erase_if(sketch.points, [&](const auto& p) { return p.id == gone; });
    }
    while (ids.size() < places.size()) {
        sketch.points.push_back({sketch.nextId, {}, found->fixed});
        ids.insert(ids.end() - 1, sketch.nextId++);
    }
    for (std::size_t i = 0; i < places.size(); ++i) {
        std::find_if(sketch.points.begin(), sketch.points.end(), [&](const auto& p) { return p.id == ids[i]; })->at = places[i];
    }
}

std::vector<int> HiddenPointsOf(const SketchData& sketch) {
    std::vector<int> out;
    for (const auto& curve : sketch.curves) {
        if (!curve.equation.Empty() && curve.points.size() > 2) {
            out.insert(out.end(), curve.points.begin() + 1, curve.points.end() - 1);
        }
    }
    return out;
}

std::vector<kernel::ProfileCurve> OutlinesOf(const SketchData& sketch, const SketchText& text) {
    std::vector<kernel::ProfileCurve> out = text.outlines;
    const auto* anchor = FindPoint(sketch, text.anchor);
    const kernel::Vec2 at = anchor ? anchor->at : kernel::Vec2{};
    const double angle = text.angleDegrees * std::numbers::pi / 180.0;
    for (auto& curve : out) {
        for (auto& p : curve.points) {
            p = {at.u + p.u * std::cos(angle) - p.v * std::sin(angle),
                 at.v + p.u * std::sin(angle) + p.v * std::cos(angle)};
        }
    }
    return out;
}

std::vector<kernel::ProfileCurve> ProfileOf(const SketchData& sketch) {
    std::vector<kernel::ProfileCurve> out;
    for (const auto& curve : sketch.curves) {
        if (!curve.construction) {
            out.push_back(GeometryOf(sketch, curve));
        }
    }
    for (const auto& text : sketch.texts) {
        const auto outlines = OutlinesOf(sketch, text);
        out.insert(out.end(), outlines.begin(), outlines.end());
    }
    return out;
}

kernel::Result<std::vector<SketchArea>> AreasOf(const SketchData& sketch, const kernel::Plane3& plane) {
    using Out = kernel::Result<std::vector<SketchArea>>;
    std::vector<int> ids; // Of the curves in ProfileOf
    for (const auto& curve : sketch.curves) {
        if (!curve.construction) {
            ids.push_back(curve.id);
        }
    }
    for (const auto& text : sketch.texts) {
        ids.insert(ids.end(), text.outlines.size(), text.id);
    }
    const auto found = kernel::FindProfileAreas(ProfileOf(sketch), plane);
    if (!found) {
        return Out::Failure(found.error);
    }
    std::vector<SketchArea> out;
    for (const auto& area : found.value) {
        SketchArea next{{area.inside, {}}, area.face, area.size, area.filled};
        auto& border = next.ref.border;
        for (const auto& side : area.border) {
            const int id = ids[static_cast<std::size_t>(side.curve)];
            border.push_back(side.left ? id : -id);
        }
        std::sort(border.begin(), border.end());
        border.erase(std::unique(border.begin(), border.end()), border.end());
        out.push_back(std::move(next));
    }
    return Out::Success(std::move(out));
}

int FindArea(const std::vector<SketchArea>& areas, const kernel::Plane3& plane, const AreaRef& ref) {
    int best = -1;
    double nearest = 0.0;
    for (std::size_t i = 0; i < areas.size(); ++i) {
        const auto& other = areas[i].ref;
        const double away = std::hypot(other.inside.u - ref.inside.u, other.inside.v - ref.inside.v);
        if (other.border == ref.border && (best < 0 || away < nearest)) {
            best = static_cast<int>(i);
            nearest = away;
        }
    }
    for (std::size_t i = 0; best < 0 && i < areas.size(); ++i) {
        if (kernel::IsInArea(areas[i].face, plane, ref.inside)) {
            best = static_cast<int>(i);
        }
    }
    return best;
}

kernel::Result<kernel::Shape> ProfileFaces(const SketchData& sketch, const kernel::Plane3& plane,
                                           const std::vector<AreaRef>& chosen) {
    if (chosen.empty()) {
        return kernel::MakeProfileFaces(ProfileOf(sketch), plane);
    }
    const auto areas = AreasOf(sketch, plane);
    if (!areas) {
        return kernel::Result<kernel::Shape>::Failure(areas.error);
    }
    std::vector<kernel::Shape> faces;
    std::set<int> used;
    for (const auto& ref : chosen) {
        const int index = FindArea(areas.value, plane, ref);
        if (index < 0) {
            return kernel::Result<kernel::Shape>::Failure(
                "An area that was chosen is no longer in the sketch. Edit the feature and choose its areas again");
        }
        if (used.insert(index).second) {
            faces.push_back(areas.value[static_cast<std::size_t>(index)].face);
        }
    }
    return kernel::JoinAreas(faces);
}

bool IsClosedProfile(const SketchData& sketch) {
    std::map<std::pair<long long, long long>, int> ends;
    const auto add = [&](const kernel::Vec2& p) { ++ends[{std::llround(p.u * 1.0e4), std::llround(p.v * 1.0e4)}]; };
    const auto curves = ProfileOf(sketch);
    for (const auto& curve : curves) {
        switch (curve.kind) {
        case kernel::SketchCurveKind::Line:
        case kernel::SketchCurveKind::Spline:
        case kernel::SketchCurveKind::ControlSpline:
            add(curve.points.front());
            add(curve.points.back());
            break;
        case kernel::SketchCurveKind::Arc: // Center, start, end
            add(curve.points[1]);
            add(curve.points[2]);
            break;
        case kernel::SketchCurveKind::Circle:
        case kernel::SketchCurveKind::Ellipse: break;
        }
    }
    return !curves.empty() && std::all_of(ends.begin(), ends.end(), [](const auto& end) { return end.second % 2 == 0; });
}

std::vector<kernel::Vec2> LoosePointsOf(const SketchData& sketch) {
    std::set<int> used;
    for (const auto& curve : sketch.curves) {
        used.insert(curve.points.begin(), curve.points.end());
    }
    for (const auto& text : sketch.texts) {
        used.insert(text.anchor);
    }
    // The former corner of a fillet or chamfer lies on both of its lines. Only dimensions use it.
    std::set<int> onLine;
    for (const auto& c : sketch.constraints) {
        if (c.kind != SketchConstraintKind::PointOnCurve) {
            continue;
        }
        const auto* curve = FindCurve(sketch, c.curves[0]);
        const bool isEdge = curve && curve->kind == kernel::SketchCurveKind::Line && !curve->construction;
        if (isEdge && !onLine.insert(c.points[0]).second) {
            used.insert(c.points[0]);
        }
    }
    std::vector<kernel::Vec2> out;
    for (const auto& point : sketch.points) {
        if (!point.fixed && used.count(point.id) == 0) {
            out.push_back(point.at);
        }
    }
    return out;
}

std::string CheckSketch(const SketchData& sketch) {
    std::set<int> ids;
    const auto isNew = [&](int id) { return id > 0 && id < sketch.nextId && ids.insert(id).second; };
    for (const auto& point : sketch.points) {
        if (!isNew(point.id) || !std::isfinite(point.at.u) || !std::isfinite(point.at.v)) {
            return "The sketch has a damaged point";
        }
    }
    const auto pointsExist = [&](const std::vector<int>& points) {
        return std::all_of(points.begin(), points.end(), [&](int id) { return FindPoint(sketch, id) != nullptr; });
    };
    for (const auto& curve : sketch.curves) {
        const auto count = curve.points.size();
        bool complete = false;
        switch (curve.kind) {
        case kernel::SketchCurveKind::Line: complete = count == 2; break;
        case kernel::SketchCurveKind::Circle: complete = count == 1 && curve.radius > 0.0; break;
        case kernel::SketchCurveKind::Arc: complete = count == 3; break;
        case kernel::SketchCurveKind::ControlSpline:
        case kernel::SketchCurveKind::Spline: complete = count >= 2; break;
        case kernel::SketchCurveKind::Ellipse: complete = count == 2 && curve.radius > 0.0; break;
        }
        if (!isNew(curve.id) || !complete || !pointsExist(curve.points)) {
            return "The sketch has a damaged curve";
        }
    }
    for (const auto& text : sketch.texts) {
        const bool sound = std::all_of(text.outlines.begin(), text.outlines.end(), [](const auto& c) {
            const bool isLine = c.kind == kernel::SketchCurveKind::Line && c.points.size() == 2;
            const bool isSpline = c.kind == kernel::SketchCurveKind::Spline && c.points.size() >= 2;
            return isLine || isSpline;
        });
        if (!isNew(text.id) || !FindPoint(sketch, text.anchor) || !sound) {
            return "The sketch has a damaged text";
        }
    }
    for (const auto& image : sketch.images) {
        const auto* line = FindCurve(sketch, image.line);
        if (!isNew(image.id) || !line || line->kind != kernel::SketchCurveKind::Line || !image.data || !(image.aspect > 0.0) ||
            !std::isfinite(image.aspect)) {
            return "The sketch has a damaged picture";
        }
    }
    for (const auto& constraint : sketch.constraints) {
        if (!isNew(constraint.id) || !HasRightInputs(constraint) || !pointsExist(constraint.points) ||
            !std::all_of(constraint.curves.begin(), constraint.curves.end(),
                         [&](int id) { return FindCurve(sketch, id) != nullptr; })) {
            return "The sketch has a damaged constraint";
        }
    }
    return {};
}

} // namespace spark3d::document
