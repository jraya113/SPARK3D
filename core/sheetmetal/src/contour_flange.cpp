#include "section_chain.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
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

constexpr double kSmallestRadius = 0.01;

/// What a sheet needs to follow a section.
struct SheetSection {
    double thicknessMm = 2.0;
    double radiusMm = 2.0;
    SheetSide side = SheetSide::Left;

    /// How far the material reaches to the left of the section, from here on by the thickness.
    [[nodiscard]] double Low() const {
        return side == SheetSide::Left ? 0.0 : side == SheetSide::Right ? -thicknessMm : -0.5 * thicknessMm;
    }
};

/// Puts an arc in the place of every sharp corner.
kernel::Result<std::vector<Piece>> RoundCorners(std::vector<Piece> chain, const SheetSection& spec) {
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

kernel::Result<std::vector<Piece>> Prepare(const std::vector<ProfileCurve>& section, const SheetSection& spec) {
    using Out = kernel::Result<std::vector<Piece>>;
    if (spec.thicknessMm <= 0.0 || spec.radiusMm < 0.0) {
        return Out::Failure("The thickness must be positive, and the bend radius not negative");
    }
    auto chain = Chain(section, false);
    if (chain) {
        chain = RoundCorners(std::move(chain.value), spec);
    }
    if (!chain) {
        return chain;
    }
    const double low = spec.Low();
    for (const auto& piece : chain.value) {
        const double inner = piece.Radius() - (piece.turn > 0.0 ? low + spec.thicknessMm : -low);
        if (!piece.IsLine() && inner < 0.5 * kSmallestRadius) {
            return Out::Failure("An arc of the section is tighter than the thickness of the sheet");
        }
    }
    return chain;
}

/// The cut through the sheet, `shift` mm along the normal of the plane.
TopoDS_Face ThickSection(const std::vector<Piece>& chain, const kernel::Plane3& plane, const SheetSection& spec,
                         double shift) {
    const gp_Vec normal(plane.normal.x, plane.normal.y, plane.normal.z);
    const gp_Vec x(plane.xDir.x, plane.xDir.y, plane.xDir.z);
    const gp_Vec y = normal.Crossed(x);
    const gp_Pnt origin = gp_Pnt(plane.origin.x, plane.origin.y, plane.origin.z).Translated(normal * shift);
    const auto place = [&](const gp_Pnt2d& p) { return origin.Translated(x * p.X() + y * p.Y()); };
    const auto edgeOf = [&](const Piece& piece) {
        if (piece.IsLine()) {
            return BRepBuilderAPI_MakeEdge(place(piece.from), place(piece.to)).Edge();
        }
        const gp_Pnt2d middle = piece.from.Rotated(piece.center, 0.5 * piece.turn);
        return BRepBuilderAPI_MakeEdge(
                   GC_MakeArcOfCircle(place(piece.from), place(middle), place(piece.to)).Value())
            .Edge();
    };
    const double low = spec.Low();
    const double high = low + spec.thicknessMm;
    BRepBuilderAPI_MakeWire wire;
    for (const auto& piece : chain) {
        wire.Add(edgeOf(piece.Moved(low)));
    }
    wire.Add(BRepBuilderAPI_MakeEdge(place(chain.back().Moved(low).to), place(chain.back().Moved(high).to)).Edge());
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        wire.Add(edgeOf(it->Moved(high)));
    }
    wire.Add(BRepBuilderAPI_MakeEdge(place(chain.front().Moved(high).from), place(chain.front().Moved(low).from)).Edge());
    return BRepBuilderAPI_MakeFace(wire.Wire(), true).Face();
}

kernel::Result<kernel::Shape> Checked(const TopoDS_Shape& solid) {
    using Out = kernel::Result<kernel::Shape>;
    kernel::Shape made = kernel::FromOcctShape(solid);
    if (!kernel::KernelAdapter::Validate(made).isValid) {
        return Out::Failure("The section runs into itself");
    }
    return Out::Success(std::move(made));
}

} // namespace

kernel::Result<kernel::Shape> SheetMetalEngine::MakeContourFlange(
    const std::vector<ProfileCurve>& section, const kernel::Plane3& plane, const ContourSpec& spec) {
    using Out = kernel::Result<kernel::Shape>;
    if (spec.widthMm <= 0.0) {
        return Out::Failure("The width must be positive");
    }
    const SheetSection sheet{spec.thicknessMm, spec.radiusMm, spec.side};
    return Guarded("The contour flange could not be made", [&] {
        const auto chain = Prepare(section, sheet);
        if (!chain) {
            return Out::Failure(chain.error);
        }
        const gp_Vec normal(plane.normal.x, plane.normal.y, plane.normal.z);
        const double way = spec.flipped && !spec.symmetric ? -spec.widthMm : spec.widthMm;
        return Checked(BRepPrimAPI_MakePrism(
                           ThickSection(chain.value, plane, sheet, spec.symmetric ? -0.5 * spec.widthMm : 0.0),
                           normal * way)
                           .Shape());
    });
}

kernel::Result<kernel::Shape> SheetMetalEngine::MakeContourRoll(
    const std::vector<ProfileCurve>& section, const kernel::Plane3& plane, const RollFlangeSpec& spec) {
    using Out = kernel::Result<kernel::Shape>;
    if (std::abs(spec.angleDeg) < 0.1 || std::abs(spec.angleDeg) > 359.0) {
        return Out::Failure("The angle must be between 0.1 and 359 degrees, so that the sheet stays open");
    }
    const gp_Vec normal(plane.normal.x, plane.normal.y, plane.normal.z);
    const gp_Vec along(spec.axis.direction.x, spec.axis.direction.y, spec.axis.direction.z);
    const gp_Pnt origin(plane.origin.x, plane.origin.y, plane.origin.z);
    const gp_Pnt onAxis(spec.axis.origin.x, spec.axis.origin.y, spec.axis.origin.z);
    if (along.Magnitude() < kLengthTolerance || std::abs(along.Normalized().Dot(normal)) > kAngleTolerance ||
        std::abs(gp_Vec(origin, onAxis).Dot(normal)) > kLengthTolerance) {
        return Out::Failure("The axis must lie in the plane of the sketch");
    }
    const SheetSection sheet{spec.thicknessMm, spec.radiusMm, spec.side};
    return Guarded("The contour roll could not be made", [&] {
        const auto chain = Prepare(section, sheet);
        if (!chain) {
            return Out::Failure(chain.error);
        }
        const TopoDS_Face face = ThickSection(chain.value, plane, sheet, 0.0);
        // The sheet needs some room around the axis.
        const gp_Vec across = normal.Crossed(along.Normalized());
        double low = HUGE_VAL;
        double high = -HUGE_VAL;
        const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
        for (int i = 1; i <= edges.Extent(); ++i) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(edges(i)));
            for (int step = 0; step <= 16; ++step) {
                const double at = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * step / 16.0;
                const double distance = gp_Vec(onAxis, curve.Value(at)).Dot(across);
                low = std::min(low, distance);
                high = std::max(high, distance);
            }
        }
        if (low < 0.5 * kSmallestRadius && high > -0.5 * kSmallestRadius) {
            return Out::Failure("The section must lie on one side of the axis, with room for the sheet");
        }
        return Checked(BRepPrimAPI_MakeRevol(face, gp_Ax1(onAxis, gp_Dir(along)), spec.angleDeg * std::numbers::pi / 180.0)
                           .Shape());
    });
}

} // namespace spark3d::sheetmetal
