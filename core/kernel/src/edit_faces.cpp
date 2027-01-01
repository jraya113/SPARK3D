#include "spark3d/kernel/edit_faces.hpp"

#include "face_mover.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepBuilderAPI_Transform.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomProjLib.hxx>
#include <Geom_Plane.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Mat.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace spark3d::kernel::face_moves {

namespace {

void KeepNames(const TopoDS_Shape& body, TopologyHistory* history) {
    if (history == nullptr) {
        return;
    }
    *history = {};
    for (const auto& [type, names] : {std::pair{TopAbs_FACE, &history->faces}, std::pair{TopAbs_EDGE, &history->edges}}) {
        for (int i = 0; i < SubShapes(body, type).Extent(); ++i) {
            names->push_back({i}); // The new body has the same faces and edges in the same order.
        }
    }
}

} // namespace

gp_Trsf TrsfOf(const FaceMotion& motion) {
    gp_Trsf turn;
    if (std::abs(motion.angleDegrees) > 1.0e-12) {
        turn.SetRotation(gp_Ax1(ToPoint(motion.axis.origin), ToDirection(motion.axis.direction)), motion.angleDegrees * std::numbers::pi / 180.0);
    }
    gp_Trsf shift;
    shift.SetTranslation(ToVector(motion.shift));
    return shift * turn;
}

Foot FootOn(const SurfaceHandle& surface, const gp_Pnt& point) {
    ShapeAnalysis_Surface finder(surface);
    const gp_Pnt2d uv = finder.ValueOfUV(point, 1.0e-9);
    Foot out;
    gp_Vec alongV;
    surface->D1(uv.X(), uv.Y(), out.at, out.alongU, alongV);
    out.normal = out.alongU.Crossed(alongV);
    if (out.normal.Magnitude() > 1.0e-12) {
        out.normal.Normalize();
    } else {
        out.normal = {};
    }
    return out;
}

gp_Vec SmallestShift(const std::vector<Limit>& limits) {
    gp_Mat sum;
    gp_XYZ right;
    for (const auto& limit : limits) {
        const gp_XYZ n = limit.normal.XYZ();
        for (int i = 1; i <= 3; ++i) {
            for (int j = 1; j <= 3; ++j) {
                sum(i, j) += n.Coord(i) * n.Coord(j);
            }
        }
        right += n * limit.distance;
    }
    // A little weight on the shift itself picks the smallest one where the limits leave a choice. Repeating
    // the step takes its influence away again.
    constexpr double kWeight = 1.0e-6;
    gp_Mat weighted = sum;
    for (int i = 1; i <= 3; ++i) {
        weighted(i, i) += kWeight;
    }
    weighted.Invert();
    gp_XYZ shift;
    for (int round = 0; round < 4; ++round) {
        gp_XYZ rest = right - shift.Multiplied(sum);
        shift += rest.Multiplied(weighted);
    }
    return gp_Vec(shift);
}

Mover::Mover(const TopoDS_Shape& body, std::span<const FaceMotion> motions)
    : body_(body), faces_(SubShapes(body, TopAbs_FACE)), edges_(SubShapes(body, TopAbs_EDGE)), corners_(SubShapes(body, TopAbs_VERTEX)) {
    ReadParts();
    for (const auto& motion : motions) {
        Start(motion);
    }
    FollowAlong();
}

