#include "bend_roll.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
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

        OpenBend bend{roll, {}, -ReachOf(solid), ReachOf(solid)};
        const gp_Pnt corner =
            roll.frame.Location().Translated(gp_Vec(roll.frame.YDirection()) * bend.low - z * roll.thickness);
        bend.zone = BRepPrimAPI_MakeBox(gp_Ax2(corner, inside->normal, gp_Dir(x)), width, bend.high - bend.low,
                                        roll.thickness)
                        .Shape();
        return FoldBends(original, {bend}, std::nullopt);
    });
}

} // namespace spark3d::sheetmetal
