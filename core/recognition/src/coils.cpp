#include "face_graph.hpp"
#include "size_rule.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepTools.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax2.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

// Threads and other grooves and ridges that wind around a cylinder, with straight sides.
namespace spark3d::recognition {

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;
constexpr double kOff = 2.0e-3; // How far a helical face in a file may be off, in mm
constexpr int kAlong = 600;     // Points on a face. Enough for 200 turns

/// One side of a groove or ridge. At the radius r and the angle t it is at the height level + slope * r + rise * t.
struct Flank {
    std::vector<int> faces;
    double rise = 0.0;
    double level = 0.0, slope = 0.0;
    double near = 0.0, far = 0.0;   // Radii
    double first = 0.0, last = 0.0; // Angles
    bool looksUp = false;

    [[nodiscard]] double At(double radius) const { return level + slope * radius; }
    /// Counts the angles from another turn.
    void Shift(double turns) {
        first += turns * kTurn;
        last += turns * kTurn;
        level -= turns * kTurn * rise;
    }
};

struct Frame {
    explicit Frame(const gp_Ax1& axis) : axes(axis.Location(), axis.Direction()) {}
    gp_Ax2 axes;

    [[nodiscard]] double Height(const gp_Pnt& p) const { return gp_Vec(axes.Location(), p).Dot(gp_Vec(axes.Direction())); }
    [[nodiscard]] double Angle(const gp_Pnt& p) const {
        const gp_Vec from(axes.Location(), p);
        return std::atan2(from.Dot(gp_Vec(axes.YDirection())), from.Dot(gp_Vec(axes.XDirection())));
    }
    [[nodiscard]] double Radius(const gp_Pnt& p) const { return gp_Lin(axes.Axis()).Distance(p); }
    [[nodiscard]] gp_Vec Outwards(double angle) const {
        return gp_Vec(axes.XDirection()) * std::cos(angle) + gp_Vec(axes.YDirection()) * std::sin(angle);
    }
    [[nodiscard]] gp_Pnt At(double radius, double angle, double height) const {
        return axes.Location().Translated(Outwards(angle) * radius + gp_Vec(axes.Direction()) * height);
    }
};

/// A line of a surface that winds around the axis with an even rise.
struct Winding {
    double radius = 0.0, level = 0.0, rise = 0.0, first = 0.0, last = 0.0;
};

template <typename PointAt>
std::optional<Winding> WindingOf(const Frame& frame, const PointAt& pointAt) {
    Winding out;
    const gp_Pnt start = pointAt(0.0);
    const double radius = frame.Radius(start);
    std::vector<std::pair<double, double>> path; // Angle and height
    double angle = frame.Angle(start);
    for (int i = 0; i <= kAlong; ++i) {
        const gp_Pnt p = pointAt(static_cast<double>(i) / kAlong);
        if (std::abs(frame.Radius(p) - radius) > kOff) {
            return std::nullopt;
        }
        angle += std::remainder(frame.Angle(p) - angle, kTurn);
        path.emplace_back(angle, frame.Height(p));
    }
    const double wound = path.back().first - path.front().first;
    if (std::abs(wound) < 0.3) {
        return std::nullopt;
    }
    out.radius = radius;
    out.rise = (path.back().second - path.front().second) / wound;
    out.level = path.front().second - out.rise * path.front().first;
    std::tie(out.first, out.last) = std::minmax(path.front().first, path.back().first);
    const bool isEven = std::all_of(path.begin(), path.end(), [&](const auto& p) { return std::abs(out.level + out.rise * p.first - p.second) <= kOff; });
    return isEven && std::abs(out.rise) * kTurn > 0.01 ? std::optional(out) : std::nullopt;
}

std::optional<Flank> FlankOf(const FaceGraph& graph, int index, const Frame& frame) {
    const GraphFace& face = graph.Face(index);
    if (face.type < GeomAbs_BezierSurface) {
        return std::nullopt;
    }
    const BRepAdaptor_Surface surface(face.face, false);
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    BRepTools::UVBounds(face.face, u0, u1, v0, v1);
    for (const bool alongU : {false, true}) {
        std::vector<Winding> lines;
        for (const double across : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const auto line = WindingOf(frame, [&](double along) {
                return surface.Value(u0 + (alongU ? along : across) * (u1 - u0), v0 + (alongU ? across : along) * (v1 - v0));
            });
            if (!line) {
                break;
            }
            lines.push_back(*line);
        }
        if (lines.size() != 5 || std::abs(lines.back().radius - lines.front().radius) < 0.02) {
            continue;
        }
        Flank out;
        out.faces = {index};
        out.rise = lines[2].rise;
        // The angle of a point may have been counted from another turn.
        for (auto& line : lines) {
            const double turns = std::round((lines[2].first - line.first) / kTurn);
            line.level -= turns * kTurn * out.rise;
        }
        out.slope = (lines.back().level - lines.front().level) / (lines.back().radius - lines.front().radius);
        out.level = lines.front().level - out.slope * lines.front().radius;
        if (std::any_of(lines.begin(), lines.end(), [&](const Winding& w) { return std::abs(out.At(w.radius) - w.level) > kOff || std::abs(w.rise - out.rise) > 1.0e-3; })) {
            continue;
        }
        std::tie(out.near, out.far) = std::minmax(lines.front().radius, lines.back().radius);
        out.first = lines[2].first;
        out.last = lines[2].last;
        out.looksUp = face.normal.Dot(frame.axes.Direction()) > 0.0;
        return out;
    }
    return std::nullopt;
}

/// A cylinder around the axis.
struct Wall {
    double radius = 0.0;
    double low = 0.0, high = 0.0;
    bool concave = false;
};

/// Those with one of two radii that the part has, the one with the most area first.
std::vector<Wall> WallsOf(const FaceGraph& graph, const Frame& frame, double near, double far) {
    std::array<Wall, 2> walls{Wall{near, 1.0e9, -1.0e9}, Wall{far, 1.0e9, -1.0e9}};
    std::array<double, 2> areas{};
    for (const auto& face : graph.faces) {
        if (face.type != GeomAbs_Cylinder || !AreParallel(face.axis, frame.axes.Direction()) || frame.Radius(face.center) > 1.0e-4) {
            continue;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            if (std::abs(face.radius - walls[i].radius) < 2.0 * kOff) {
                const Extent here = ExtentAlong(face.face, frame.axes.Direction());
                const double base = Along(frame.axes.Direction(), frame.axes.Location());
                walls[i] = {face.radius, std::min(walls[i].low, here.low - base), std::max(walls[i].high, here.high - base), face.concave};
                areas[i] += face.area;
            }
        }
    }
    std::vector<Wall> out;
    for (const std::size_t i : areas[0] >= areas[1] ? std::array<std::size_t, 2>{0, 1} : std::array<std::size_t, 2>{1, 0}) {
        if (areas[i] > 0.0) {
            out.push_back(walls[i]);
        }
    }
    return out;
}

/// The edges of a side, each with the face that it belongs to.
std::vector<std::pair<int, int>> EdgesOf(const FaceGraph& graph, const Flank& flank) {
    std::vector<std::pair<int, int>> out;
    for (const int face : flank.faces) {
        for (const int e : graph.Face(face).edges) {
            out.emplace_back(face, e);
        }
    }
    return out;
}

double SideArea(const FaceGraph& graph, const Flank& flank) {
    return std::accumulate(flank.faces.begin(), flank.faces.end(), 0.0, [&](double sum, int f) { return sum + graph.Face(f).area; });
}

/// Puts faces together that go on into each other. Many files cut long ones into pieces.
std::vector<Flank> Joined(const std::vector<Flank>& pieces) {
    std::vector<Flank> out;
    for (Flank piece : pieces) {
        const auto same = std::find_if(out.begin(), out.end(), [&](const Flank& f) {
            const double turns = (piece.level - f.level) / (kTurn * f.rise);
            return f.looksUp == piece.looksUp && std::abs(f.rise - piece.rise) < 1.0e-3 && std::abs(f.slope - piece.slope) < 0.01 &&
                   std::abs(turns - std::round(turns)) * kTurn * std::abs(f.rise) < 5.0 * kOff;
        });
        if (same == out.end()) {
            out.push_back(std::move(piece));
            continue;
        }
        piece.Shift(std::round((piece.level - same->level) / (kTurn * same->rise)));
        same->first = std::min(same->first, piece.first);
        same->last = std::max(same->last, piece.last);
        same->near = std::min(same->near, piece.near);
        same->far = std::max(same->far, piece.far);
        same->faces.insert(same->faces.end(), piece.faces.begin(), piece.faces.end());
    }
    return out;
}

/// The angle of a flat end of the groove or ridge, going by the side on which it has nothing.
std::optional<double> EndAt(const FaceGraph& graph, const Frame& frame, const std::array<Flank, 2>& flanks, double normalAlong, double about) {
    for (const auto& flank : flanks) {
        for (const auto& [face, e] : EdgesOf(graph, flank)) {
            const GraphFace& cap = graph.Face(graph.Edge(e).Other(face));
            if (cap.type != GeomAbs_Plane || !ArePerpendicular(cap.normal, frame.axes.Direction()) ||
                std::abs(gp_Vec(frame.axes.Location(), cap.middle).Dot(gp_Vec(cap.normal))) > 1.0e-3) {
                continue;
            }
            const double angle = frame.Angle(graph.Edge(e).middle);
            const double side = gp_Vec(cap.normal).Dot(gp_Vec(frame.axes.Direction()).Crossed(frame.Outwards(angle)));
            const double nearest = about + std::remainder(angle - about, kTurn);
            if (side * normalAlong > 0.0 && std::abs(nearest - about) < 0.5) {
                return nearest;
            }
        }
    }
    return std::nullopt;
}

TopoDS_Shape RingAround(const Frame& frame, double near, double far, double low, double high) {
    const gp_Ax2 foot(frame.axes.Location().Translated(gp_Vec(frame.axes.Direction()) * low), frame.axes.Direction());
    return Cut(BRepPrimAPI_MakeCylinder(foot, far, high - low).Shape(), BRepPrimAPI_MakeCylinder(foot, near, high - low).Shape());
}

/// The part with the whole cylinder instead of what winds around it. `root` is the other radius of the winding.
TopoDS_Shape WithPlainWall(const TopoDS_Shape& part, const Frame& frame, const Wall& wall, double root, bool ridge) {
    // First a little too much, because the strips that are left of the cylinder would not become one face.
    const double more = 0.25 * (wall.radius - root);
    const auto ring = [&](double a, double b) { return RingAround(frame, std::min(a, b), std::max(a, b), wall.low, wall.high); };
    const TopoDS_Shape rough = ring(root - more, wall.radius + more), trim = ring(wall.radius, wall.radius + 2.0 * more);
    return Tidy(ridge ? Fuse(Cut(part, rough), trim) : Cut(Fuse(part, rough), trim));
}

/// The heights of flat ends across the axis that the sides of a groove run into.
std::vector<double> FlatEndsOf(const FaceGraph& graph, const Frame& frame, const std::array<Flank, 2>& sides) {
    std::vector<double> out;
    for (const auto& side : sides) {
        for (const auto& [face, e] : EdgesOf(graph, side)) {
            const GraphFace& end = graph.Face(graph.Edge(e).Other(face));
            const double height = frame.Height(end.middle);
            if (end.type == GeomAbs_Plane && AreParallel(end.normal, frame.axes.Direction()) &&
                std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - height) < 1.0e-4; })) {
                out.push_back(height);
            }
        }
    }
    return out;
}

