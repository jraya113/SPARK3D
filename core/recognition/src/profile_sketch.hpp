#pragma once

#include "geometry.hpp"
#include "spark3d/document/sketch_data.hpp"

#include <gp_Ax1.hxx>

namespace spark3d::recognition {

/// A number without the rounding errors that files bring along.
[[nodiscard]] double Clean(double value);

/// Draws the outlines of flat faces and the marks for holes, and gives them dimensions from the
/// origin of the sketch.
class ProfileSketch {
public:
    explicit ProfileSketch(const kernel::Plane3& plane);

    void AddFaces(const TopoDS_Shape& faces);
    void AddMark(const gp_Pnt& at);
    /// Adds the curve of an edge and returns its ID. A construction curve bounds no area.
    int Draw(const TopoDS_Edge& edge, bool construction = false);
    /// Adds a construction line and returns its ID.
    int AddAxis(const gp_Ax1& axis, double length);

    /// The sketch with all relations and dimensions that fit it.
    [[nodiscard]] document::SketchData Finish() const;

private:
    [[nodiscard]] kernel::Vec2 InPlane(const gp_Pnt& p) const;
    int PointAt(const kernel::Vec2& at);
    int AddCurve(kernel::SketchCurveKind kind, std::vector<int> points, double radius = 0.0);
    int AddEdge(const TopoDS_Edge& edge);

    kernel::Plane3 plane_;
    document::SketchData data_;
    int axisU_ = 0; // Lines through the origin that dimensions start from
    int axisV_ = 0;
};

} // namespace spark3d::recognition
