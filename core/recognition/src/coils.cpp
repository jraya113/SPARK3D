#include "face_graph.hpp"
#include "size_rule.hpp"
#include "spark3d/kernel/helical_faces.hpp"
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

using kernel::Flank;
using kernel::Frame;
using kernel::kTurn;
constexpr double kOff = kernel::kHelixOff;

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
        if (const auto flank = kernel::FlankOf(graph.Face(f).face, f, graph.Face(f).normal, frame)) {
            found.push_back(*flank);
        }
    }
    found = kernel::JoinFlanks(found);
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
            const auto before = out.size();
            (void)Try(false, [&] {
                if (const auto found = CoilAround(current, graph, axis)) {
                    out.push_back(*found);
                }
                return true;
            });
            if (out.size() > before) {
                current = out.back().rest;
                progress = true;
                break;
            }
        }
    }
    return out;
}

} // namespace spark3d::recognition
