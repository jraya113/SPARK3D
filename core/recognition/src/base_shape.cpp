#include "face_graph.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <GProp_GProps.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::recognition {

namespace {

constexpr std::size_t kMostPieces = 24;
constexpr std::size_t kMostCovers = 12;

enum class Role { Side,
                  Cap,
                  Neither };

/// How a face lies to a direction. A side runs along it, and a cap crosses it at a right angle.
Role RoleOf(const GraphFace& face, const gp_Dir& direction) {
    switch (face.type) {
    case GeomAbs_Plane:
        if (AreParallel(face.normal, direction)) {
            return Role::Cap;
        }
        return ArePerpendicular(face.normal, direction) ? Role::Side : Role::Neither;
    case GeomAbs_Cylinder: return AreParallel(face.axis, direction) ? Role::Side : Role::Neither;
    case GeomAbs_Cone:
    case GeomAbs_Sphere:
    case GeomAbs_Torus: return Role::Neither;
    default: break;
    }
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face.face, u0, u1, v0, v1);
    const BRepGProp_Face surface(face.face);
    for (int i = 0; i <= 6; ++i) {
        for (int j = 0; j <= 6; ++j) {
            gp_Pnt at;
            gp_Vec normal;
            surface.Normal(u0 + (u1 - u0) * i / 6.0, v0 + (v1 - v0) * j / 6.0, at, normal);
            if (normal.Magnitude() > 1.0e-12 && std::abs(normal.Normalized().Dot(gp_Vec(direction))) > 1.0e-4) {
                return Role::Neither;
            }
        }
    }
    return Role::Side;
}

void AddDirection(std::vector<gp_Dir>& all, const gp_Dir& direction) {
    if (std::none_of(all.begin(), all.end(), [&](const auto& d) { return AreParallel(d, direction); })) {
        all.push_back(direction);
    }
}

/// The directions in which something may have been extruded. The main axes come first.
std::vector<gp_Dir> DirectionsOf(const FaceGraph& graph) {
    std::vector<gp_Dir> found;
    std::vector<const GraphFace*> bySize;
    for (const auto& face : graph.faces) {
        if (face.type == GeomAbs_Plane || face.type == GeomAbs_Cylinder) {
            bySize.push_back(&face);
        }
    }
    std::sort(bySize.begin(), bySize.end(), [](const auto* a, const auto* b) { return a->area > b->area; });
    for (const auto* face : bySize) {
        AddDirection(found, face->type == GeomAbs_Plane ? face->normal : face->axis);
    }
    std::vector<gp_Dir> out;
    for (const gp_Dir& main : {gp_Dir(0, 0, 1), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0)}) {
        if (std::any_of(found.begin(), found.end(), [&](const auto& d) { return AreParallel(d, main); })) {
            out.push_back(main);
        }
    }
    for (const auto& d : found) {
        if (out.size() >= 8) {
            break;
        }
        AddDirection(out, d);
    }
    // A face that was extruded from a free curve has no axis. Two flat faces show the direction.
    if (out.empty()) {
        out.emplace_back(0, 0, 1);
    }
    return out;
}

struct Slab {
    double from = 0.0;
    double to = 0.0;
};

/// Cuts the part into layers with a constant section. Empty unless every face fits.
std::vector<Slab> SlabsAlong(const FaceGraph& graph, const gp_Dir& direction) {
    std::vector<double> levels;
    for (const auto& face : graph.faces) {
        switch (RoleOf(face, direction)) {
        case Role::Neither: return {};
        case Role::Cap: levels.push_back(Along(direction, face.middle)); break;
        case Role::Side: break;
        }
    }
    std::sort(levels.begin(), levels.end());
    std::vector<Slab> out;
    for (std::size_t i = 1; i < levels.size(); ++i) {
        if (levels[i] - levels[i - 1] > 1.0e-5) {
            out.push_back({levels[i - 1], levels[i]});
        }
    }
    return out;
}

gp_Pnt AtLevel(const gp_Dir& direction, double level) {
    return gp_Pnt(direction.XYZ() * level);
}

TopoDS_Shape MovedAlong(const TopoDS_Shape& shape, const gp_Dir& direction, double by) {
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(direction) * by);
    return shape.Moved(TopLoc_Location(shift));
}

