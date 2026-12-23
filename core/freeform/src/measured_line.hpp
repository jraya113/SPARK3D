#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "subdivision.hpp"

#include <BRepAdaptor_CompCurve.hxx>

#include <vector>

class TopoDS_Shape;

namespace spark3d::freeform {

/// A line in space that is measured by its length.
class MeasuredLine {
public:
    /// `shape` is an edge, or a wire of edges that join up. Else the line has the length 0.
    explicit MeasuredLine(const TopoDS_Shape& shape);

    [[nodiscard]] double Length() const { return length_; }
    [[nodiscard]] bool IsClosed() const { return closed_; }
    /// `turns` counts the whole line as 1. It can go past the end of a closed one.
    [[nodiscard]] kernel::Vec3 PointAt(double turns) const;
    [[nodiscard]] kernel::Vec3 DirectionAt(double turns) const;
    /// Where the line has a sharp corner, from 0 to less than 1. The ends of an open line are none.
    [[nodiscard]] const std::vector<double>& Corners() const { return corners_; }

private:
    [[nodiscard]] double ParameterAt(double turns) const;

    BRepAdaptor_CompCurve curve_;
    double length_ = 0.0;
    bool closed_ = false;
    std::vector<double> corners_;
};

} // namespace spark3d::freeform
