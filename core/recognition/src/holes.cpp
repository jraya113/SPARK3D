#include "face_graph.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "steps.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <gp_Cone.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <set>

namespace spark3d::recognition {

namespace {

using kernel::HoleSpec;
using kernel::HoleType;
using kernel::KernelAdapter;

constexpr double kDegrees = 180.0 / std::numbers::pi;

/// A piece of the wall of a hole. Places are measured along the axis.
struct Segment {
    double from = 0.0;
    double to = 0.0;
    double radiusFrom = 0.0;
    double radiusTo = 0.0;
    [[nodiscard]] bool IsCylinder() const { return std::abs(radiusFrom - radiusTo) < 1.0e-6; }
    [[nodiscard]] double Length() const { return to - from; }
};

/// Everything that was drilled around one axis and is connected.
struct Bore {
    gp_Pnt origin; // On the axis
    gp_Dir axis;
    std::vector<Segment> segments; // In order, without gaps
    bool openAtStart = false;
    bool openAtEnd = false;
    std::vector<int> faces; // Everything to take away
};

/// One or two holes from the same bore, such as one with a recess at both ends.
struct Drilled {
    std::vector<HoleSpec> specs;
    std::vector<int> faces;
};

bool OnAxis(const gp_Pnt& p, const gp_Pnt& origin, const gp_Dir& axis) {
    return gp_Vec(origin, p).Crossed(gp_Vec(axis)).Magnitude() < 1.0e-5;
}

Extent ReachOf(const GraphFace& face, const FaceGraph& graph, const gp_Pnt& origin, const gp_Dir& axis) {
    Extent out;
    bool first = true;
    for (const int e : face.edges) {
        const BRepAdaptor_Curve curve(graph.Edge(e).edge);
        for (int i = 0; i <= 16; ++i) {
            const double t = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / 16.0;
            const double at = gp_Vec(origin, curve.Value(t)).Dot(gp_Vec(axis));
            out.low = first ? at : std::min(out.low, at);
            out.high = first ? at : std::max(out.high, at);
            first = false;
        }
    }
    return out;
}

/// Follows the wall of a hole from one of its cylinders to both ends.
std::optional<Bore> FollowBore(const FaceGraph& graph, int start) {
    Bore bore;
    bore.origin = graph.Face(start).center;
    bore.axis = graph.Face(start).axis;
    const auto isWall = [&](int f) {
        const GraphFace& face = graph.Face(f);
        return (face.type == GeomAbs_Cylinder || face.type == GeomAbs_Cone) && face.closed && face.concave &&
               AreParallel(face.axis, bore.axis) && OnAxis(face.center, bore.origin, bore.axis);
    };
    std::set<int> walls{start};
    std::set<int> floors; // Flat faces inside the hole: steps and the bottom
    std::vector<int> open{start};
    while (!open.empty()) {
        const int current = open.back();
        open.pop_back();
        for (const int e : graph.Face(current).edges) {
            const GraphEdge& edge = graph.Edge(e);
            const int next = edge.Other(current);
            if (isWall(next)) {
                if (walls.insert(next).second) {
                    open.push_back(next);
                }
                continue;
            }
            const GraphFace& face = graph.Face(next);
            if (face.type != GeomAbs_Plane || !AreParallel(face.normal, bore.axis)) {
                continue; // The mouth of the hole
            }
            // A step or bottom is bounded by nothing but walls of the hole.
            const bool inside = std::all_of(face.edges.begin(), face.edges.end(), [&](int around) {
                const int beside = graph.Edge(around).Other(next);
                return isWall(beside) && graph.Edge(around).closed;
            });
            if (!inside || face.edges.size() > 2) {
                continue;
            }
            // The outer edge must be the end of a wall, so that this is no ring around a mouth.
            double largest = 0.0;
            int outer = -1;
            for (const int around : face.edges) {
                if (graph.Edge(around).radius > largest) {
                    largest = graph.Edge(around).radius;
                    outer = graph.Edge(around).Other(next);
                }
            }
            const Extent wall = ReachOf(graph.Face(outer), graph, bore.origin, bore.axis);
            const double at = gp_Vec(bore.origin, face.middle).Dot(gp_Vec(bore.axis));
            const double side = at > 0.5 * (wall.low + wall.high) ? 1.0 : -1.0;
            if (face.normal.Dot(bore.axis) * side > 0.0 || !floors.insert(next).second) {
                continue;
            }
            for (const int around : face.edges) {
                const int beside = graph.Edge(around).Other(next);
                if (walls.insert(beside).second) {
                    open.push_back(beside);
                }
            }
        }
    }
    for (const int f : walls) {
        const GraphFace& face = graph.Face(f);
        const Extent reach = ReachOf(face, graph, bore.origin, bore.axis);
        Segment s{reach.low, reach.high, face.radius, face.radius};
        if (face.type == GeomAbs_Cone) {
            const gp_Cone cone = BRepAdaptor_Surface(face.face).Cone();
            const double apex = gp_Vec(bore.origin, cone.Apex()).Dot(gp_Vec(bore.axis));
            if (face.edges.size() == 1) {
                (apex > reach.low ? s.to : s.from) = apex; // The tip of the drill has no edge.
            }
            const double slope = std::abs(std::tan(cone.SemiAngle()));
            s.radiusFrom = std::abs(s.from - apex) * slope;
            s.radiusTo = std::abs(s.to - apex) * slope;
        }
        bore.segments.push_back(s);
        bore.faces.push_back(f);
    }
    bore.faces.insert(bore.faces.end(), floors.begin(), floors.end());
    std::sort(bore.segments.begin(), bore.segments.end(), [](const auto& a, const auto& b) { return a.from < b.from; });
    for (std::size_t i = 1; i < bore.segments.size(); ++i) {
        if (std::abs(bore.segments[i].from - bore.segments[i - 1].to) > 1.0e-4) {
            return std::nullopt;
        }
    }
    const double lowEnd = bore.segments.front().from;
    const double highEnd = bore.segments.back().to;
    const auto closedAt = [&](double end, double radius) {
        return radius < 1.0e-5 || std::any_of(floors.begin(), floors.end(), [&](int f) {
                   return graph.Face(f).edges.size() == 1 &&
                          std::abs(gp_Vec(bore.origin, graph.Face(f).middle).Dot(gp_Vec(bore.axis)) - end) < 1.0e-4;
               });
    };
    bore.openAtStart = !closedAt(lowEnd, bore.segments.front().radiusFrom);
    bore.openAtEnd = !closedAt(highEnd, bore.segments.back().radiusTo);
    if (!bore.openAtStart && !bore.openAtEnd) {
        return std::nullopt; // A cavity inside the body
    }
    return bore;
}

Bore Reversed(Bore bore) {
    bore.axis.Reverse();
    std::reverse(bore.segments.begin(), bore.segments.end());
    for (auto& s : bore.segments) {
        s = {-s.to, -s.from, s.radiusTo, s.radiusFrom};
    }
    std::swap(bore.openAtStart, bore.openAtEnd);
    return bore;
}

/// The holes to drill from the start of the bore down to `last`, which has the smallest radius.
/// `end` is where the full diameter of the last one ends.
std::optional<std::vector<HoleSpec>> SpecsFromStart(const Bore& bore, std::size_t last, bool through, double tipAngle) {
    const auto& all = bore.segments;
    const double start = all.front().from;
    HoleSpec main;
    main.axis = {ToVec(bore.origin.Translated(gp_Vec(bore.axis) * start)), ToVec(bore.axis)};
    main.diameter = 2.0 * all[last].radiusFrom;
    main.depth = all[last].to - start;
    main.throughAll = through;
    main.pointAngleDeg = tipAngle;
    std::vector<HoleSpec> out;
    std::size_t steps = last;
    if (last > 0) {
        const Segment& head = all[last - 1];
        if (head.IsCylinder()) {
            main.type = HoleType::Counterbore;
            main.cboreDiameter = 2.0 * head.radiusFrom;
            main.cboreDepth = head.to - start;
            --steps;
        } else if (last == 1 && std::abs(head.radiusTo - all[last].radiusFrom) < 1.0e-5 && head.radiusFrom > head.radiusTo) {
            main.type = HoleType::Countersink;
            main.csinkDiameter = 2.0 * head.radiusFrom;
            main.csinkAngleDeg = 2.0 * std::atan((head.radiusFrom - head.radiusTo) / head.Length()) * kDegrees;
            --steps;
        } else {
            return std::nullopt;
        }
    }
    for (std::size_t i = 0; i < steps; ++i) {
        const double below = i + 1 < all.size() ? all[i + 1].radiusFrom : 0.0;
        if (!all[i].IsCylinder() || all[i].radiusFrom < below) {
            return std::nullopt;
        }
        HoleSpec wide;
        wide.axis = main.axis;
        wide.diameter = 2.0 * all[i].radiusFrom;
        wide.depth = all[i].to - start;
        out.push_back(wide);
    }
    out.push_back(main);
    return out;
}

std::optional<Drilled> AsHoles(Bore bore) {
    if (!bore.openAtStart || (bore.openAtEnd && bore.segments.back().radiusTo > bore.segments.front().radiusFrom + 1.0e-6)) {
        bore = Reversed(std::move(bore));
    }
    const auto& all = bore.segments;
    std::size_t last = all.size();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].IsCylinder() && (last == all.size() || all[i].radiusFrom < all[last].radiusFrom - 1.0e-6)) {
            last = i;
        }
    }
    if (last == all.size()) {
        return std::nullopt;
    }
    Drilled out;
    out.faces = bore.faces;
    double tip = 0.0;
    if (!bore.openAtEnd) {
        if (last + 2 == all.size() && all.back().radiusTo < 1.0e-5 &&
            std::abs(all.back().radiusFrom - all[last].radiusTo) < 1.0e-5) {
            tip = 2.0 * std::atan(all.back().radiusFrom / all.back().Length()) * kDegrees;
        } else if (last + 1 != all.size()) {
            return std::nullopt; // Wider at the bottom, which no drill can make
        }
    }
    const auto specs = SpecsFromStart(bore, last, bore.openAtEnd, tip);
    if (!specs) {
        return std::nullopt;
    }
    out.specs = *specs;
    if (bore.openAtEnd && last + 1 < all.size()) {
        // The recess at the other end is a hole of its own.
        Bore back = Reversed(bore);
        back.segments.resize(all.size() - last);
        const bool countersunk = back.segments.size() == 2 && !back.segments[0].IsCylinder();
        const auto more = SpecsFromStart(back, back.segments.size() - 1, false, 0.0);
        if (!more) {
            return std::nullopt;
        }
        for (HoleSpec spec : *more) {
            if (spec.type == HoleType::Counterbore) { // Only the wide part is missing.
                spec.type = HoleType::Simple;
                spec.diameter = spec.cboreDiameter;
                spec.depth = spec.cboreDepth;
                out.specs.push_back(spec);
            } else if (countersunk) {
                spec.depth = back.segments.front().Length();
                out.specs.push_back(spec);
            } else {
                out.specs.push_back(spec);
            }
        }
    }
    return out;
}