/// The profile of a layer, at its lower end.
TopoDS_Shape ProfileOf(const TopoDS_Shape& part, const gp_Dir& direction, const Slab& slab) {
    const double middle = 0.5 * (slab.from + slab.to);
    const TopoDS_Shape section = SectionOf(part, AtLevel(direction, middle), direction);
    return section.IsNull() ? section : MovedAlong(section, direction, slab.from - middle);
}

bool CloseTo(double a, double b, double tolerance) {
    return std::abs(a - b) <= tolerance * std::max(std::abs(a), std::abs(b));
}

/// The part as layers in one direction, when `most` of them are enough.
std::vector<PrismStep> AsPrisms(const TopoDS_Shape& part, const FaceGraph& graph, std::size_t most) {
    std::vector<Slab> best;
    gp_Dir along;
    for (const auto& direction : DirectionsOf(graph)) {
        const auto slabs = SlabsAlong(graph, direction);
        if (!slabs.empty() && (best.empty() || slabs.size() < best.size())) {
            best = slabs;
            along = direction;
        }
    }
    if (best.empty() || best.size() > most) {
        return {};
    }
    std::vector<PrismStep> out;
    double volume = 0.0;
    for (const auto& slab : best) {
        PrismStep step;
        step.profile = ProfileOf(part, along, slab);
        if (step.profile.IsNull()) {
            return {};
        }
        step.direction = along;
        step.length = slab.to - slab.from;
        volume += AreaOf(step.profile) * step.length;
        out.push_back(std::move(step));
    }
    return CloseTo(volume, VolumeOf(part), 1.0e-5) ? out : std::vector<PrismStep>();
}

/// The axis that a part may have been turned around.
std::optional<gp_Ax1> TurningAxisOf(const FaceGraph& graph) {
    const GraphFace* sphere = nullptr;
    const GraphFace* flat = nullptr;
    for (const auto& face : graph.faces) {
        if (face.type == GeomAbs_Cylinder || face.type == GeomAbs_Cone || face.type == GeomAbs_Torus) {
            return gp_Ax1(face.center, face.axis);
        }
        if (face.type == GeomAbs_Sphere && sphere == nullptr) {
            sphere = &face;
        } else if (face.type == GeomAbs_Plane && flat == nullptr) {
            flat = &face;
        }
    }
    if (sphere == nullptr) {
        return std::nullopt;
    }
    return gp_Ax1(sphere->center, flat != nullptr ? flat->normal : sphere->axis);
}

/// What a half plane from the axis finds in the part, `angle` away from where the sketch goes. All
/// half planes find the same in a turned part, and an odd angle stays clear of seams.
std::optional<TurnStep> TurnedProfile(const TopoDS_Shape& part, const gp_Ax1& axis, double angle) {
    // A plane along one of the main planes keeps the sketch easy to find.
    gp_Dir side = std::abs(axis.Direction().X()) < 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
    for (const gp_Dir& main : {gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)}) {
        if (ArePerpendicular(main, axis.Direction())) {
            side = main;
            break;
        }
    }
    TurnStep step;
    step.axis = axis;
    step.normal = axis.Direction().Crossed(side);
    const gp_Dir outward = axis.Direction().Crossed(step.normal);
    gp_Pln plane(gp_Ax3(axis.Location(), step.normal, outward));
    plane.Rotate(axis, angle);
    const Extent reach = ExtentAlong(part, axis.Direction());
    const double start = Along(axis.Direction(), axis.Location());
    const double wide = SizeOf(part) + 1.0;
    // The second axis of the plane may run against the axis of the part.
    const bool against = plane.YAxis().Direction().Dot(axis.Direction()) < 0.0;
    const double low = reach.low - start - 1.0;
    const double high = reach.high - start + 1.0;
    const TopoDS_Face half =
        BRepBuilderAPI_MakeFace(plane, 0.0, wide, against ? -high : low, against ? -low : high).Face();
    const TopoDS_Shape section = SectionWith(part, half);
    if (section.IsNull()) {
        return std::nullopt;
    }
    gp_Trsf back;
    back.SetRotation(axis, -angle);
    step.profile = BRepBuilderAPI_Transform(section, back, true).Shape();
    return step;
}

