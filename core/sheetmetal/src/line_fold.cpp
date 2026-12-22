#include "bend_roll.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::sheetmetal {

kernel::Result<SheetEdit> SheetMetalEngine::FoldAtLine(const kernel::Shape& sheet, const LineFoldSpec& spec) {
    using Out = kernel::Result<SheetEdit>;
    const TopoDS_Solid original = OnlySolid(kernel::OcctShape(sheet));
    if (original.IsNull()) {
        return Out::Failure("Only a body that is one solid piece can be folded");
    }
    if (spec.angleDeg <= 0.0 || spec.angleDeg > 180.0 || spec.radiusMm < 0.0) {
        return Out::Failure("The angle must be from 0 to 180 degrees and the bend radius not negative");
    }
    return Guarded("The sheet could not be folded", [&] {
        const TopoDS_Shape solid = BRepBuilderAPI_Copy(original).Shape();
        const ShapeMap faces = SubShapes(solid, TopAbs_FACE);
        if (spec.face < 0 || spec.face >= faces.Extent()) {
            return Out::Failure("Face not found");
        }
        const TopoDS_Face& face = TopoDS::Face(faces(spec.face + 1));
        const auto inside = PointInside(face);
        if (!inside || BRepAdaptor_Surface(face, false).GetType() != GeomAbs_Plane) {
            return Out::Failure("Select a flat face of the sheet");
        }
        const gp_Vec z(inside->normal);
        const auto onFace = [&](const kernel::Vec3& v) {
            const gp_Pnt p(v.x, v.y, v.z);
            return p.Translated(z * gp_Vec(p, inside->point).Dot(z));
        };
        const gp_Pnt from = onFace(spec.start);
        const gp_Pnt to = onFace(spec.end);
        if (from.Distance(to) < kLengthTolerance) {
            return Out::Failure("The fold line has no length on this face");
        }
        gp_Dir y(gp_Vec(from, to));
        if (!spec.otherSide) {
            y.Reverse(); // X points to the left of the line then.
        }

        RollSpec roll;
        roll.thickness = MaterialDepth(solid, inside->point, inside->normal.Reversed());
        roll.angle = spec.angleDeg * std::numbers::pi / 180.0;
        roll.innerRadius = std::max(spec.radiusMm, 0.01);
        roll.neutralRadius = roll.innerRadius + spec.kFactor * roll.thickness;
        roll.up = !spec.down;
        const double width = roll.angle * roll.neutralRadius;
        const double before = spec.line == FoldLine::Middle ? 0.5 * width : spec.line == FoldLine::End ? width : 0.0;
        const gp_Vec x = gp_Vec(y).Crossed(z);
        roll.frame = gp_Ax3(from.Translated(x * -before), inside->normal, gp_Dir(x));

        const double size = ReachOf(solid);
        const double t = roll.thickness;
        const gp_Vec yv(roll.frame.YDirection());
        const TopoDS_Shape zone =
            BRepPrimAPI_MakeBox(gp_Ax2(roll.frame.Location().Translated(yv * -size - z * t), inside->normal, gp_Dir(x)),
                                width, 2.0 * size, t)
                .Shape();
        const TopoDS_Shape strip = Overlap(solid, zone);
        const TopoDS_Shape rest = CutAway(solid, zone);
        if (strip.IsNull() || rest.IsNull()) {
            return Out::Failure("The sheet could not be divided at the fold line");
        }

        std::vector<TopoDS_Shape> parts;
        double area = 0.0;
        const ShapeMap stripFaces = SubShapes(strip, TopAbs_FACE);
        for (int i = 1; i <= stripFaces.Extent(); ++i) {
            const auto at = PointInside(TopoDS::Face(stripFaces(i)));
            if (!at || !at->normal.IsEqual(inside->normal, kAngleTolerance) ||
                std::abs(gp_Vec(inside->point, at->point).Dot(z)) > kLengthTolerance) {
                continue;
            }
            area += AreaOf(stripFaces(i));
            parts.push_back(RollFace(TopoDS::Face(stripFaces(i)), roll));
            if (parts.back().IsNull()) {
                return Out::Failure("The bend could not be made");
            }
        }
        if (parts.empty()) {
            return Out::Failure("The fold line does not cross the sheet");
        }
        if (std::abs(VolumeOf(strip) - area * t) > 1.0e-3 * area * t) {
            return Out::Failure("There is more than a plain sheet at the fold line, such as another flange or a "
                                "countersink");
        }

        // The pieces on the far side of the bend move, all others stay.
        const gp_Trsf move = MoveBehind(roll);
        bool anyMoved = false;
        bool anyStays = false;
        const ShapeMap solids = SubShapes(rest, TopAbs_SOLID);
        for (int i = 1; i <= solids.Extent(); ++i) {
            bool touchesStart = false;
            bool touchesEnd = false;
            const ShapeMap sides = SubShapes(solids(i), TopAbs_FACE);
            for (int f = 1; f <= sides.Extent(); ++f) {
                const auto at = PointInside(TopoDS::Face(sides(f)));
                if (!at || !at->normal.IsParallel(gp_Dir(x), kAngleTolerance)) {
                    continue;
                }
                const gp_Vec offset(roll.frame.Location(), at->point);
                const double height = offset.Dot(z);
                if (height > 0.0 || height < -t) {
                    continue;
                }
                const bool forward = gp_Vec(at->normal).Dot(x) > 0.0;
                touchesStart = touchesStart || (forward && std::abs(offset.Dot(x)) < kLengthTolerance);
                touchesEnd = touchesEnd || (!forward && std::abs(offset.Dot(x) - width) < kLengthTolerance);
            }
            if (touchesStart && touchesEnd) {
                return Out::Failure("The fold line must divide the sheet into two parts. Cut a rip or a relief first");
            }
            anyMoved = anyMoved || touchesEnd;
            anyStays = anyStays || touchesStart;
            parts.push_back(touchesEnd ? BRepBuilderAPI_Transform(solids(i), move, true).Shape() : solids(i));
        }
        if (!anyMoved || !anyStays) {
            return Out::Failure("The fold line must cross the sheet, with room for the bend on both sides");
        }

        double expected = 0.0;
        for (const auto& part : parts) {
            expected += VolumeOf(part);
        }
        const TopoDS_Shape folded = JoinAll(parts);
        kernel::Shape made = folded.IsNull() ? kernel::Shape() : kernel::FromOcctShape(folded);
        if (made.IsNull() || !kernel::KernelAdapter::Validate(made).isValid || OnlySolid(folded).IsNull()) {
            return Out::Failure("The folded pieces could not be joined");
        }
        if (VolumeOf(folded) < expected * (1.0 - 1.0e-6) - 1.0e-6) {
            return Out::Failure("The folded part would run into the rest of the sheet");
        }
        return Out::Success({made, TraceMoved(original, folded, {gp_Trsf(), move})});
    });
}

} // namespace spark3d::sheetmetal
