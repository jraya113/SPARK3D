#include "sheet_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2d.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec2d.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;

constexpr double kSmallestRadius = 0.01;

/// One piece of a section, with a direction. An arc turns left when `turn` is positive.
struct Piece {
    gp_Pnt2d from;
    gp_Pnt2d to;
    gp_Pnt2d center;
    double turn = 0.0; // Radians. 0 is a line

    [[nodiscard]] bool IsLine() const { return turn == 0.0; }
    [[nodiscard]] double Radius() const { return center.Distance(from); }
    [[nodiscard]] double Length() const { return IsLine() ? from.Distance(to) : Radius() * std::abs(turn); }
    [[nodiscard]] gp_Vec2d Direction(bool atEnd) const {
        if (IsLine()) {
            return gp_Vec2d(from, to).Normalized();
        }
        const gp_Vec2d arm = gp_Vec2d(center, atEnd ? to : from).Normalized();
        return turn > 0.0 ? gp_Vec2d(-arm.Y(), arm.X()) : gp_Vec2d(arm.Y(), -arm.X());
    }
    [[nodiscard]] Piece Reversed() const { return {to, from, center, -turn}; }
    /// The same piece, `distance` mm to the left.
    [[nodiscard]] Piece Moved(double distance) const {
        const auto left = [&](const gp_Pnt2d& p, bool atEnd) {
            const gp_Vec2d d = Direction(atEnd);
            return p.Translated(gp_Vec2d(-d.Y(), d.X()) * distance);
        };
        return {left(from, false), left(to, true), center, turn};
    }
};

gp_Pnt2d Point(const kernel::Vec2& p) {
    return {p.u, p.v};
}

/// The curves in one row, end to end.
kernel::Result<std::vector<Piece>> Chain(const std::vector<ProfileCurve>& curves) {
    using Out = kernel::Result<std::vector<Piece>>;
    std::vector<Piece> open;
    for (const auto& curve : curves) {
        if (curve.kind == SketchCurveKind::Line) {
            open.push_back({Point(curve.points[0]), Point(curve.points[1]), {}, 0.0});
        } else if (curve.kind == SketchCurveKind::Arc) {
            Piece arc{Point(curve.points[1]), Point(curve.points[2]), Point(curve.points[0]), 0.0};
            const double turn = gp_Vec2d(arc.center, arc.from).Angle(gp_Vec2d(arc.center, arc.to));
            arc.turn = turn > 0.0 ? turn : turn + 2.0 * std::numbers::pi;
            open.push_back(arc);
        } else {
            return Out::Failure("The section can only have lines and arcs");
        }
    }
    std::erase_if(open, [](const Piece& p) { return p.Length() < kLengthTolerance; });
    if (open.empty()) {
        return Out::Failure("The sketch has no lines or arcs");
    }
    std::vector<Piece> chain{open.back()};
    open.pop_back();
    while (!open.empty()) {
        bool found = false;
        for (std::size_t i = 0; i < open.size() && !found; ++i) {
            for (const Piece& next : {open[i], open[i].Reversed()}) {
                if (next.from.Distance(chain.back().to) < kLengthTolerance) {
                    chain.push_back(next);
                    found = true;
                } else if (next.to.Distance(chain.front().from) < kLengthTolerance) {
                    chain.insert(chain.begin(), next);
                    found = true;
                }
                if (found) {
                    open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            }
        }
        if (!found) {
            return Out::Failure("The lines and arcs must join end to end in one open section");
        }
    }
    if (chain.size() > 1 && chain.front().from.Distance(chain.back().to) < kLengthTolerance) {
        return Out::Failure("The section is closed. Leave a gap, so that the sheet can be unfolded");
    }
    // As drawn: the first curve of the sketch runs from its start to its end.
    const auto& first = curves.front();
    const gp_Pnt2d start = Point(first.kind == SketchCurveKind::Arc ? first.points[1] : first.points[0]);
    const gp_Pnt2d end = Point(first.kind == SketchCurveKind::Arc ? first.points[2] : first.points[1]);
    const bool reversed = std::any_of(chain.begin(), chain.end(), [&](const Piece& p) {
        return p.from.Distance(end) < kLengthTolerance && p.to.Distance(start) < kLengthTolerance;
    });
    if (reversed) {
        std::reverse(chain.begin(), chain.end());
        std::transform(chain.begin(), chain.end(), chain.begin(), [](const Piece& p) { return p.Reversed(); });
    }
    return Out::Success(std::move(chain));
}

/// Puts an arc in the place of every sharp corner.
kernel::Result<std::vector<Piece>> RoundCorners(std::vector<Piece> chain, const ContourSpec& spec) {
    using Out = kernel::Result<std::vector<Piece>>;
    const double radius = std::max(spec.radiusMm, kSmallestRadius);
    std::vector<Piece> rounded{chain.front()};
    for (std::size_t i = 1; i < chain.size(); ++i) {
        Piece next = chain[i];
        Piece& before = rounded.back();
        const gp_Vec2d in = before.Direction(true);
        const gp_Vec2d out = next.Direction(false);
        const double turn = in.Angle(out);
        if (std::abs(turn) > kAngleTolerance) {
            if (!before.IsLine() || !next.IsLine()) {
                return Out::Failure("An arc must touch its neighbors smoothly. Make them tangent in the sketch");
            }
            if (std::abs(turn) > std::numbers::pi - kAngleTolerance) {
                return Out::Failure("Two lines of the section lie on each other");
            }
            const bool isInside = (turn > 0.0) == (spec.side == SheetSide::Left); // Of the sheet
            const double line = spec.side == SheetSide::Middle ? radius + 0.5 * spec.thicknessMm
                                : isInside                     ? radius + spec.thicknessMm
                                                               : radius;
            const double setback = line * std::tan(0.5 * std::abs(turn));
            if (before.Length() < setback + kLengthTolerance || next.Length() < setback + kLengthTolerance) {
                return Out::Failure("A line of the section is too short for its bends");
            }
            Piece bend;
            bend.from = before.to.Translated(in * -setback);
            bend.to = next.from.Translated(out * setback);
            const gp_Vec2d left(-in.Y(), in.X());
            bend.center = bend.from.Translated(left * (turn > 0.0 ? line : -line));
            bend.turn = turn;
            before.to = bend.from;
            next.from = bend.to;
            rounded.push_back(bend);
        }
        rounded.push_back(next);
    }
    return Out::Success(std::move(rounded));
}

} // namespace