/// Pappus: a turned profile has the volume of its area times the path of its center.
double TurnedVolume(const TurnStep& step) {
    GProp_GProps props;
    BRepGProp::SurfaceProperties(step.profile, props, 1.0e-7);
    const gp_Vec arm(step.axis.Location(), props.CentreOfMass());
    return 2.0 * std::numbers::pi * arm.Crossed(gp_Vec(step.axis.Direction())).Magnitude() * props.Mass();
}

/// The part as one profile turned around an axis.
std::optional<TurnStep> AsTurned(const TopoDS_Shape& part, const FaceGraph& graph) {
    const auto found = TurningAxisOf(graph);
    if (!found) {
        return std::nullopt;
    }
    const gp_Ax1 axis = *found;
    // Round faces may come in pieces. The volume shows whether they go all the way around.
    for (const auto& face : graph.faces) {
        const double off = gp_Vec(axis.Location(), face.center).Crossed(gp_Vec(axis.Direction())).Magnitude();
        const bool fits = face.type == GeomAbs_Plane    ? AreParallel(face.normal, axis.Direction())
                          : face.type == GeomAbs_Sphere ? off < 1.0e-5
                          : face.type == GeomAbs_Cylinder || face.type == GeomAbs_Cone || face.type == GeomAbs_Torus
                              ? AreParallel(face.axis, axis.Direction()) && off < 1.0e-5
                              : false;
        if (!fits) {
            return std::nullopt;
        }
    }
    auto step = TurnedProfile(part, axis, 0.7);
    return step && CloseTo(TurnedVolume(*step), VolumeOf(part), 1.0e-5) ? step : std::nullopt;
}

/// A point well inside a flat face.
std::optional<gp_Pnt> PointInside(const TopoDS_Face& face) {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    const BRepTopAdaptor_FClass2d classifier(face, 1.0e-7);
    const BRepAdaptor_Surface surface(face);
    for (const int steps : {2, 3, 7, 19}) {
        for (int i = 1; i < steps; ++i) {
            for (int j = 1; j < steps; ++j) {
                const gp_Pnt2d uv(u0 + (u1 - u0) * i / steps, v0 + (v1 - v0) * j / steps);
                if (classifier.Perform(uv) == TopAbs_IN) {
                    return surface.Value(uv.X(), uv.Y());
                }
            }
        }
    }
    return std::nullopt;
}

bool IsInside(const TopoDS_Shape& solid, const gp_Pnt& p) {
    const BRepClass3d_SolidClassifier where(solid, p, 1.0e-7);
    return where.State() == TopAbs_IN;
}

/// Puts the sketch where a person would draw it: on the surface of the body, looking at the piece.
void StartOnBody(PrismStep& step, const TopoDS_Shape& cover) {
    const auto inside = PointInside(TopoDS::Face(SubShapes(step.profile, TopAbs_FACE).FindKey(1)));
    if (!inside) {
        return;
    }
    const double gap = 1.0e-3 * step.length;
    const bool before = IsInside(cover, inside->Translated(gp_Vec(step.direction) * -gap));
    const bool after = IsInside(cover, inside->Translated(gp_Vec(step.direction) * (step.length + gap)));
    // A cut starts where there is nothing yet, and an extrusion where there is something.
    const bool cut = step.op == kernel::BooleanOp::Cut;
    step.through = cut && !before && !after;
    const bool turn = step.through ? step.direction.X() + step.direction.Y() + step.direction.Z() > 0.0
                                   : cut ? before && !after
                                         : after && !before;
    if (turn && step.taper != 0.0) {
        std::swap(step.profile, step.end);
        step.direction.Reverse();
        step.taper = -step.taper;
    } else if (turn) {
        step.profile = MovedAlong(step.profile, step.direction, step.length);
        step.direction.Reverse();
    }
}

