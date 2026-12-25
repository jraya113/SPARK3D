#include "spark3d/document/part_from_views.hpp"

#include "feature_operations.hpp"
#include "feature_support.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::Vec2;

constexpr double kTouch = 1.0e-3;  // Lines that are nearer than this belong together, in mm
constexpr double kAligned = 0.005; // How far views may be off, as a part of their size

bool Meet(const DrawnView& a, const DrawnView& b) {
    return a.min.u <= b.max.u + kTouch && b.min.u <= a.max.u + kTouch && a.min.v <= b.max.v + kTouch && b.min.v <= a.max.v + kTouch;
}

void Join(DrawnView& a, const DrawnView& b) {
    a.curves.insert(a.curves.end(), b.curves.begin(), b.curves.end());
    a.min = {std::min(a.min.u, b.min.u), std::min(a.min.v, b.min.v)};
    a.max = {std::max(a.max.u, b.max.u), std::max(a.max.v, b.max.v)};
}

bool Same(double a, double b, double size) {
    return std::abs(a - b) <= std::max(0.01, kAligned * size);
}

bool SameColumn(const DrawnView& a, const DrawnView& b) {
    return Same(a.min.u, b.min.u, a.Width()) && Same(a.max.u, b.max.u, a.Width());
}
bool SameRow(const DrawnView& a, const DrawnView& b) {
    return Same(a.min.v, b.min.v, a.Height()) && Same(a.max.v, b.max.v, a.Height());
}

/// Whether the second range covers at least half of the first one, and is not more than twice as long.
bool IsNearlyInLine(double min, double max, double otherMin, double otherMax) {
    const double common = std::min(max, otherMax) - std::max(min, otherMin);
    return common >= 0.5 * std::max(max - min, otherMax - otherMin);
}

/// The size of the part along X, Y and Z that a view shows from its left to its right, and upwards.
std::array<int, 2> AxesOf(DrawnSide side) {
    switch (side) {
    case DrawnSide::Top:
    case DrawnSide::Bottom: return {0, 1};
    case DrawnSide::Left:
    case DrawnSide::Right: return {1, 2};
    default: return {0, 2};
    }
}

/// The side of the part that the view shows, with the lower left corner of the view at the origin. The part
/// lies behind it, with its own lower left corner at the origin of the model.
Plane3 PlaneOf(DrawnSide side, const std::array<double, 3>& size) {
    switch (side) {
    case DrawnSide::Back: return {{size[0], size[1], 0}, {0, 1, 0}, {-1, 0, 0}};
    case DrawnSide::Top: return {{0, 0, size[2]}, {0, 0, 1}, {1, 0, 0}};
    case DrawnSide::Bottom: return {{0, size[1], 0}, {0, 0, -1}, {1, 0, 0}};
    case DrawnSide::Left: return {{0, size[1], 0}, {-1, 0, 0}, {0, -1, 0}};
    case DrawnSide::Right: return {{size[0], 0, 0}, {1, 0, 0}, {0, 1, 0}};
    default: return {{0, 0, 0}, {0, -1, 0}, {1, 0, 0}};
    }
}

const char* NameOf(DrawnSide side) {
    constexpr std::array kNames{"", "Front", "Back", "Top", "Bottom", "Left", "Right"};
    return kNames[static_cast<std::size_t>(side)];
}

std::string Millimeters(double value) {
    const long long hundredths = std::llround(value * 100.0);
    const auto rest = std::to_string(100 + hundredths % 100).substr(1);
    return std::to_string(hundredths / 100) + "." + rest + " mm";
}