/// The face of a plain cylinder around the axis, or -1.
int RoundFaceOf(const kernel::Shape& body, const ThreadStep& step) {
    const int count = SubShapes(kernel::OcctShape(body), TopAbs_FACE).Extent();
    for (int i = 0; i < count; ++i) {
        if (EndOfWall(kernel::DescribeCylinderFace(body, i), step)) {
            return i;
        }
    }
    return -1;
}

/// A groove with the profile of a screw thread, as the Thread feature cuts it from one end of a round face.
std::optional<Peeled> ThreadAround(const TopoDS_Shape& part, const TopoDS_Shape& rest, const FaceGraph& graph, const Frame& frame,
                                   const std::array<Flank, 2>& sides, const Wall& wall, double root) {
    const double pitch = std::abs(sides[0].rise) * kTurn;
    const double lean = 1.0 / std::numbers::sqrt3, depth = 0.625 * 0.5 * std::numbers::sqrt3 * pitch;
    if (std::abs(std::abs(sides[0].slope) - lean) > 1.0e-3 || std::abs(std::abs(sides[1].slope) - lean) > 1.0e-3 ||
        std::abs(std::abs(root - wall.radius) - depth) > 5.0 * kOff) {
        return std::nullopt;
    }
    ThreadStep step;
    step.radius = wall.radius;
    step.pitch = Clean(pitch);
    step.leftHanded = sides[0].rise < 0.0;
    step.apart = 3.0 * kOff * (SideArea(graph, sides[0]) + SideArea(graph, sides[1]));
    std::vector<double> ends = FlatEndsOf(graph, frame, sides);
    std::erase_if(ends, [&](double h) { return h < wall.low + 1.0e-3 || h > wall.high - 1.0e-3; });
    if (ends.size() > 1) {
        return std::nullopt;
    }
    const kernel::Shape plain = kernel::FromOcctShape(rest);
    for (const bool fromLow : {true, false}) {
        const double start = fromLow ? wall.low : wall.high, stop = ends.empty() ? (fromLow ? wall.high : wall.low) : ends[0];
        step.start = gp_Ax1(frame.At(0.0, 0.0, start), fromLow ? frame.axes.Direction() : frame.axes.Direction().Reversed());
        step.length = Clean(std::abs(stop - start));
        kernel::ThreadCut cut;
        cut.faceIndex = RoundFaceOf(plain, step);
        if (cut.faceIndex < 0) {
            continue;
        }
        cut.pitch = step.pitch;
        cut.length = step.length;
        cut.leftHanded = step.leftHanded;
        cut.fromFarEnd = *EndOfWall(kernel::DescribeCylinderFace(plain, cut.faceIndex), step) == WallEnd::Far;
        const auto again = kernel::CutThread(plain, cut);
        if (again && AreSame(Tidy(kernel::OcctShape(again.value)), part, step.apart)) {
            return Peeled{{step, VolumeOf(part), part}, rest};
        }
    }
    return std::nullopt;
}