bool Near(double a, double b) {
    return std::abs(a - b) <= 1.0e-5;
}

/// Whether one command can drill both.
bool SameKind(const HoleSpec& a, const HoleSpec& b) {
    const gp_Dir into(a.axis.direction.x, a.axis.direction.y, a.axis.direction.z);
    const gp_Dir other(b.axis.direction.x, b.axis.direction.y, b.axis.direction.z);
    const gp_Pnt p(a.axis.origin.x, a.axis.origin.y, a.axis.origin.z);
    const gp_Pnt q(b.axis.origin.x, b.axis.origin.y, b.axis.origin.z);
    if (a.type != b.type || a.throughAll != b.throughAll || !Near(a.diameter, b.diameter) ||
        (!a.throughAll && !Near(a.depth, b.depth)) || std::abs(a.pointAngleDeg - b.pointAngleDeg) > 1.0e-3 ||
        !AreParallel(into, other) || into.Dot(other) < 0.0 || !Near(Along(into, p), Along(into, q))) {
        return false;
    }
    switch (a.type) {
    case HoleType::Counterbore: return Near(a.cboreDiameter, b.cboreDiameter) && Near(a.cboreDepth, b.cboreDepth);
    case HoleType::Countersink:
        return Near(a.csinkDiameter, b.csinkDiameter) && std::abs(a.csinkAngleDeg - b.csinkAngleDeg) < 1.0e-3;
    default: return true;
    }
}