/// The lines of one view with what holds them, moved to where the view belongs on `plane`, the plane of a
/// sketch there. `side` has its origin at the lower left corner of the view.
SketchData Taken(const SketchData& sketch, const DrawnView& view, const Plane3& side, const Plane3& plane) {
    const std::set<int> wanted(view.curves.begin(), view.curves.end());
    SketchData part;
    part.nextId = sketch.nextId;
    std::set<int> points;
    for (const auto& curve : sketch.curves) {
        if (wanted.contains(curve.id)) {
            part.curves.push_back(curve);
            points.insert(curve.points.begin(), curve.points.end());
        }
    }
    const Vec3 x = side.xDir;
    const Vec3 y = Cross(side.normal, side.xDir);
    const Vec3 up = Cross(plane.normal, plane.xDir);
    const auto moved = [&](const Vec2& p) {
        const Vec3 at = side.origin + x * (p.u - view.min.u) + y * (p.v - view.min.v) - plane.origin;
        return Vec2{Dot(at, plane.xDir), Dot(at, up)};
    };
    const bool isTurned = Dot(x, plane.xDir) < 0.0; // By half a turn, for the view from below
    for (auto point : sketch.points) {
        if (points.contains(point.id)) {
            point.at = moved(point.at);
            part.points.push_back(point);
        }
    }
    for (auto constraint : sketch.constraints) {
        const bool isWhole =
            std::all_of(constraint.points.begin(), constraint.points.end(), [&](int id) { return points.contains(id); }) &&
            std::all_of(constraint.curves.begin(), constraint.curves.end(), [&](int id) { return wanted.contains(id); }) &&
            !(isTurned && (constraint.kind == SketchConstraintKind::HorizontalDistance ||
                           constraint.kind == SketchConstraintKind::VerticalDistance)); // They know left and right.
        if (isWhole) {
            constraint.place = moved(constraint.place);
            part.constraints.push_back(std::move(constraint));
        }
    }
    return part;
}

/// The areas of a view that are material. Lines that divide a side only show its edges.
kernel::Result<std::vector<AreaRef>> MaterialOf(const SketchData& view, const Plane3& plane, InnerLoops inner) {
    using Out = kernel::Result<std::vector<AreaRef>>;
    const auto areas = AreasOf(view, plane);
    if (!areas) {
        return Out::Failure(areas.error);
    }
    std::vector<AreaRef> material;
    for (const auto& area : areas.value) {
        bool isHole = false;
        if (inner == InnerLoops::AllAreHoles) {
            isHole = !area.filled;
        } else if (inner == InnerLoops::CirclesAreHoles && area.ref.border.size() == 1 && areas.value.size() > 1) {
            const auto* curve = FindCurve(view, std::abs(area.ref.border.front()));
            isHole = curve && curve->kind == kernel::SketchCurveKind::Circle;
        }
        if (!isHole) {
            material.push_back(area.ref);
        }
    }
    return material.empty() ? Out::Failure("Nothing encloses an area") : Out::Success(std::move(material));
}

/// The lines that hang together or lie within each other, without those in `skipped`.
std::vector<DrawnView> GroupsOf(const SketchData& sketch, const std::set<int>& skipped) {
    std::vector<DrawnView> views;
    for (const auto& curve : sketch.curves) {
        if (curve.construction || skipped.contains(curve.id)) {
            continue;
        }
        const auto points = kernel::SampleCurve(GeometryOf(sketch, curve));
        if (points.empty()) {
            continue;
        }
        DrawnView one{{curve.id}, points.front(), points.front()};
        for (const auto& p : points) {
            Join(one, {{}, p, p});
        }
        // It can bring together what was apart before.
        for (bool joined = true; joined;) {
            joined = false;
            for (auto it = views.begin(); it != views.end(); ++it) {
                if (Meet(*it, one)) {
                    Join(one, *it);
                    views.erase(it);
                    joined = true;
                    break;
                }
            }
        }
        views.push_back(std::move(one));
    }
    return views;
}

/// How much of a line these stretches cover together. A title block often draws over the border.
double Covered(std::vector<std::pair<double, double>> stretches) {
    std::sort(stretches.begin(), stretches.end());
    double length = 0.0;
    double end = -1.0e300;
    for (const auto& [from, to] : stretches) {
        length += std::max(0.0, to - std::max(from, end));
        end = std::max(end, to);
    }
    return length;
}

} // namespace