kernel::Result<kernel::Shape> SheetMetalEngine::MakeContourFlange(
    const std::vector<ProfileCurve>& section, const kernel::Plane3& plane, const ContourSpec& spec) {
    using Out = kernel::Result<kernel::Shape>;
    if (spec.thicknessMm <= 0.0 || spec.widthMm <= 0.0 || spec.radiusMm < 0.0) {
        return Out::Failure("The thickness and the width must be positive, and the bend radius not negative");
    }
    auto chain = Chain(section);
    if (chain) {
        chain = RoundCorners(std::move(chain.value), spec);
    }
    if (!chain) {
        return Out::Failure(chain.error);
    }
    const double t = spec.thicknessMm;
    const double low = spec.side == SheetSide::Left ? 0.0 : spec.side == SheetSide::Right ? -t : -0.5 * t;
    for (const auto& piece : chain.value) {
        const double inner = piece.Radius() - (piece.turn > 0.0 ? low + t : -low);
        if (!piece.IsLine() && inner < 0.5 * kSmallestRadius) {
            return Out::Failure("An arc of the section is tighter than the thickness of the sheet");
        }
    }
    return Guarded("The contour flange could not be made", [&] {
        const gp_Vec normal(plane.normal.x, plane.normal.y, plane.normal.z);
        const gp_Vec x(plane.xDir.x, plane.xDir.y, plane.xDir.z);
        const gp_Vec y = normal.Crossed(x);
        const gp_Pnt origin(plane.origin.x, plane.origin.y, plane.origin.z);
        const gp_Vec start = normal * (spec.symmetric ? -0.5 * spec.widthMm : 0.0);
        const auto place = [&](const gp_Pnt2d& p) { return origin.Translated(start + x * p.X() + y * p.Y()); };
        const auto edgeOf = [&](const Piece& piece) {
            if (piece.IsLine()) {
                return BRepBuilderAPI_MakeEdge(place(piece.from), place(piece.to)).Edge();
            }
            const gp_Pnt2d middle = piece.from.Rotated(piece.center, 0.5 * piece.turn);
            return BRepBuilderAPI_MakeEdge(
                       GC_MakeArcOfCircle(place(piece.from), place(middle), place(piece.to)).Value())
                .Edge();
        };
        BRepBuilderAPI_MakeWire wire;
        for (const auto& piece : chain.value) {
            wire.Add(edgeOf(piece.Moved(low)));
        }
        const Piece& last = chain.value.back();
        const Piece& first = chain.value.front();
        wire.Add(BRepBuilderAPI_MakeEdge(place(last.Moved(low).to), place(last.Moved(low + t).to)).Edge());
        for (auto it = chain.value.rbegin(); it != chain.value.rend(); ++it) {
            wire.Add(edgeOf(it->Moved(low + t)));
        }
        wire.Add(BRepBuilderAPI_MakeEdge(place(first.Moved(low + t).from), place(first.Moved(low).from)).Edge());
        const double way = spec.flipped && !spec.symmetric ? -spec.widthMm : spec.widthMm;
        const TopoDS_Shape solid =
            BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), normal * way).Shape();
        kernel::Shape made = kernel::FromOcctShape(solid);
        if (!kernel::KernelAdapter::Validate(made).isValid) {
            return Out::Failure("The section runs into itself");
        }
        return Out::Success(std::move(made));
    });
}

} // namespace spark3d::sheetmetal
