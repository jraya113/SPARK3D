#include "spark3d/kernel/tube_sweep.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <GeomConvert_CompCurveToBSplineCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BezierCurve.hxx>
#include <NCollection_Array1.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>

#include <cmath>

namespace spark3d::kernel {

Result<Shape> SweepTube(const std::vector<std::vector<CubicCurve>>& stretches, double outer, double inner) {
    using Out = Result<Shape>;
    if (stretches.empty() || stretches.front().empty() || outer <= 0.0 || inner >= outer) {
        return Out::Failure("SweepTube: nothing to sweep");
    }
    try {
        BRepBuilderAPI_MakeWire wire;
        for (const auto& stretch : stretches) {
            GeomConvert_CompCurveToBSplineCurve joined;
            for (const auto& curve : stretch) {
                NCollection_Array1<gp_Pnt> poles(1, 4);
                for (int i = 0; i < 4; ++i) {
                    const Vec3& p = curve[static_cast<std::size_t>(i)];
                    poles.SetValue(i + 1, gp_Pnt(p.x, p.y, p.z));
                }
                if (!joined.Add(new Geom_BezierCurve(poles), 1.0e-6)) {
                    return Out::Failure("SweepTube: the way has a gap");
                }
            }
            const Handle(Geom_BSplineCurve) curve = joined.BSplineCurve();
            for (int knot = curve->NbKnots() - 1; knot > 1; --knot) { // As smooth as the way really is
                curve->RemoveKnot(knot, 1, 1.0e-5);
            }
            wire.Add(BRepBuilderAPI_MakeEdge(curve));
        }
        if (!wire.IsDone()) {
            return Out::Failure("SweepTube: the way has a gap");
        }
        const CubicCurve& first = stretches.front().front();
        const gp_Dir along(first[1].x - first[0].x, first[1].y - first[0].y, first[1].z - first[0].z);
        const gp_Ax2 frame(gp_Pnt(first[0].x, first[0].y, first[0].z), along);
        const Plane3 plane{first[0], {along.X(), along.Y(), along.Z()},
                           {frame.XDirection().X(), frame.XDirection().Y(), frame.XDirection().Z()}};
        std::vector<ProfileCurve> circles{{SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * outer}};
        if (inner > 0.0) {
            circles.push_back({SketchCurveKind::Circle, {{0.0, 0.0}}, 0.5 * inner});
        }
        const auto ring = MakeProfileFaces(circles, plane);
        return ring ? KernelAdapter::Sweep(ring.value, WrapShape(TopoDS_Shape(wire.Wire()))) : ring;
    } catch (const Standard_Failure&) {
        return Out::Failure("SweepTube: the pipe could not be made");
    }
}

} // namespace spark3d::kernel
