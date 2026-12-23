#include "spark3d/kernel/bridge_curve.hpp"

#include "solid_helpers.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <Geom_BezierCurve.hxx>
#include <NCollection_Array1.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <vector>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;

/// The first derivatives of a line where a bridge leaves it, for a point that moves with speed 1.
struct Leaving {
    gp_Pnt at;
    std::vector<gp_Vec> derivatives;
};

/// Null when the shape is not one line.
TopoDS_Wire WireOf(const Shape& line) {
    if (line.IsNull()) {
        return {};
    }
    const ShapeMap wires = SubShapes(UnwrapShape(line), TopAbs_WIRE);
    return wires.Extent() == 1 ? TopoDS::Wire(wires.FindKey(1)) : TopoDS_Wire();
}

double ParameterAt(const BRepAdaptor_CompCurve& curve, double part) {
    const double first = curve.FirstParameter();
    if (part <= 0.0 || part >= 1.0) {
        return part <= 0.0 ? first : curve.LastParameter();
    }
    const GCPnts_AbscissaPoint place(1.0e-7, curve, GCPnts_AbscissaPoint::Length(curve, 1.0e-7) * part, first);
    return place.IsDone() ? place.Parameter() : first + part * (curve.LastParameter() - first);
}

Result<Leaving> LeavingAt(const BridgeEnd& end) {
    using Found = Result<Leaving>;
    const TopoDS_Wire wire = WireOf(end.line);
    if (wire.IsNull()) {
        return Found::Failure("Each side of the bridge needs one line without branches");
    }
    const BRepAdaptor_CompCurve curve(wire);
    Leaving leaving;
    gp_Vec d1;
    gp_Vec d2;
    gp_Vec d3;
    curve.D3(ParameterAt(curve, end.at), leaving.at, d1, d2, d3);
    const double speed = d1.Magnitude();
    if (speed < 1.0e-9) {
        return Found::Failure("The line has no direction there. Take another place on it");
    }
    // From the parameter of the curve to its length
    const gp_Vec way = d1 / speed;
    const gp_Vec bend = (d2 - way * d2.Dot(way)) / (speed * speed);
    gp_Vec change = (d3 - bend * (3.0 * speed * d2.Dot(way))) / (speed * speed * speed);
    change += way * (-bend.SquareMagnitude() - change.Dot(way));
    const double sense = (end.at > 0.5) != end.turned ? 1.0 : -1.0;
    leaving.derivatives = {way * sense, bend, change * sense};
    leaving.derivatives.resize(static_cast<std::size_t>(end.smoothness));
    return Found::Success(std::move(leaving));
}

/// The poles of a curve of this degree next to one of its ends.
std::vector<gp_Pnt> PolesNear(const Leaving& end, int degree, double speed) {
    std::vector<gp_Vec> steps; // The differences between the poles, then the differences of those, and so on
    double factor = 1.0;
    for (std::size_t k = 0; k < end.derivatives.size(); ++k) {
        factor *= speed / (degree - static_cast<int>(k));
        steps.push_back(end.derivatives[k] * factor);
    }
    std::vector<gp_Pnt> poles{end.at};
    for (std::size_t i = 1; i <= steps.size(); ++i) {
        gp_Vec offset;
        double choose = 1.0;
        for (std::size_t k = 1; k <= i; ++k) {
            choose *= static_cast<double>(i - k + 1) / static_cast<double>(k);
            offset += steps[k - 1] * choose;
        }
        poles.push_back(end.at.Translated(offset));
    }
    return poles;
}

} // namespace

Out BridgeCurve(const BridgeEnd& from, const BridgeEnd& to) {
    constexpr const char* kFailure = "The bridge could not be built. Try another tension or less smoothness";
    return Guarded(kFailure, [&]() -> Out {
        for (const auto* end : {&from, &to}) {
            if (!(end->tension >= 0.05 && end->tension <= 5.0)) {
                return Out::Failure("The tension must be between 0.05 and 5");
            }
            if (!(end->at >= 0.0 && end->at <= 1.0)) {
                return Out::Failure("The bridge must start and end on the lines");
            }
        }
        const auto a = LeavingAt(from);
        const auto b = LeavingAt(to);
        if (!a || !b) {
            return Out::Failure(a ? b.error : a.error);
        }
        const double distance = a.value.at.Distance(b.value.at);
        if (distance < 1.0e-4) {
            return Out::Failure("The two places lie on each other, so there is nothing to bridge");
        }
        const int degree = static_cast<int>(from.smoothness) + static_cast<int>(to.smoothness) + 1;
        auto poles = PolesNear(a.value, degree, distance * from.tension);
        const auto rest = PolesNear(b.value, degree, distance * to.tension);
        poles.insert(poles.end(), rest.rbegin(), rest.rend());
        NCollection_Array1<gp_Pnt> all(1, static_cast<int>(poles.size()));
        for (std::size_t i = 0; i < poles.size(); ++i) {
            all.SetValue(static_cast<int>(i) + 1, poles[i]);
        }
        const Handle(Geom_BezierCurve) curve = new Geom_BezierCurve(all);
        constexpr int kLook = 200;
        for (int i = 0; i <= kLook; ++i) {
            if (curve->DN(static_cast<double>(i) / kLook, 1).Magnitude() < 1.0e-3 * distance) {
                return Out::Failure("The bridge would get a sharp point. Try another tension or less smoothness");
            }
        }
        BRepBuilderAPI_MakeEdge edge(curve);
        if (!edge.IsDone()) {
            return Out::Failure(kFailure);
        }
        return Out::Success(WrapShape(BRepBuilderAPI_MakeWire(edge.Edge()).Wire()));
    });
}

Out EdgeAsLine(const Shape& body, int edge) {
    return Guarded("Edge not found", [&]() -> Out {
        const ShapeMap all = SubShapes(UnwrapShape(body), TopAbs_EDGE);
        if (edge < 0 || edge >= all.Extent() || BRep_Tool::Degenerated(TopoDS::Edge(all.FindKey(edge + 1)))) {
            return Out::Failure("Edge not found");
        }
        const TopoDS_Edge found = TopoDS::Edge(all.FindKey(edge + 1).Oriented(TopAbs_FORWARD));
        return Out::Success(WrapShape(BRepBuilderAPI_MakeWire(found).Wire()));
    });
}

Result<Vec3> PointOnLine(const Shape& line, double at) {
    using Point = Result<Vec3>;
    return Guarded("The point could not be found", [&]() -> Point {
        const TopoDS_Wire wire = WireOf(line);
        if (wire.IsNull()) {
            return Point::Failure("This is not one line");
        }
        const BRepAdaptor_CompCurve curve(wire);
        const gp_Pnt p = curve.Value(ParameterAt(curve, at));
        return Point::Success({p.X(), p.Y(), p.Z()});
    });
}

} // namespace spark3d::kernel