bool AreSamePlaces(const std::vector<Drilled>& a, const std::vector<Drilled>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Drilled& x, const Drilled& y) {
               const auto& p = x.specs.front().axis.origin;
               const auto& q = y.specs.front().axis.origin;
               return x.specs.size() == y.specs.size() && SameKind(x.specs.front(), y.specs.front()) && Near(p.x, q.x) &&
                      Near(p.y, q.y) && Near(p.z, q.z);
           });
}

std::optional<std::vector<Peeled>> TakeOff(const TopoDS_Shape& part, const std::vector<Drilled>& holes) {
    std::vector<int> faces;
    for (const auto& hole : holes) {
        faces.insert(faces.end(), hole.faces.begin(), hole.faces.end());
    }
    const auto healed = KernelAdapter::DeleteFaceAndHeal(kernel::FromOcctShape(part), faces);
    const TopoDS_Shape rest = healed ? Tidy(kernel::OcctShape(healed.value)) : TopoDS_Shape();
    if (rest.IsNull()) {
        return std::nullopt;
    }
    // Drilling to the end is what the designer meant, unless there is something behind the hole.
    for (const bool through : {true, false}) {
        std::vector<Peeled> out;
        TopoDS_Shape current = rest;
        bool anyThrough = false;
        for (std::size_t k = 0; k < holes.front().specs.size(); ++k) {
            HoleStep step{holes.front().specs[k], {}, gp_Dir(0.0, 0.0, 1.0)};
            anyThrough = anyThrough || step.spec.throughAll;
            step.spec.throughAll = step.spec.throughAll && through;
            const auto& into = step.spec.axis.direction;
            step.into = gp_Dir(into.x, into.y, into.z);
            std::vector<HoleSpec> specs;
            for (const auto& hole : holes) {
                HoleSpec spec = hole.specs[k];
                spec.throughAll = spec.throughAll && through;
                step.places.emplace_back(spec.axis.origin.x, spec.axis.origin.y, spec.axis.origin.z);
                specs.push_back(spec);
            }
            const auto drilled = KernelAdapter::MakeHoles(kernel::FromOcctShape(current), specs);
            if (!drilled) {
                return std::nullopt;
            }
            const TopoDS_Shape next = kernel::OcctShape(drilled.value);
            out.push_back({{step, VolumeOf(next), next}, current});
            current = next;
        }
        if (AreSame(part, current)) {
            std::reverse(out.begin(), out.end());
            return out;
        }
        if (!anyThrough) {
            break;
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<Peeled> PeelHoles(const TopoDS_Shape& part, const Deadline& deadline, double /*slack*/) {
    std::vector<Peeled> out;
    TopoDS_Shape current = part;
    std::vector<std::vector<Drilled>> failed;
    for (bool progress = true; progress && !deadline.Passed();) {
        progress = false;
        const FaceGraph graph(current);
        std::set<int> seen;
        std::vector<std::vector<Drilled>> groups;
        for (int f = 0; f < graph.Count(); ++f) {
            const GraphFace& face = graph.Face(f);
            if (face.type != GeomAbs_Cylinder || !face.closed || !face.concave || seen.contains(f)) {
                continue;
            }
            const auto bore = Try(std::optional<Bore>(), [&] { return FollowBore(graph, f); });
            if (!bore) {
                continue;
            }
            seen.insert(bore->faces.begin(), bore->faces.end());
            const auto hole = AsHoles(*bore);
            if (!hole) {
                continue;
            }
            const auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& g) {
                return g.front().specs.size() == hole->specs.size() &&
                       std::equal(hole->specs.begin(), hole->specs.end(), g.front().specs.begin(), SameKind);
            });
            if (group == groups.end()) {
                groups.push_back({*hole});
            } else {
                group->push_back(*hole);
            }
        }
        const auto accept = [&](std::optional<std::vector<Peeled>> found) {
            if (found) {
                current = found->back().rest;
                std::move(found->begin(), found->end(), std::back_inserter(out));
                progress = true;
            }
            return progress;
        };
        const auto attempt = [&](const std::vector<Drilled>& holes) {
            const bool before = std::any_of(failed.begin(), failed.end(), [&](const auto& f) { return AreSamePlaces(f, holes); });
            if (before || deadline.Passed()) {
                return false;
            }
            if (accept(Try(std::optional<std::vector<Peeled>>(), [&] { return TakeOff(current, holes); }))) {
                return true;
            }
            failed.push_back(holes); // Healing is slow, so it isn't tried twice.
            return false;
        };
        // The indices only hold until something changes, so each success starts over.
        for (const auto& group : groups) {
            if (attempt(group)) {
                break;
            }
        }
        for (std::size_t g = 0; g < groups.size() && !progress; ++g) {
            for (std::size_t i = 0; i < groups[g].size() && groups[g].size() > 1 && !attempt({groups[g][i]}); ++i) {
            }
        }
    }
    return out;
}

} // namespace spark3d::recognition