bool HasSheetBorder(const SketchData& sketch) {
    const auto all = GroupsOf(sketch, {});
    if (all.empty()) {
        return false;
    }
    DrawnView sheet = all.front();
    for (const auto& group : all) {
        Join(sheet, group);
    }
    std::array<std::vector<std::pair<double, double>>, 4> stretches; // Of the lines on the left, right, lower and upper side
    std::set<int> border;
    for (const auto& curve : sketch.curves) {
        const auto points = curve.construction || curve.kind != kernel::SketchCurveKind::Line ? std::vector<Vec2>{} : kernel::SampleCurve(GeometryOf(sketch, curve));
        if (points.size() < 2) {
            continue;
        }
        const Vec2& a = points.front();
        const Vec2& b = points.back();
        const std::array<bool, 4> isOn{std::max(a.u, b.u) <= sheet.min.u + kTouch, std::min(a.u, b.u) >= sheet.max.u - kTouch,
                                       std::max(a.v, b.v) <= sheet.min.v + kTouch, std::min(a.v, b.v) >= sheet.max.v - kTouch};
        for (std::size_t side = 0; side < isOn.size(); ++side) {
            if (isOn[side]) {
                stretches[side].push_back(side < 2 ? std::minmax(a.v, b.v) : std::minmax(a.u, b.u));
                border.insert(curve.id);
            }
        }
    }
    for (std::size_t side = 0; side < stretches.size(); ++side) {
        const double whole = side < 2 ? sheet.Height() : sheet.Width();
        if (!Same(Covered(stretches[side]), whole, whole)) {
            return false;
        }
    }
    // Holes in a plate are no views.
    const auto inside = GroupsOf(sketch, border);
    return std::count_if(inside.begin(), inside.end(), [](const auto& group) { return group.curves.size() >= 4; }) >= 2;
}

std::vector<DrawnView> FindDrawnViews(const SketchData& sketch, bool firstAngle) {
    std::vector<DrawnView> views = GroupsOf(sketch, {});
    std::sort(views.begin(), views.end(), [](const auto& a, const auto& b) {
        return std::pair(a.min.u, a.min.v) < std::pair(b.min.u, b.min.v);
    });

    // The front view is the one that most others stand beside.
    const DrawnView* front = nullptr;
    int most = -1;
    for (const auto& view : views) {
        const auto beside = static_cast<int>(std::count_if(views.begin(), views.end(), [&](const auto& other) {
            return &other != &view && (SameColumn(view, other) || SameRow(view, other));
        }));
        // Of two that are equal, the usual places of a front view decide.
        const bool isBetter = beside > most || (beside == most && front && (firstAngle ? view.min.v > front->max.v : view.max.v < front->min.v));
        if (isBetter) {
            front = &view;
            most = beside;
        }
    }
    if (!front) {
        return views;
    }
    std::vector<DrawnView*> right;
    for (auto& view : views) {
        if (&view == front) {
            continue;
        }
        if (SameColumn(*front, view)) {
            view.side = (view.min.v > front->max.v) != firstAngle ? DrawnSide::Top : DrawnSide::Bottom;
        } else if (SameRow(*front, view)) {
            view.side = (view.min.u > front->max.u) != firstAngle ? DrawnSide::Right : DrawnSide::Left;
            if (view.min.u > front->max.u) {
                right.push_back(&view);
            }
        }
    }
    if (right.size() > 1) {
        right.back()->side = DrawnSide::Back; // The last one of the row
    }
    std::set<DrawnSide> seen{DrawnSide::None};
    for (auto& view : views) {
        view.side = &view == front ? DrawnSide::Front : view.side;
        if (view.side != DrawnSide::None && !seen.insert(view.side).second) {
            view.side = DrawnSide::None;
        }
    }
    for (auto& view : views) { // Those that should fit, but do not
        if (view.side != DrawnSide::None) {
            continue;
        }
        const bool isAbove = view.min.v > front->max.v;
        const bool isRight = view.min.u > front->max.u;
        DrawnSide side = DrawnSide::None;
        if ((isAbove || view.max.v < front->min.v) && IsNearlyInLine(front->min.u, front->max.u, view.min.u, view.max.u)) {
            side = isAbove != firstAngle ? DrawnSide::Top : DrawnSide::Bottom;
        } else if ((isRight || view.max.u < front->min.u) && IsNearlyInLine(front->min.v, front->max.v, view.min.v, view.max.v)) {
            side = isRight != firstAngle ? DrawnSide::Right : DrawnSide::Left;
        }
        if (side != DrawnSide::None && seen.insert(side).second) {
            view.side = side;
        }
    }
    return views;
}