std::optional<gp_Pnt> Mover::Settle(gp_Pnt point, const std::set<int>& faces, int seamOf,
                                           const std::vector<CurveHandle>& lines) const {
    for (int round = 0; round < 60; ++round) {
        std::vector<Limit> limits;
        double worst = 0.0;
        for (const int i : faces) {
            const auto& surface = patches_[static_cast<std::size_t>(i)].now;
            const Foot foot = FootOn(surface, point);
            const gp_Vec to(point, foot.at);
            worst = std::max(worst, to.Magnitude());
            gp_Vec normal = foot.normal;
            if (normal.Magnitude() < 0.5) {
                normal = to.Magnitude() > kExact ? to.Normalized() : gp_Vec(0, 0, 1);
            }
            limits.push_back({normal, to.Dot(normal)});
            if (i == seamOf) {
                double u1 = 0.0;
                double u2 = 0.0;
                double v1 = 0.0;
                double v2 = 0.0;
                surface->Bounds(u1, u2, v1, v2);
                ShapeAnalysis_Surface finder(surface);
                gp_Pnt start;
                gp_Vec across;
                gp_Vec along;
                surface->D1(u1, finder.ValueOfUV(point, 1.0e-9).Y(), start, across, along);
                if (across.Magnitude() > 1.0e-12) {
                    across.Normalize();
                    const double off = gp_Vec(point, start).Dot(across);
                    worst = std::max(worst, std::abs(off));
                    limits.push_back({across, off});
                }
            }
        }
        // Two smooth surfaces touch along a line, which says more than the surfaces do.
        for (const auto& line : lines) {
            const GeomAPI_ProjectPointOnCurve foot(point, line);
            if (foot.NbPoints() == 0) {
                continue;
            }
            gp_Pnt at;
            gp_Vec along;
            line->D1(foot.LowerDistanceParameter(), at, along);
            const gp_Ax2 across(at, gp_Dir(along));
            const gp_Vec to(point, at);
            worst = std::max(worst, to.Magnitude());
            for (const gp_Dir& way : {across.XDirection(), across.YDirection()}) {
                limits.push_back({gp_Vec(way), to.Dot(gp_Vec(way))});
            }
        }
        if (worst < 1.0e-9) {
            return point;
        }
        point.Translate(SmallestShift(limits));
    }
    double left = 0.0;
    for (const int i : faces) {
        left = std::max(left, point.Distance(FootOn(patches_[static_cast<std::size_t>(i)].now, point).at));
    }
    return left < 1.0e-6 ? std::optional(point) : std::nullopt;
}

void Mover::PutOn(TopoDS_Edge& edge, const TopoDS_Edge& old, const Patch& patch, const CurveHandle& curve, double from, double to, double tolerance,
           bool seam) const {
    if (occ::down_cast<Geom_Plane>(patch.now)) {
        return; // Not needed on a plane
    }
    const TopoDS_Face forward = TopoDS::Face(patch.face.Oriented(TopAbs_FORWARD)); // Tells the two sides of a seam apart
    const auto image = [&](const TopoDS_Edge& side) {
        double first = 0.0;
        double last = 0.0;
        const FlatCurveHandle before = BRep_Tool::CurveOnSurface(side, forward, first, last);
        double off = tolerance;
        FlatCurveHandle flat = GeomProjLib::Curve2d(curve, from, to, patch.now, off);
        if (flat.IsNull() || before.IsNull()) {
            throw Refused{kTooFar};
        }
        // The image may lie one turn away from where the outline of the face is.
        const gp_Pnt2d was = before->Value(0.5 * (first + last));
        const gp_Pnt2d is = flat->Value(0.5 * (from + to));
        gp_Vec2d by;
        if (patch.now->IsUPeriodic()) {
            by.SetX(patch.now->UPeriod() * std::round((was.X() - is.X()) / patch.now->UPeriod()));
        }
        if (patch.now->IsVPeriodic()) {
            by.SetY(patch.now->VPeriod() * std::round((was.Y() - is.Y()) / patch.now->VPeriod()));
        }
        if (by.Magnitude() > 1.0e-9) {
            flat = occ::down_cast<Geom2d_Curve>(flat->Translated(by));
        }
        return flat;
    };
    if (seam) {
        builder_.UpdateEdge(edge, image(old), image(TopoDS::Edge(old.Reversed())), patch.now, TopLoc_Location(), tolerance);
    } else {
        TopoDS_Edge here = old;
        for (TopExp_Explorer at(forward, TopAbs_EDGE); at.More(); at.Next()) {
            if (at.Current().IsSame(old)) {
                here = TopoDS::Edge(at.Current()); // Two faces on one surface have their images on either side of the edge.
                break;
            }
        }
        builder_.UpdateEdge(edge, image(here), patch.now, TopLoc_Location(), tolerance);
    }
}

} // namespace spark3d::kernel::face_moves