/// Several equal cuts next to each other, such as slots, are one feature.
void JoinPrisms(std::vector<Step>& steps) {
    for (std::size_t i = 0; i < steps.size(); ++i) {
        auto* first = std::get_if<PrismStep>(&steps[i].what);
        if (first == nullptr) {
            continue;
        }
        std::vector<TopoDS_Shape> profiles{first->profile};
        const auto levelOf = [](const PrismStep& s) {
            return Along(s.direction, PointOn(TopoDS::Edge(SubShapes(s.profile, TopAbs_EDGE).FindKey(1)), 0.5));
        };
        for (std::size_t j = i + 1; j < steps.size();) {
            const auto* other = std::get_if<PrismStep>(&steps[j].what);
            if (other != nullptr && other->op == first->op && other->through == first->through &&
                AreParallel(other->direction, first->direction) && other->direction.Dot(first->direction) > 0.0 &&
                std::abs(other->length - first->length) < 1.0e-5 && std::abs(other->taper - first->taper) < 1.0e-5 &&
                std::abs(levelOf(*other) - levelOf(*first)) < 1.0e-5) {
                profiles.push_back(other->profile);
                steps.erase(steps.begin() + static_cast<std::ptrdiff_t>(j));
            } else {
                ++j;
            }
        }
        if (profiles.size() > 1) {
            first->profile = MakeGroup(profiles);
        }
    }
}

/// Whether nothing worth mentioning is left of `a` outside `b`.
bool IsWithin(const TopoDS_Shape& a, const TopoDS_Shape& b, double tolerance) {
    const TopoDS_Shape rest = Cut(a, b);
    return !rest.IsNull() && VolumeOf(rest) <= tolerance;
}

/// A prism for a piece that ends at a curved surface of the cover, such as a keyway in a shaft or a
/// rib on a pipe. It runs on past that surface, into the material or out into the open.
std::optional<PrismStep> AsLongerPrism(const TopoDS_Shape& piece, const FaceGraph& graph, kernel::BooleanOp op,
                                       const TopoDS_Shape& part) {
    // Next to free form surfaces, the checks below can take minutes.
    if (std::any_of(graph.faces.begin(), graph.faces.end(), [](const auto& f) { return f.type >= GeomAbs_BezierSurface; })) {
        return std::nullopt;
    }
    const bool cut = op == kernel::BooleanOp::Cut;
    const double tolerance = 1.0e-6 * VolumeOf(piece);
    const auto fits = [&](const PrismStep& step) {
        const TopoDS_Shape solid = Extruded(step.profile, step.direction, step.length);
        if (solid.IsNull() || !IsWithin(piece, solid, tolerance)) {
            return false;
        }
        const TopoDS_Shape inPart = Cut(solid, part);
        const double outside = inPart.IsNull() ? -1.0 : VolumeOf(inPart);
        return cut ? outside >= 0.0 && std::abs(outside - VolumeOf(solid)) <= tolerance
                   : outside >= 0.0 && outside <= tolerance;
    };
    for (const auto& direction : DirectionsOf(graph)) {
        const Extent reach = ExtentAlong(piece, direction);
        std::vector<const GraphFace*> caps;
        for (const auto& face : graph.faces) {
            if (face.type == GeomAbs_Plane && AreParallel(face.normal, direction)) {
                caps.push_back(&face);
            }
        }
        std::sort(caps.begin(), caps.end(), [](const auto* a, const auto* b) { return a->area > b->area; });
        for (std::size_t i = 0; i < std::min<std::size_t>(caps.size(), 3); ++i) {
            PrismStep step;
            step.op = op;
            step.profile = caps[i]->face;
            step.direction = caps[i]->normal.Reversed();
            const double level = Along(step.direction, caps[i]->middle);
            step.length = (step.direction.Dot(direction) > 0.0 ? reach.high : -reach.low) - level;
            if (step.length > 1.0e-4 && fits(step)) {
                if (cut) { // From the open side down to the floor
                    step.profile = MovedAlong(step.profile, step.direction, step.length);
                    step.direction.Reverse();
                }
                return step;
            }
        }
        if (!cut && !caps.empty()) {
            PrismStep step;
            step.op = op;
            step.direction = direction;
            step.length = reach.Length();
            step.profile = ProfileOf(part, direction, {reach.low, reach.high});
            if (!step.profile.IsNull() && fits(step)) {
                return step;
            }
        }
    }
    return std::nullopt;
}

