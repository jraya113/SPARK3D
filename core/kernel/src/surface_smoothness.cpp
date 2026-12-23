#include "spark3d/kernel/surface_smoothness.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "surface_jet.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr int kSteps = 24;
constexpr double kNoBend = 1.0e-6; // In 1/mm: a radius of a kilometer counts as flat

struct Border {
    int body = 0;
    int face = -1;
    int edge = -1;
    FaceBorder border;
    Bnd_Box box;
};

/// The worst along an edge.
struct Worst {
    double gap = 0.0;
    double angle = 0.0;
    double bend = 0.0;
    bool sameBend = true;
    bool sameChange = true;
};

/// Compares two faces at a point where they should meet.
void Compare(const FaceBorder::Point& a, const FaceBorder::Point& b, const SmoothnessLimits& limits, Worst& worst) {
    worst.gap = std::max(worst.gap, a.spot.at.Distance(b.spot.at));
    worst.angle = std::max(worst.angle, a.ahead.Angle(b.ahead.Reversed()));
    const auto one = a.spot.Follow(gp_Vec(a.ahead), {}, {});
    const auto two = b.spot.Follow(gp_Vec(b.ahead), {}, {});
    // Both leave their own face, so the second one runs the other way and its odd steps count negative.
    const double bend = (one[1] - two[1]).Magnitude();
    const double most = std::max(one[1].Magnitude(), two[1].Magnitude());
    worst.bend = std::max(worst.bend, bend);
    worst.sameBend = worst.sameBend && bend <= std::max(kNoBend, limits.bend * most);
    const double change = (one[2] + two[2]).Magnitude();
    const double mostChange = std::max({one[2].Magnitude(), two[2].Magnitude(), most * most});
    worst.sameChange = worst.sameChange && change <= std::max(kNoBend, limits.bend * mostChange);
}

void Grade(Seam& seam, const Worst& worst, const SmoothnessLimits& limits) {
    seam.gap = worst.gap;
    seam.angleDegrees = worst.angle * 180.0 / std::numbers::pi;
    seam.bendChange = worst.bend;
    if (seam.gap > limits.gap) {
        return;
    }
    if (seam.angleDegrees > limits.angleDegrees) {
        seam.smoothness = Smoothness::Touching;
    } else if (!worst.sameBend) {
        seam.smoothness = Smoothness::Tangent;
    } else {
        seam.smoothness = worst.sameChange ? Smoothness::Flowing : Smoothness::Curvature;
    }
}

Vec3 ToVec3(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// The part of `a` that lies beside `b`, when most of its points or most of the points of `b` do.
std::optional<Seam> NearSeam(const Border& a, const Border& b, const SmoothnessLimits& limits) {
    double first = 0.0;
    double last = 0.0;
    const occ::handle<Geom_Curve> line = BRep_Tool::Curve(b.border.edge, first, last);
    if (line.IsNull()) {
        return std::nullopt;
    }
    Seam seam{a.body, a.face, a.edge, b.body, b.face, 0.0, 0.0, 0.0, {}, {}};
    Worst worst;
    for (int i = 0; i <= kSteps; ++i) {
        const auto here = a.border.At(a.border.first + (a.border.last - a.border.first) * i / kSteps);
        if (!here) {
            continue;
        }
        const GeomAPI_ProjectPointOnCurve near(here->spot.at, line, first, last);
        double place = first;
        double distance = here->spot.at.Distance(line->Value(first));
        if (const double end = here->spot.at.Distance(line->Value(last)); end < distance) {
            distance = end;
            place = last;
        }
        if (near.NbPoints() > 0 && near.LowerDistance() < distance) {
            distance = near.LowerDistance();
            place = near.LowerDistanceParameter();
        }
        const auto there = distance <= limits.nearby ? b.border.At(place) : std::nullopt;
        if (!there) {
            continue;
        }
        Compare(*here, *there, limits, worst);
        seam.line.push_back(ToVec3(here->spot.at));
    }
    // Edges that only touch at an end are no neighbors.
    double length = 0.0;
    for (std::size_t i = 1; i < seam.line.size(); ++i) {
        length += ToPoint(seam.line[i - 1]).Distance(ToPoint(seam.line[i]));
    }
    if (seam.line.size() < 3 || length < 3.0 * limits.nearby) {
        return std::nullopt;
    }
    Grade(seam, worst, limits);
    return seam;
}

} // namespace