/// The groove or ridge with these two sides, when `wall` is the cylinder that it was made on.
std::optional<Peeled> WindingOn(const TopoDS_Shape& part, const FaceGraph& graph, const Frame& frame, const std::vector<Flank>& found,
                                const Wall& wall) {
    const double near = std::min(found[0].near, found[1].near), far = std::max(found[0].far, found[1].far);
    const bool wallIsNear = std::abs(wall.radius - near) < 2.0 * kOff;
    const bool ridge = wall.concave != wallIsNear;
    std::array<Flank, 2> sides{found[0], found[1]}; // The lower one first
    if (sides[0].looksUp == ridge) {
        std::swap(sides[0], sides[1]);
    }
    const double rise = sides[0].rise, pitch = std::abs(rise) * kTurn, up = rise > 0.0 ? 1.0 : -1.0;
    sides[1].Shift(up * std::floor((sides[1].At(wall.radius) - sides[0].At(wall.radius)) / pitch));

    // Where it starts and ends. A groove without an end of its own runs out of the part.
    double low = std::min(up * sides[0].first, up * sides[0].last), high = std::max(up * sides[0].first, up * sides[0].last);
    low = std::min({low, up * sides[1].first, up * sides[1].last});
    high = std::max({high, up * sides[1].first, up * sides[1].last});
    const double facing = ridge ? -up : up;
    const auto start = EndAt(graph, frame, sides, facing, up * low), end = EndAt(graph, frame, sides, -facing, up * high);
    if (ridge && !(start && end)) {
        return std::nullopt;
    }
    low = start ? up * *start : low - 0.15 * kTurn;
    high = end ? up * *end : high + 0.15 * kTurn;

    // The profile goes on a little beyond the wall, because faces at the same place make the cut fail.
    const double root = wallIsNear ? far : near;
    const double outside = wallIsNear ? -1.0 : 1.0;
    double beyond = 0.25 * (far - near);
    const auto width = [&](double radius) { return sides[1].At(radius) - sides[0].At(radius); };
    while (beyond > 0.01 && width(wall.radius + outside * beyond) > 0.97 * pitch) {
        beyond *= 0.5;
    }
    const double edge = wall.radius + outside * beyond;
    const double angle = up * low;
    const auto at = [&](double radius, const Flank& side) { return frame.At(radius, angle, side.At(radius) + rise * angle); };
    BRepBuilderAPI_MakePolygon border;
    border.Add(at(edge, sides[0]));
    border.Add(at(root, sides[0]));
    if (width(root) > 1.0e-3) {
        border.Add(at(root, sides[1]));
    }
    border.Add(at(edge, sides[1]));
    border.Close();

    const TopoDS_Shape rest = WithPlainWall(part, frame, wall, root, ridge);
    if (rest.IsNull()) {
        return std::nullopt;
    }
    if (!ridge) {
        if (auto thread = ThreadAround(part, rest, graph, frame, sides, wall, root)) {
            return thread;
        }
    }
    CoilStep step;
    step.profile = BRepBuilderAPI_MakeFace(border.Wire(), true).Face();
    step.axis = frame.axes.Axis();
    step.pitch = Clean(pitch);
    step.turns = Clean((high - low) / kTurn);
    step.leftHanded = rise < 0.0;
    step.op = ridge ? kernel::BooleanOp::Fuse : kernel::BooleanOp::Cut;
    step.apart = 3.0 * kOff * (SideArea(graph, sides[0]) + SideArea(graph, sides[1]));
    const TopoDS_Shape coil = SolidOf(step);
    if (coil.IsNull()) {
        return std::nullopt;
    }
    const TopoDS_Shape again = Tidy(ridge ? Fuse(rest, coil) : Cut(rest, coil));
    if (again.IsNull() || !AreSame(again, part, step.apart)) {
        return std::nullopt;
    }
    return Peeled{{step, VolumeOf(part), part}, rest};
}