/// A flat side on a body whose ends are cones or balls: everything beyond one plane is cut away.
std::optional<PrismStep> AsFlatSide(const TopoDS_Shape& piece, const FaceGraph& graph, const TopoDS_Shape& cover) {
    const GraphFace* inner = nullptr;
    for (const auto& face : graph.faces) {
        if (DistanceToSurface(face.middle, cover) > 1.0e-4) {
            if (inner != nullptr || face.type != GeomAbs_Plane) {
                return std::nullopt;
            }
            inner = &face;
        }
    }
    if (inner == nullptr) {
        return std::nullopt;
    }
    const gp_Dir away = inner->normal.Reversed(); // Into the piece, which means out of the part
    gp_Dir x = gp_Ax2(inner->middle, away).XDirection();
    double longest = 0.0;
    for (const int e : inner->edges) {
        const auto& edge = graph.Edge(e);
        if (edge.type == GeomAbs_Line && edge.length > longest) {
            longest = edge.length;
            x = edge.direction;
        }
    }
    const gp_Ax3 place(inner->middle, away, x);
    const double margin = 0.05 * SizeOf(piece);
    const auto span = [&](const gp_Dir& direction) {
        const Extent reach = ExtentAlong(piece, direction);
        const double middle = Along(direction, inner->middle);
        return Extent{reach.low - middle - margin, reach.high - middle + margin};
    };
    const Extent u = span(place.XDirection()), v = span(place.YDirection());
    PrismStep step;
    step.op = kernel::BooleanOp::Cut;
    step.length = span(away).high;
    step.profile = MovedAlong(BRepBuilderAPI_MakeFace(gp_Pln(place), u.low, u.high, v.low, v.high).Face(), away, step.length);
    step.direction = away.Reversed(); // From the open side down to the floor
    const TopoDS_Shape common = Common(cover, Extruded(step.profile, step.direction, step.length));
    if (common.IsNull() || !CloseTo(VolumeOf(common), VolumeOf(piece), 1.0e-6)) {
        return std::nullopt;
    }
    return step;
}

/// A round cutter that ran all the way through a curved body, such as the one for the grips of a knob.
std::optional<PrismStep> AsRoundCut(const TopoDS_Shape& piece, const FaceGraph& graph, const TopoDS_Shape& cover, const TopoDS_Shape& part) {
    const GraphFace* wall = nullptr;
    for (const auto& face : graph.faces) {
        if (DistanceToSurface(face.middle, cover) > 1.0e-4) {
            if (wall != nullptr || face.type != GeomAbs_Cylinder) {
                return std::nullopt;
            }
            wall = &face;
        }
    }
    if (wall == nullptr) {
        return std::nullopt;
    }
    const gp_Dir away = wall->axis.X() + wall->axis.Y() + wall->axis.Z() > 0.0 ? wall->axis : wall->axis.Reversed();
    const Extent reach = ExtentAlong(cover, away);
    const gp_Pnt start = wall->center.Translated(gp_Vec(away) * (reach.low - Along(away, wall->center)));
    const TopoDS_Edge ring = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(start, away), wall->radius)).Edge();
    PrismStep step;
    step.op = kernel::BooleanOp::Cut;
    step.direction = away;
    step.length = reach.Length();
    step.through = true;
    step.profile = BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(ring).Wire(), true).Face();
    const TopoDS_Shape cutter = Extruded(step.profile, away, step.length);
    const TopoDS_Shape common = Common(cover, cutter), kept = Common(part, cutter);
    if (common.IsNull() || kept.IsNull() || !CloseTo(VolumeOf(common), VolumeOf(piece), 1.0e-5) || VolumeOf(kept) > 1.0e-5 * VolumeOf(piece)) {
        return std::nullopt;
    }
    return step;
}