namespace spark3d::kernel {

using namespace face_moves;

Result<Shape> MoveFaces(const Shape& body, std::span<const FaceMotion> motions, TopologyHistory* history) {
    if (!body || motions.empty()) {
        return Result<Shape>::Failure("Select the faces to move");
    }
    try {
        const TopoDS_Shape& old = UnwrapShape(body);
        const TopoDS_Shape moved = Mover(old, motions).Run();
        if (moved.IsNull() || !BRepCheck_Analyzer(moved, true).IsValid()) {
            return Result<Shape>::Failure(kTooFar);
        }
        const auto out = WrapShape(moved);
        const auto volume = KernelAdapter::ComputeVolume(out);
        if (!volume || volume.value <= 0.0) {
            return Result<Shape>::Failure(kTooFar);
        }
        KeepNames(old, history);
        return Result<Shape>::Success(out);
    } catch (const Refused& refused) {
        return Result<Shape>::Failure(refused.why);
    } catch (const Standard_Failure&) {
        return Result<Shape>::Failure(kTooFar);
    }
}

Result<Shape> CopyFaces(const Shape& body, const std::vector<int>& faces, std::span<const FaceMotion> places, bool keep, TopologyHistory* history) {
    if (!body || faces.empty() || places.empty()) {
        return Result<Shape>::Failure("Select the faces of a hole, a pocket or a boss");
    }
    return Guarded("The faces cannot be put there", [&]() -> Result<Shape> {
        // Without the faces, the body closes over them. What it gains or loses there is the thing to copy.
        TopologyHistory closing;
        const auto closed = KernelAdapter::DeleteFaceAndHeal(body, faces, &closing);
        if (!closed) {
            return Result<Shape>::Failure("The body cannot close where these faces were. Select all faces of the hole, pocket or boss");
        }
        const auto hollow = KernelAdapter::Boolean(closed.value, body, BooleanOp::Cut);
        const auto raised = KernelAdapter::Boolean(body, closed.value, BooleanOp::Cut);
        const auto holds = [](const Result<Shape>& part) {
            const auto volume = part ? KernelAdapter::ComputeVolume(part.value) : Result<double>::Failure("");
            return volume && volume.value > 1.0e-6;
        };
        if (!holds(hollow) && !holds(raised)) {
            return Result<Shape>::Failure("These faces neither make a hole nor stand out from the body");
        }
        TopologyHistory steps;
        const auto join = [&](const TopologyHistory& next) {
            for (auto* names : {&steps.faces, &steps.edges}) {
                const auto& following = names == &steps.faces ? next.faces : next.edges;
                for (auto& images : *names) {
                    std::set<int> now;
                    for (const int image : images) {
                        if (image >= 0 && static_cast<std::size_t>(image) < following.size()) {
                            now.insert(following[static_cast<std::size_t>(image)].begin(), following[static_cast<std::size_t>(image)].end());
                        }
                    }
                    images.assign(now.begin(), now.end());
                }
            }
        };
        Shape now = keep ? body : closed.value;
        if (keep) {
            KeepNames(UnwrapShape(body), &steps);
        } else {
            steps = closing;
        }
        for (const auto& place : places) {
            const gp_Trsf by = TrsfOf(place);
            for (const bool fills : {true, false}) {
                const auto& part = fills ? raised : hollow;
                if (!holds(part)) {
                    continue;
                }
                const Shape copy = WrapShape(BRepBuilderAPI_Transform(UnwrapShape(part.value), by, true).Shape());
                TopologyHistory step;
                auto next = KernelAdapter::Boolean(now, copy, fills ? BooleanOp::Fuse : BooleanOp::Cut, &step);
                if (!next) {
                    return next;
                }
                now = next.value;
                join(step);
            }
        }
        if (history != nullptr) {
            *history = std::move(steps);
        }
        return Checked(UnwrapShape(now), "The faces cannot be put there");
    });
}

} // namespace spark3d::kernel