/// What winds around the axis.
std::optional<Peeled> CoilAround(const TopoDS_Shape& part, const FaceGraph& graph, const gp_Ax1& axis) {
    const Frame frame(axis);
    std::vector<Flank> found;
    for (int f = 0; f < graph.Count(); ++f) {
        if (const auto flank = FlankOf(graph, f, frame)) {
            found.push_back(*flank);
        }
    }
    found = Joined(found);
    if (found.size() != 2 || found[0].looksUp == found[1].looksUp || std::abs(found[0].rise - found[1].rise) > 1.0e-3) {
        return std::nullopt;
    }
    const double near = std::min(found[0].near, found[1].near), far = std::max(found[0].far, found[1].far);
    // Both the crest and the root of a thread can be cylinders.
    for (const Wall& wall : WallsOf(graph, frame, near, far)) {
        if (auto made = WindingOn(part, graph, frame, found, wall)) {
            return made;
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<WallEnd> EndOfWall(const kernel::Result<kernel::CylinderFace>& wall, const ThreadStep& step) {
    if (!wall || std::abs(wall.value.radius - step.radius) > 5.0e-3) {
        return std::nullopt;
    }
    const gp_Dir along(wall.value.axis.direction.x, wall.value.axis.direction.y, wall.value.axis.direction.z);
    const gp_Pnt from(wall.value.axis.origin.x, wall.value.axis.origin.y, wall.value.axis.origin.z);
    if (!AreParallel(along, step.start.Direction())) {
        return std::nullopt;
    }
    const bool isFar = along.Dot(step.start.Direction()) < 0.0;
    const gp_Pnt end = isFar ? from.Translated(gp_Vec(along) * wall.value.length) : from;
    return end.Distance(step.start.Location()) < 5.0e-3 && step.length < wall.value.length + 5.0e-3 ? std::optional(isFar ? WallEnd::Far : WallEnd::Near) : std::nullopt;
}

TopoDS_Shape SolidOf(const CoilStep& step) {
    kernel::HelixSpec helix;
    helix.axis = {ToVec(step.axis.Location()), ToVec(step.axis.Direction())};
    helix.pitch = step.pitch;
    helix.turns = step.turns;
    helix.leftHanded = step.leftHanded;
    helix.divided = true;
    const auto made = kernel::SweepHelix(kernel::FromOcctShape(step.profile), helix);
    return made ? kernel::OcctShape(made.value) : TopoDS_Shape();
}

std::vector<Peeled> PeelCoils(const TopoDS_Shape& part, const Deadline& deadline, double slack) {
    std::vector<Peeled> out;
    if (slack > 0.0) {
        return out;
    }
    TopoDS_Shape current = part;
    for (bool progress = true; progress && !deadline.Passed();) {
        progress = false;
        const FaceGraph graph(current);
        if (std::none_of(graph.faces.begin(), graph.faces.end(), [](const auto& f) { return f.type >= GeomAbs_BezierSurface; })) {
            break;
        }
        std::vector<gp_Ax1> axes;
        for (const auto& face : graph.faces) {
            if (face.type == GeomAbs_Cylinder && std::none_of(axes.begin(), axes.end(), [&](const gp_Ax1& a) {
                    return AreParallel(a.Direction(), face.axis) && gp_Lin(a).Distance(face.center) < 1.0e-4;
                })) {
                axes.emplace_back(face.center, face.axis);
            }
        }
        for (const auto& axis : axes) {
            auto found = Try(std::optional<Peeled>(), [&] { return CoilAround(current, graph, axis); });
            if (found) {
                current = found->rest;
                out.push_back(std::move(*found));
                progress = true;
                break;
            }
        }
    }
    return out;
}

} // namespace spark3d::recognition
