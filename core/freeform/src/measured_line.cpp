#include "measured_line.hpp"

#include <BRepBuilderAPI_MakeWire.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <NCollection_Array1.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::freeform {

using kernel::Vec3;

namespace {

Vec3 FromXyz(const gp_XYZ& p) {
    return {p.X(), p.Y(), p.Z()};
}

} // namespace

MeasuredLine::MeasuredLine(const TopoDS_Shape& shape) {
    if (shape.IsNull()) {
        return;
    }
    TopoDS_Wire wire;
    if (shape.ShapeType() == TopAbs_WIRE) {
        wire = TopoDS::Wire(shape);
    } else {
        BRepBuilderAPI_MakeWire maker;
        for (TopExp_Explorer edges(shape, TopAbs_EDGE); edges.More(); edges.Next()) {
            maker.Add(TopoDS::Edge(edges.Current()));
        }
        if (!maker.IsDone()) {
            return;
        }
        wire = maker.Wire();
    }
    curve_.Initialize(wire, false);
    const double first = curve_.FirstParameter();
    const double last = curve_.LastParameter();
    length_ = GCPnts_AbscissaPoint::Length(curve_);
    if (length_ < 1.0e-9) {
        length_ = 0.0;
        return;
    }
    closed_ = curve_.Value(first).Distance(curve_.Value(last)) < 1.0e-6 * length_ + 1.0e-7;

    constexpr double kSharp = 10.0 * std::numbers::pi / 180.0;
    const double step = 1.0e-6 * (last - first);
    const auto direction = [&](double t) {
        gp_Pnt p;
        gp_Vec v;
        curve_.D1(t, p, v);
        return UnitOf(FromXyz(v.XYZ()));
    };
    const auto isSharp = [&](double before, double after) { return Dot(direction(before), direction(after)) < std::cos(kSharp); };
    if (closed_ && isSharp(last - step, first + step)) {
        corners_.push_back(0.0);
    }
    const int pieces = curve_.NbIntervals(GeomAbs_C1);
    NCollection_Array1<double> ends(1, pieces + 1);
    curve_.Intervals(ends, GeomAbs_C1);
    for (int i = 2; i <= pieces; ++i) {
        if (isSharp(ends(i) - step, ends(i) + step)) {
            corners_.push_back(GCPnts_AbscissaPoint::Length(curve_, first, ends(i)) / length_);
        }
    }
}

Vec3 MeasuredLine::PointAt(double turns) const {
    return FromXyz(curve_.Value(ParameterAt(turns)).XYZ());
}

Vec3 MeasuredLine::DirectionAt(double turns) const {
    gp_Pnt p;
    gp_Vec v;
    curve_.D1(ParameterAt(turns), p, v);
    return UnitOf(FromXyz(v.XYZ()));
}

double MeasuredLine::ParameterAt(double turns) const {
    turns = closed_ ? turns - std::floor(turns) : std::clamp(turns, 0.0, 1.0);
    if (turns < 1.0e-12) {
        return curve_.FirstParameter();
    }
    if (turns > 1.0 - 1.0e-12) {
        return curve_.LastParameter();
    }
    return GCPnts_AbscissaPoint(curve_, turns * length_, curve_.FirstParameter()).Parameter();
}

} // namespace spark3d::freeform
