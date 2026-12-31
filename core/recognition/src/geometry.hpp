#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <functional>
#include <vector>

namespace spark3d::recognition {

using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

inline constexpr double kParallel = 1.0e-5; // Largest sine between directions that count as parallel

[[nodiscard]] kernel::Vec3 ToVec(const gp_Pnt& p);
[[nodiscard]] kernel::Vec3 ToVec(const gp_Dir& d);
[[nodiscard]] bool AreParallel(const gp_Dir& a, const gp_Dir& b);
[[nodiscard]] bool ArePerpendicular(const gp_Dir& a, const gp_Dir& b);
/// Where a point lies along a direction.
[[nodiscard]] double Along(const gp_Dir& direction, const gp_Pnt& p);

[[nodiscard]] ShapeMap SubShapes(const TopoDS_Shape& shape, TopAbs_ShapeEnum type);
[[nodiscard]] std::vector<TopoDS_Shape> SolidsIn(const TopoDS_Shape& shape);

/// The same solid on planes, cylinders, cones, spheres and tori where some program wrote splines of
/// the same shape. Returns the input when there are none, or when it doesn't work out.
[[nodiscard]] TopoDS_Shape WithPlainGeometry(const TopoDS_Shape& solid);

/// The same edge on a line, circle or ellipse where a section left a spline of the same shape.
[[nodiscard]] TopoDS_Edge WithPlainCurve(const TopoDS_Edge& edge);

/// A copy with split faces and edges joined. Null when the shape is no valid single solid.
[[nodiscard]] TopoDS_Shape Tidy(const TopoDS_Shape& shape);

[[nodiscard]] double VolumeOf(const TopoDS_Shape& shape);
[[nodiscard]] double AreaOf(const TopoDS_Shape& shape);
/// The length of the diagonal of the bounding box.
[[nodiscard]] double SizeOf(const TopoDS_Shape& shape);

struct Extent {
    double low = 0.0;
    double high = 0.0;
    [[nodiscard]] double Length() const { return high - low; }
};
[[nodiscard]] Extent ExtentAlong(const TopoDS_Shape& shape, const gp_Dir& direction);

/// Whether two solids are the same, going by volume, surface, center and moments of inertia.
/// `apart` is how much the volumes of measured solids may differ besides, in mm3.
[[nodiscard]] bool AreSame(const TopoDS_Shape& a, const TopoDS_Shape& b, double apart = 0.0);

/// The distance to the surface of a shape, also for a point inside.
[[nodiscard]] double DistanceToSurface(const gp_Pnt& p, const TopoDS_Shape& shape);

/// The same for many points. It only measures to the faces whose boxes are near enough.
class SurfaceDistance {
public:
    explicit SurfaceDistance(const TopoDS_Shape& shape);
    [[nodiscard]] double From(const gp_Pnt& p) const;

private:
    struct Boxed {
        TopoDS_Shape face;
        gp_Pnt low;
        gp_Pnt high;
    };
    std::vector<Boxed> faces_;
};

[[nodiscard]] gp_Pnt PointOn(const TopoDS_Edge& edge, double fraction);

/// While one of these lives, Fuse, Cut, Common and WithoutFaces on this thread give up as soon as `isOver` says so,
/// and return a null shape. On a solid with hundreds of faces, a single one can take a minute. `isOver` is also
/// asked from other threads.
class StopBooleans {
public:
    explicit StopBooleans(std::function<bool()> isOver);
    ~StopBooleans();
    StopBooleans(const StopBooleans&) = delete;
    StopBooleans& operator=(const StopBooleans&) = delete;

private:
    std::function<bool()> isOver_;
    const std::function<bool()>* before_;
};

// Null when the operation fails. The inputs stay as they are.
[[nodiscard]] TopoDS_Shape Fuse(const TopoDS_Shape& a, const TopoDS_Shape& b);
[[nodiscard]] TopoDS_Shape Cut(const TopoDS_Shape& a, const TopoDS_Shape& b);
/// What lies in both.
[[nodiscard]] TopoDS_Shape Common(const TopoDS_Shape& a, const TopoDS_Shape& b);
/// The part closed over where these faces were, or null when it can't be closed.
[[nodiscard]] TopoDS_Shape WithoutFaces(const TopoDS_Shape& part, const std::vector<int>& faces);
[[nodiscard]] TopoDS_Shape Extruded(const TopoDS_Shape& faces, const gp_Dir& direction, double length);

/// The flat faces where the plane through `at` cuts the solid.
[[nodiscard]] TopoDS_Shape SectionOf(const TopoDS_Shape& solid, const gp_Pnt& at, const gp_Dir& normal);
/// The part of a flat sheet that lies inside the solid.
[[nodiscard]] TopoDS_Shape SectionWith(const TopoDS_Shape& solid, const TopoDS_Face& sheet);

[[nodiscard]] TopoDS_Shape MakeGroup(const std::vector<TopoDS_Shape>& shapes);

/// Runs `action` and returns `fallback` when Open CASCADE throws.
template <typename Value, typename Action>
Value Try(const Value& fallback, const Action& action) {
    try {
        return action();
    } catch (const Standard_Failure&) {
        return fallback;
    }
}

} // namespace spark3d::recognition