kernel::Result<std::vector<FeatureNode>> PartFromViews(
    const SketchData& sketch, const ViewsToPart& wanted, const std::function<bool(const std::string&)>& isTaken) {
    using Out = kernel::Result<std::vector<FeatureNode>>;
    std::array<double, 3> size{};
    std::array<DrawnSide, 3> from{};
    std::set<DrawnSide> sides;
    std::vector<const DrawnView*> views;
    for (const auto& view : wanted.views) {
        if (view.side == DrawnSide::None) {
            continue;
        }
        if (!sides.insert(view.side).second) {
            return Out::Failure(std::string("Two views show the same side: ") + NameOf(view.side));
        }
        views.push_back(&view);
        const auto axes = AxesOf(view.side);
        for (const auto& [axis, length] : {std::pair(axes[0], view.Width()), std::pair(axes[1], view.Height())}) {
            const auto i = static_cast<std::size_t>(axis);
            if (size[i] == 0.0) {
                size[i] = length;
                from[i] = view.side;
            } else if (!Same(size[i], length, size[i])) {
                constexpr std::array kWays{"width", "depth", "height"};
                return Out::Failure(std::string("The views do not fit together. The ") + kWays[i] + " is " + Millimeters(size[i]) + " in the view " +
                                    NameOf(from[i]) + " and " + Millimeters(length) + " in the view " + NameOf(view.side));
            }
        }
    }
    if (views.empty()) {
        return Out::Failure("Say which side at least one of the views shows");
    }
    for (auto& length : size) {
        length = length == 0.0 ? wanted.depth : length;
        if (length <= 0.0) {
            return Out::Failure("No view shows how deep the part is. Enter the depth");
        }
    }
    // The outline of the front view is the most telling one, so it comes first.
    std::stable_sort(views.begin(), views.end(), [](const auto* a, const auto* b) { return a->side < b->side; });

    std::string prefix;
    for (int i = 1; prefix.empty() || isTaken(prefix + "sketch_" + NameOf(views.front()->side)); ++i) {
        prefix = "views" + std::to_string(i) + "_";
    }
    std::string bodyId; // Like that of any other feature, so that it gets a usual name in the browser
    for (int i = 1; bodyId.empty() || isTaken(bodyId); ++i) {
        bodyId = "body_" + std::to_string(i);
    }
    std::vector<FeatureNode> made;
    kernel::Shape body;
    for (const auto* view : views) {
        const std::string side = NameOf(view->side);
        FeatureNode drawn;
        drawn.type = FeatureType::Sketch;
        drawn.id = prefix + "sketch_" + side;
        drawn.name = side + " view";
        const Plane3 face = PlaneOf(view->side, size);
        drawn.plane = SketchPlane(face);
        drawn.parameters[param::kPlane] = static_cast<double>(StandardPlane::Free);
        auto lines = Taken(sketch, *view, face, drawn.plane);
        const auto material = MaterialOf(lines, drawn.plane, wanted.inner);
        if (!material) {
            return Out::Failure("The view " + side + ": " + material.error);
        }
        const auto axes = AxesOf(view->side);
        const double deep = size[static_cast<std::size_t>(3 - axes[0] - axes[1])];
        const auto& out = drawn.plane.normal;
        const auto faces = ProfileFaces(lines, drawn.plane, material.value);
        const auto block = faces ? kernel::ExtrudeFaces(faces.value, {-out.x * deep, -out.y * deep, -out.z * deep}) : faces;
        const auto common = !block || body.IsNull() ? block : kernel::KernelAdapter::Boolean(body, block.value, kernel::BooleanOp::Common);
        const double left = common ? Volume(common.value) : 0.0;
        if (left <= 0.0) {
            return Out::Failure(made.empty() ? "The view " + side + " encloses no area" : "The view " + side + " leaves nothing of the part");
        }
        const bool changes = body.IsNull() || left < Volume(body) * (1.0 - 1.0e-9);
        body = common.value;
        if (!changes) {
            continue; // Such as a plain rectangle, which the other views say already
        }
        drawn.sketch = std::make_shared<const SketchData>(std::move(lines));

        FeatureNode solid;
        solid.type = FeatureType::ExtrudeSketch;
        solid.id = prefix + "extrude_" + side;
        solid.name = "Shape from " + side;
        solid.referenceFeatureId = drawn.id;
        solid.areas = material.value;
        solid.parameters = {{param::kDistance, deep}, {param::kSide, static_cast<double>(ExtrudeSide::AgainstNormal)}};
        if (made.empty()) {
            solid.outputBodyId = bodyId;
        } else {
            solid.targetBodyId = bodyId;
            solid.booleanOp = kernel::BooleanOp::Common;
        }
        made.push_back(std::move(drawn));
        made.push_back(std::move(solid));
    }
    return Out::Success(std::move(made));
}

} // namespace spark3d::document