/// Steps for one piece that is added to or cut from the cover.
std::vector<Step> ExplainPiece(const TopoDS_Shape& solid, kernel::BooleanOp op, const TopoDS_Shape& cover,
                               const TopoDS_Shape& part) {
    const TopoDS_Shape piece = Tidy(solid);
    if (piece.IsNull()) {
        return {};
    }
    const FaceGraph graph(piece);
    std::vector<Step> out;
    auto prisms = AsPrisms(piece, graph, 1);
    if (prisms.empty()) {
        if (auto turned = AsTurned(piece, graph)) {
            turned->op = op;
            out.push_back({*turned});
            return out;
        }
        if (auto tapered = AsTapered(graph)) {
            tapered->op = op;
            StartOnBody(*tapered, cover);
            out.push_back({std::move(*tapered)});
            return out;
        }
        if (auto round = op == kernel::BooleanOp::Cut ? AsRoundCut(piece, graph, cover, part) : std::nullopt) {
            out.push_back({std::move(*round)});
            return out;
        }
        // Where a plane meets a cone, the border is no curve that a sketch could give a size.
        const auto isPlain = [](const auto& edge) { return edge.type == GeomAbs_Line || edge.type == GeomAbs_Circle; };
        auto side = op == kernel::BooleanOp::Cut ? AsFlatSide(piece, graph, cover) : std::nullopt;
        if (side && !std::all_of(graph.edges.begin(), graph.edges.end(), isPlain)) {
            out.push_back({std::move(*side)});
            return out;
        }
        if (auto longer = AsLongerPrism(piece, graph, op, part)) {
            out.push_back({std::move(*longer)});
            return out;
        }
        if (side) {
            out.push_back({std::move(*side)});
            return out;
        }
        prisms = AsPrisms(piece, graph, 6);
    }
    for (auto& prism : prisms) {
        prism.op = op;
        StartOnBody(prism, cover);
        out.push_back({std::move(prism)});
    }
    return out;
}

/// A simple solid that the part could have been made from.
struct Cover {
    Step step;
    TopoDS_Shape solid;
    double misfit = 0.0; // How much its volume differs from that of the part
};

