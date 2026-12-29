#include "spark3d/kernel/print_features.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::kernel {

namespace {

using print::Out;
using print::Place;
using Change = Result<BodyChange>;
using std::numbers::pi;

/// So that the old face is gone, and the tool never has to share a strip of it with the tips.
constexpr double kBelowFace = 0.01;

/// The grip as numbers. Heights run along the axis from 0 to `length`.
struct Grip {
    double radius = 0.0;
    double length = 0.0;
    double depth = 0.0;
    int count = 0;          // Tips around the axis
    double halfStep = 0.0;  // From a tip to the groove beside it, as an angle
    double halfHeight = 0.0; // Of the diamonds. 0 for straight grooves
    double rise = 0.0;      // From the bottom of a groove to where its sides would meet over a tip
};

using Corners = std::vector<gp_Pnt>;

/// The part of a flat polygon between two heights. Polygons that share an edge get the same new corners on it.
Corners Between(Corners corners, double low, double high) {
    for (const auto& [limit, sign] : {std::pair(low, 1.0), std::pair(high, -1.0)}) {
        Corners kept;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const gp_Pnt &a = corners[i], &b = corners[(i + 1) % corners.size()];
            const bool isIn = sign * (a.Z() - limit) >= 0.0;
            if (isIn) {
                kept.push_back(a);
            }
            if (isIn != (sign * (b.Z() - limit) >= 0.0)) {
                const gp_Pnt &lower = a.Z() < b.Z() ? a : b, &upper = a.Z() < b.Z() ? b : a;
                const double t = (limit - lower.Z()) / (upper.Z() - lower.Z());
                kept.emplace_back(lower.X() + t * (upper.X() - lower.X()), lower.Y() + t * (upper.Y() - lower.Y()), limit);
            }
        }
        corners = std::move(kept);
    }
    return corners;
}

/// The five flat faces of a diamond around the X axis at height 0: its sides, and its tip.
std::vector<Corners> DiamondOf(const Grip& grip) {
    const double bottom = grip.radius - grip.depth, peak = bottom + grip.rise;
    const gp_Pnt apex(peak, 0.0, 0.0);
    const std::array nodes{gp_Pnt(bottom, 0.0, -grip.halfHeight),
                           gp_Pnt(bottom * std::cos(grip.halfStep), bottom * std::sin(grip.halfStep), 0.0),
                           gp_Pnt(bottom, 0.0, grip.halfHeight),
                           gp_Pnt(bottom * std::cos(grip.halfStep), -bottom * std::sin(grip.halfStep), 0.0)};
    // The tip is flat, so that its corners lie farther from the axis than its middle.
    const double top = grip.radius - kBelowFace;
    double level = top;
    for (int i = 0; i < 20; ++i) {
        const double aside = nodes[1].Y() * (peak - level) / (peak - nodes[1].X());
        level = std::sqrt(top * top - aside * aside);
    }
    std::array<gp_Pnt, 4> tip;
    for (std::size_t i = 0; i < 4; ++i) {
        tip[i] = apex.Translated(gp_Vec(apex, nodes[i]) * ((peak - level) / (peak - nodes[i].X())));
    }
    std::vector<Corners> faces{{tip.begin(), tip.end()}};
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t next = (i + 1) % 4;
        faces.push_back({nodes[i], nodes[next], tip[next], tip[i]});
    }
    return faces;
}

/// The height of one tip, so that no corner of a diamond comes close to an end of the grip.
double FirstTip(const Grip& grip, const std::vector<Corners>& diamond) {
    double best = 0.0, most = -1.0;
    for (int i = 0; i < 24; ++i) {
        const double start = grip.halfHeight * i / 24.0;
        double least = grip.halfHeight;
        for (const auto& corner : diamond.front()) {
            for (const double end : {0.0, grip.length}) {
                least = std::min({least, std::abs(std::remainder(end - start - corner.Z(), grip.halfHeight)),
                                  std::abs(std::remainder(end - start, grip.halfHeight))});
            }
        }
        if (least > most) {
            most = least;
            best = start;
        }
    }
    return best;
}

TopoDS_Wire Circle(double radius, double height) {
    const gp_Circ circle(gp_Ax2(gp_Pnt(0, 0, height), gp::DZ(), gp::DX()), radius);
    return BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(circle).Edge()).Wire();
}

/// A flat ring from the round face to the line of the grooves.
TopoDS_Face Ring(const Grip& grip, Corners line, double height) {
    std::ranges::sort(line, {}, [](const gp_Pnt& p) { return std::atan2(p.Y(), p.X()); });
    BRepBuilderAPI_MakePolygon inner;
    for (const auto& p : line) {
        inner.Add(p); // Leaves out a point that is there twice.
    }
    inner.Close();
    BRepBuilderAPI_MakeFace ring(gp_Pln(gp_Pnt(0, 0, height), gp::DZ()), Circle(grip.radius, height));
    ring.Add(TopoDS::Wire(inner.Wire().Reversed()));
    return ring.Face();
}

