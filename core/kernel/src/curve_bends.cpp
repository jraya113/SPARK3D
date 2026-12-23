#include "spark3d/kernel/curve_bends.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_Array1.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spark3d::kernel {

Result<std::vector<BendRun>> FollowBends(const Shape& shape, const std::vector<int>& edges, int count) {
    using Out = Result<std::vector<BendRun>>;
    const TopoDS_Shape& whole = OcctShape(shape);
    if (whole.IsNull()) {
        return Out::Failure("There is no curve to examine");
    }
    return Guarded("The curve could not be examined", [&]() -> Out {
        const ShapeMap all = SubShapes(whole, TopAbs_EDGE);
        std::vector<int> chosen = edges;
        if (chosen.empty()) {
            chosen.resize(static_cast<std::size_t>(all.Extent()));
            std::iota(chosen.begin(), chosen.end(), 0);
        }
        std::vector<BendRun> runs;
        for (const int index : chosen) {
            if (index < 0 || index >= all.Extent()) {
                return Out::Failure("An edge is missing");
            }
            const TopoDS_Edge& edge = TopoDS::Edge(all(index + 1));
            if (BRep_Tool::Degenerated(edge)) {
                continue;
            }
            const BRepAdaptor_Curve curve(edge);
            const int pieces = curve.NbIntervals(GeomAbs_C2);
            NCollection_Array1<double> ends(1, pieces + 1);
            curve.Intervals(ends, GeomAbs_C2);
            const double length = ends(pieces + 1) - ends(1);
            for (int piece = 1; piece <= pieces; ++piece) {
                const double from = ends(piece);
                const double span = ends(piece + 1) - from;
                const int steps = std::max(2, static_cast<int>(std::lround(count * span / length)));
                BendRun run;
                for (int i = 0; i <= steps; ++i) {
                    // Just inside of the ends, where the bend is that of this piece
                    const double part = std::clamp(static_cast<double>(i) / steps, 1.0e-6, 1.0 - 1.0e-6);
                    gp_Pnt at;
                    gp_Vec speed;
                    gp_Vec change;
                    curve.D2(from + span * part, at, speed, change);
                    const double pace = speed.Magnitude();
                    if (pace < 1.0e-9) {
                        continue; // The curve stands still here, so it has no direction.
                    }
                    const gp_Vec along = speed / pace;
                    const gp_Vec across = (change - along * change.Dot(along)) / (pace * pace);
                    const double bend = across.Magnitude();
                    run.points.push_back({at.X(), at.Y(), at.Z()});
                    run.bends.push_back(bend > 1.0e-9 ? bend : 0.0);
                    run.toward.push_back(bend > 1.0e-9 ? Vec3{across.X() / bend, across.Y() / bend, across.Z() / bend} : Vec3{});
                }
                if (run.points.size() > 1) {
                    runs.push_back(std::move(run));
                }
            }
        }
        return runs.empty() ? Out::Failure("There is no curve to examine") : Out::Success(std::move(runs));
    });
}

} // namespace spark3d::kernel