/// The axes that most of the round surface runs around.
std::vector<gp_Ax1> AxesOf(const FaceGraph& graph) {
    std::vector<std::pair<gp_Ax1, double>> found;
    for (const auto& face : graph.faces) {
        if (face.type != GeomAbs_Cylinder && face.type != GeomAbs_Cone && face.type != GeomAbs_Torus) {
            continue;
        }
        const auto same = std::find_if(found.begin(), found.end(), [&](const auto& known) {
            const gp_Vec along(known.first.Direction());
            return AreParallel(known.first.Direction(), face.axis) &&
                   gp_Vec(known.first.Location(), face.center).Crossed(along).Magnitude() < 1.0e-4;
        });
        if (same == found.end()) {
            found.emplace_back(gp_Ax1(face.center, face.axis), face.area);
        } else {
            same->second += face.area;
        }
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<gp_Ax1> out;
    for (std::size_t i = 0; i < std::min<std::size_t>(found.size(), 2); ++i) {
        out.push_back(found[i].first);
    }
    if (const auto axis = TurningAxisOf(graph); out.empty() && axis) {
        out.push_back(*axis);
    }
    return out;
}

/// Adds the prism over `profile`, unless it is known
void AddPrism(std::vector<Cover>& out, double volume, const TopoDS_Shape& profile, const gp_Dir& direction, double length) {
    if (profile.IsNull() || length < 1.0e-4) {
        return;
    }
    const double covered = AreaOf(profile) * length;
    const double level = Along(direction, *PointInside(TopoDS::Face(SubShapes(profile, TopAbs_FACE).FindKey(1))));
    for (const auto& known : out) {
        const PrismStep& other = std::get<PrismStep>(known.step.what);
        const double otherLevel =
            Along(direction, *PointInside(TopoDS::Face(SubShapes(other.profile, TopAbs_FACE).FindKey(1))));
        if (AreParallel(other.direction, direction) && CloseTo(AreaOf(other.profile), AreaOf(profile), 1.0e-6) &&
            std::abs(other.length - length) < 1.0e-5 &&
            (std::abs(otherLevel - level) < 1.0e-5 || std::abs(std::abs(otherLevel - level) - length) < 1.0e-5)) {
            return;
        }
    }
    Cover cover;
    PrismStep prism;
    prism.profile = profile;
    prism.direction = direction;
    prism.length = length;
    cover.step.what = prism;
    cover.solid = Extruded(profile, direction, length);
    cover.misfit = std::abs(covered - volume) / volume;
    if (!cover.solid.IsNull()) {
        out.push_back(std::move(cover));
    }
}

/// The prisms that start at a large flat face
void AddPrismsOfFaces(std::vector<Cover>& out, double volume, const TopoDS_Shape& part, const FaceGraph& graph) {
    for (const auto& direction : DirectionsOf(graph)) {
        const Extent whole = ExtentAlong(part, direction);
        double largest = 0.0;
        for (const auto& face : graph.faces) {
            if (RoleOf(face, direction) == Role::Cap) {
                largest = std::max(largest, face.area);
            }
        }
        for (const auto& face : graph.faces) {
            if (RoleOf(face, direction) != Role::Cap || face.area < 0.3 * largest) {
                continue;
            }
            // From this face through the material: to the far end, and to the first level where
            // the material may end.
            const gp_Dir into = face.normal.Reversed();
            const double level = Along(into, face.middle);
            const double end = into.Dot(direction) > 0.0 ? whole.high : -whole.low;
            double first = end - level;
            for (const auto& other : graph.faces) {
                if (other.type == GeomAbs_Plane && other.normal.Dot(into) > 1.0 - 1.0e-9) {
                    const double depth = Along(into, other.middle) - level;
                    if (depth > 1.0e-4) {
                        first = std::min(first, depth);
                    }
                }
            }
            BRepBuilderAPI_MakeFace outline(gp_Pln(face.middle, into), BRepTools::OuterWire(face.face), true);
            if (outline.IsDone()) {
                AddPrism(out, volume, outline.Face(), into, end - level);
                AddPrism(out, volume, outline.Face(), into, first);
            }
        }
    }
}

/// The block that the part could have been milled from
void AddBlock(std::vector<Cover>& out, double volume, const TopoDS_Shape& part, const FaceGraph& graph) {
    std::vector<gp_Dir> frame;
    for (const auto& d : DirectionsOf(graph)) {
        if (std::all_of(frame.begin(), frame.end(), [&](const auto& other) { return ArePerpendicular(other, d); })) {
            frame.push_back(d);
        }
    }
    if (frame.size() >= 2) {
        const gp_Dir up = frame[0];
        const gp_Dir right = frame[1];
        const gp_Dir back = up.Crossed(right);
        const Extent z = ExtentAlong(part, up);
        const Extent x = ExtentAlong(part, right);
        const Extent y = ExtentAlong(part, back);
        const gp_Pnt corner(up.XYZ() * z.low);
        const gp_Pln plane(gp_Ax3(corner, up, right));
        AddPrism(out, volume, BRepBuilderAPI_MakeFace(plane, x.low, x.high, y.low, y.high).Face(), up, z.Length());
    }
}

/// The bodies of revolution around the axes of the part
void AddTurned(std::vector<Cover>& out, double volume, const TopoDS_Shape& part, const FaceGraph& graph) {
    for (const auto& axis : AxesOf(graph)) {
        // Something may stick out at one angle, and be missing at another.
        for (const double angle : {0.7, 2.3, 4.4}) {
            const auto turned = TurnedProfile(part, axis, angle);
            if (!turned) {
                continue;
            }
            Cover cover;
            cover.solid = Try(TopoDS_Shape(), [&] { return BRepPrimAPI_MakeRevol(turned->profile, axis).Shape(); });
            cover.misfit = std::abs(TurnedVolume(*turned) - volume) / volume;
            cover.step.what = *turned;
            const bool known = std::any_of(out.begin(), out.end(), [&](const auto& other) {
                return std::holds_alternative<TurnStep>(other.step.what) && CloseTo(other.misfit, cover.misfit, 1.0e-6);
            });
            if (!cover.solid.IsNull() && cover.misfit < 0.5 && !known) {
                out.push_back(std::move(cover));
            }
        }
    }
}

std::vector<Cover> CoversOf(const TopoDS_Shape& part, const FaceGraph& graph) {
    std::vector<Cover> out;
    const double volume = VolumeOf(part);
    AddPrismsOfFaces(out, volume, part, graph);
    AddBlock(out, volume, part, graph);
    AddTurned(out, volume, part, graph);
    for (const auto& sweep : SweepsIn(graph)) {
        Cover cover;
        cover.solid = SolidOf(sweep);
        cover.step.what = sweep;
        if (!cover.solid.IsNull()) {
            cover.misfit = std::abs(VolumeOf(cover.solid) - volume) / volume;
            out.push_back(std::move(cover));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.misfit < b.misfit; });
    if (out.size() > kMostCovers) {
        out.resize(kMostCovers);
    }
    return out;
}

struct Explanation {
    std::vector<Step> steps; // empty when there is none
    double cost = 1.0e9;
};

Explanation ExplainFrom(const Cover& cover, const TopoDS_Shape& part, double volume, double bestCost,
                        const Deadline& deadline) {
    const TopoDS_Shape missing = Cut(part, cover.solid);
    const TopoDS_Shape surplus = Cut(cover.solid, part);
    if (missing.IsNull() || surplus.IsNull()) {
        return {};
    }
    std::vector<Step> added;
    std::vector<Step> removed;
    double cutAway = 0.0;
    double change = 0.0;
    for (const auto op : {kernel::BooleanOp::Fuse, kernel::BooleanOp::Cut}) {
        const bool cut = op == kernel::BooleanOp::Cut;
        std::vector<TopoDS_Shape> pieces;
        for (const auto& solid : SolidsIn(cut ? surplus : missing)) {
            const double size = VolumeOf(solid);
            if (size > 1.0e-7 * volume) {
                pieces.push_back(solid);
                change += cut ? -size : size;
                cutAway += cut ? size : 0.0;
            }
        }
        if (pieces.size() > kMostPieces || (static_cast<double>(pieces.size()) > bestCost && pieces.size() > 6)) {
            return {};
        }
        for (const auto& piece : pieces) {
            if (deadline.Passed()) {
                return {};
            }
            // A longer prism may have covered several pieces at once.
            const auto& before = cut ? removed : added;
            if (std::any_of(before.begin(), before.end(), [&](const Step& step) {
                    const auto* prism = std::get_if<PrismStep>(&step.what);
                    return prism != nullptr && IsWithin(piece, SolidOf(*prism),
                                                        1.0e-6 * VolumeOf(piece));
                })) {
                continue;
            }
            auto steps = Try(std::vector<Step>(), [&] { return ExplainPiece(piece, op, cover.solid, part); });
            if (steps.empty()) {
                return {};
            }
            std::move(steps.begin(), steps.end(), std::back_inserter(cut ? removed : added));
        }
    }
    const double start = VolumeOf(cover.solid);
    // Where two round faces cross, the border between them is not exact.
    if (!CloseTo(start + change, volume, 1.0e-6) && std::abs(start + change - volume) > 3.0e-5 * AreaOf(part)) {
        return {};
    }
    JoinPrisms(added);
    JoinPrisms(removed);
    Explanation out;
    out.steps.push_back(cover.step);
    std::move(added.begin(), added.end(), std::back_inserter(out.steps));
    std::move(removed.begin(), removed.end(), std::back_inserter(out.steps));
    // Nobody starts from a block and then cuts most of it away, if there is another way.
    out.cost = static_cast<double>(out.steps.size()) + 1.5 * cutAway / volume;
    return out;
}

} // namespace

std::vector<Step> ExplainBase(const TopoDS_Shape& part, const Deadline& deadline) {
    return Try(std::vector<Step>(), [&]() -> std::vector<Step> {
        const FaceGraph graph(part);
        const double volume = VolumeOf(part);
        if (auto single = AsPrisms(part, graph, 1); !single.empty()) {
            return {{single.front(), volume}};
        }
        if (auto turned = AsTurned(part, graph)) {
            return {{*turned, volume}};
        }
        if (auto layers = ExplainLayers(graph, deadline); !layers.empty()) {
            return layers;
        }
        Explanation best;
        for (const auto& cover : CoversOf(part, graph)) {
            if (deadline.Passed()) {
                break;
            }
            auto found = Try(Explanation(), [&] { return ExplainFrom(cover, part, volume, best.cost, deadline); });
            if (!found.steps.empty() && found.cost < best.cost) {
                best = std::move(found);
            }
            if (best.cost < 2.5) {
                break;
            }
        }
        return best.steps;
    });
}

} // namespace spark3d::recognition