/// The space between the round face and grooves that cross.
Out CrossedGrooves(const Grip& grip) {
    BRepBuilderAPI_Sewing sewing(1.0e-6);
    Corners low, high;
    const auto diamond = DiamondOf(grip);
    const double first = FirstTip(grip, diamond);
    const int above = static_cast<int>(grip.length / grip.halfHeight) + 2;
    for (int row = -2; row <= above; ++row) {
        const double height = first + row * grip.halfHeight;
        for (int i = 0; i < grip.count; ++i) {
            const double angle = (2.0 * i + ((row & 1) != 0 ? 1.0 : 0.0)) * grip.halfStep;
            for (const auto& corners : diamond) {
                Corners placed;
                for (const auto& p : corners) {
                    placed.push_back(p.Rotated(gp::OZ(), angle).Translated(gp_Vec(0, 0, height)));
                }
                placed = Between(std::move(placed), 0.0, grip.length);
                if (placed.size() < 3) {
                    continue;
                }
                BRepBuilderAPI_MakePolygon outline;
                for (const auto& p : placed) {
                    outline.Add(p);
                    if (p.Z() == 0.0) {
                        low.push_back(p);
                    } else if (p.Z() == grip.length) {
                        high.push_back(p);
                    }
                }
                outline.Close();
                sewing.Add(BRepBuilderAPI_MakeFace(outline.Wire(), true).Face());
            }
        }
    }
    sewing.Add(Ring(grip, low, 0.0));
    sewing.Add(Ring(grip, high, grip.length));
    sewing.Add(BRepBuilderAPI_MakeFace(gp_Cylinder(gp_Ax3(gp::XOY()), grip.radius), 0.0, 2.0 * pi, 0.0, grip.length).Face());
    sewing.Perform();
    const ShapeMap shells = SubShapes(sewing.SewedShape(), TopAbs_SHELL);
    if (shells.Extent() != 1 || sewing.NbFreeEdges() > 0) {
        return Out::Failure("These grooves do not close. Try another pitch or angle");
    }
    TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells.FindKey(1))).Solid();
    BRepLib::OrientClosedSolid(solid);
    return Out::Success(WrapShape(solid));
}

/// The space between the round face and grooves along the axis.
Out StraightGrooves(const Grip& grip) {
    const double top = grip.radius - kBelowFace, bottom = grip.radius - grip.depth;
    const double half = grip.halfStep - grip.depth / grip.radius; // Of a tip
    Corners line;
    for (int i = 0; i < grip.count; ++i) {
        const double middle = 2.0 * i * grip.halfStep;
        for (const auto& [radius, angle] : {std::pair(top, middle - half), std::pair(top, middle + half), std::pair(bottom, middle + grip.halfStep)}) {
            line.emplace_back(radius * std::cos(angle), radius * std::sin(angle), 0.0);
        }
    }
    return KernelAdapter::Extrude(WrapShape(Ring(grip, line, 0.0)), {0, 0, 1}, grip.length);
}

std::string ProblemOf(const KnurlSpec& spec, const Grip& grip) {
    if (spec.diamond && (spec.angleDegrees < 5.0 || spec.angleDegrees > 60.0)) {
        return "The angle must be between 5 and 60 degrees";
    }
    if (spec.depth >= 0.5 * grip.radius) {
        return "The grooves are too deep for this face";
    }
    if (spec.depth > 0.95 * grip.rise || spec.depth <= 2.0 * kBelowFace) {
        return "The grooves must be deeper than 0.02 mm, and less than half as deep as they are far apart";
    }
    const double rows = spec.diamond ? std::max(1.0, grip.length / grip.halfHeight) : 1.0;
    if (grip.count * rows > kMostKnurlTips) {
        return "The grip would have too many tips. Enter a larger pitch";
    }
    return {};
}

} // namespace

Result<BodyChange> MakeKnurl(const Shape& body, const KnurlSpec& spec) {
    const auto face = DescribeCylinderFace(body, spec.face);
    if (!face || IsHoleWall(body, spec.face)) {
        return Change::Failure("Select the outside of a round face");
    }
    if (!(spec.pitch > 0.0) || !(spec.depth > 0.0)) {
        return Change::Failure("Enter a pitch and a depth above 0");
    }
    Grip grip;
    grip.radius = face.value.radius;
    grip.length = face.value.length;
    grip.depth = spec.depth;
    const double around = 2.0 * pi * grip.radius / spec.pitch;
    if (around > kMostKnurlTips) {
        return Change::Failure("The grip would have too many tips. Enter a larger pitch");
    }
    grip.count = std::max(6, static_cast<int>(std::lround(around)));
    grip.halfStep = pi / grip.count;
    grip.rise = grip.radius * grip.halfStep;
    if (spec.diamond) {
        const double angle = spec.angleDegrees * pi / 180.0;
        grip.halfHeight = grip.rise / std::tan(angle);
        grip.rise *= std::cos(angle);
    }
    if (const auto problem = ProblemOf(spec, grip); !problem.empty()) {
        return Change::Failure(problem);
    }
    return Guarded("The grooves could not be made", [&]() {
        const Vec3 along = face.value.axis.direction;
        const Place place = print::PlaceOf(face.value.axis, std::abs(along.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0});
        const Plane3 frame{face.value.axis.origin, along, {place.x.X(), place.x.Y(), place.x.Z()}};
        // What stands on the face would come loose.
        const auto skin = KernelAdapter::Boolean(WrapShape(print::Rod(place, grip.radius + 0.05, {0.0, grip.length})),
                                                 WrapShape(print::Rod(place, grip.radius, {0.0, grip.length})), BooleanOp::Cut);
        const auto outside = skin ? KernelAdapter::Boolean(body, skin.value, BooleanOp::Common) : skin;
        if (outside && print::VolumeOf(outside.value) > 1.0e-4) {
            return Change::Failure("Something stands on this face. Move the grip before it in the history");
        }
        const auto tool = spec.diamond ? CrossedGrooves(grip) : StraightGrooves(grip);
        const auto placed = tool ? PlaceOnFrame(tool.value, frame) : tool;
        return placed ? Change::Success({{}, placed.value, 0.0}) : Change::Failure(placed.error);
    });
}

} // namespace spark3d::kernel