Result<std::vector<Seam>> CheckSmoothness(const std::vector<Shape>& bodies, const SmoothnessLimits& limits) {
    using Out = Result<std::vector<Seam>>;
    return Guarded("The edges could not be checked", [&]() -> Out {
        std::vector<Seam> seams;
        std::vector<Border> open;
        for (std::size_t body = 0; body < bodies.size(); ++body) {
            const TopoDS_Shape shape = bodies[body] ? UnwrapShape(bodies[body]) : TopoDS_Shape();
            const ShapeMap edges = SubShapes(shape, TopAbs_EDGE);
            const ShapeMap faces = SubShapes(shape, TopAbs_FACE);
            // Every edge with the faces beside it, in one pass
            std::vector<std::vector<FaceBorder>> beside(static_cast<std::size_t>(edges.Extent()));
            for (int f = 1; f <= faces.Extent(); ++f) {
                const ShapeMap own = SubShapes(faces(f), TopAbs_EDGE);
                for (int e = 1; e <= own.Extent(); ++e) {
                    const TopoDS_Edge edge = TopoDS::Edge(own(e));
                    if (BRep_Tool::IsClosed(edge, TopoDS::Face(faces(f)))) {
                        continue; // Where a round face meets itself
                    }
                    auto borders = BordersOf(faces(f), edge);
                    if (!borders.empty()) {
                        beside[static_cast<std::size_t>(edges.FindIndex(edge) - 1)].push_back(std::move(borders.front()));
                    }
                }
            }
            for (std::size_t e = 0; e < beside.size(); ++e) {
                const auto& sides = beside[e];
                const auto faceIndex = [&](const FaceBorder& side) { return faces.FindIndex(side.face) - 1; };
                if (sides.size() == 1) {
                    Border border{static_cast<int>(body), faceIndex(sides[0]), static_cast<int>(e), sides[0], {}};
                    BRepBndLib::Add(sides[0].edge, border.box, false);
                    border.box.Enlarge(limits.nearby);
                    open.push_back(std::move(border));
                }
                if (sides.size() != 2) {
                    continue;
                }
                Seam seam{static_cast<int>(body), faceIndex(sides[0]), static_cast<int>(e), static_cast<int>(body), faceIndex(sides[1]),
                          0.0, 0.0, 0.0, {}, {}};
                Worst worst;
                for (int i = 0; i <= kSteps; ++i) {
                    const double at = sides[0].first + (sides[0].last - sides[0].first) * i / kSteps;
                    const auto a = sides[0].At(at);
                    const auto b = sides[1].At(at);
                    if (a && b) {
                        Compare(*a, *b, limits, worst);
                        seam.line.push_back(ToVec3(a->spot.at));
                    }
                }
                if (seam.line.size() > 1) {
                    Grade(seam, worst, limits);
                    seams.push_back(std::move(seam));
                }
            }
        }
        for (std::size_t i = 0; i < open.size(); ++i) {
            for (std::size_t j = i + 1; j < open.size(); ++j) {
                if (open[i].box.IsOut(open[j].box)) {
                    continue;
                }
                // From the shorter edge, which lies beside the other one all along.
                const auto length = [](const Border& b) { return b.box.SquareExtent(); };
                const bool inOrder = length(open[i]) <= length(open[j]);
                if (auto seam = NearSeam(open[inOrder ? i : j], open[inOrder ? j : i], limits)) {
                    seams.push_back(std::move(*seam));
                }
            }
        }
        return Out::Success(std::move(seams));
    });
}

} // namespace spark3d::kernel
