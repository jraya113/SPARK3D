#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::kernel {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    friend bool operator==(const Vec3&, const Vec3&) = default;
};

struct Vec2 {
    double u = 0.0;
    double v = 0.0;

    friend bool operator==(const Vec2&, const Vec2&) = default;
};

struct Axis3 {
    Vec3 origin{};
    Vec3 direction{0.0, 0.0, 1.0};
};

struct Plane3 {
    Vec3 origin{};
    Vec3 normal{0.0, 0.0, 1.0};
    Vec3 xDir{1.0, 0.0, 0.0};

    friend bool operator==(const Plane3&, const Plane3&) = default;
};

struct BoundingBox {
    Vec3 min{};
    Vec3 max{};

    [[nodiscard]] double SizeX() const noexcept { return max.x - min.x; }
    [[nodiscard]] double SizeY() const noexcept { return max.y - min.y; }
    [[nodiscard]] double SizeZ() const noexcept { return max.z - min.z; }
};

enum class BooleanOp {
    Fuse,
    Cut,
    Common,
};

enum class HoleType {
    Simple,
    Counterbore,
    Countersink,
    Clearance,
};

struct HoleSpec {
    HoleType type = HoleType::Simple;
    Axis3 axis{};
    double diameter = 6.0;
    double depth = 10.0;
    double cboreDiameter = 11.0;
    double cboreDepth = 4.0;
    double csinkDiameter = 12.0;
    double csinkAngleDeg = 90.0;
    bool throughAll = false;
    std::string threadSpec; // e.g. "M6x1.0" or "1/4-20 UNC"
    bool modelThread = false;
    double pointAngleDeg = 0.0; // Tip angle of the drill. 0 leaves a flat bottom
    double taperDepth = 0.0; // Down to here, the hole gets narrower by 1 in 16, for a pipe thread
};

/// A body with walls.
struct HollowSpec {
    std::vector<int> openFaces;
    double inside = 0.0; // How far the walls go into the body, and how far out of it
    double outside = 0.0;
    std::vector<int> otherFaces; // Their walls have another thickness, on the side of the others
    double otherThickness = 0.0;
};

struct RibSpec {
    Vec3 start{};
    Vec3 end{};
    Vec3 extrudeDirection{0.0, 0.0, 1.0};
    double thickness = 3.0;
    double depth = 10.0;
};

struct DraftSpec {
    std::vector<int> faceIndices;
    Plane3 neutralPlane{};
    Vec3 pullDirection{0.0, 0.0, 1.0};
    double angleDegrees = 3.0;
    /// When not 0, the parts of the faces behind the neutral plane lean this much the other way, so that
    /// both sides get smaller away from the plane.
    double angleBehindDegrees = 0.0;
};

struct FilletSpec {
    std::vector<int> edgeIndices;
    double radius = 1.0;
    double endRadius = 0.0; // Where the edge ends. 0 keeps `radius` all along
    bool flipped = false;   // Swaps the two ends
    double middleRadius = 0.0; // At `middleAt`. 0 goes evenly from one end to the other
    double middleAt = 0.5;     // Between 0, where the edge starts, and 1
    bool isChord = false;      // `radius` is the straight width of the rounded face instead
    /// For the edges at the same places in `edgeIndices`, a plain radius of their own. 0 takes the values above.
    std::vector<double> ownRadii{};
};

struct ChamferSpec {
    std::vector<int> edgeIndices;
    double distance = 1.0;
    double secondDistance = 0.0; // On the other face. 0 means the same
    double angleDegrees = 0.0;   // When not 0, gives the cut on the other face instead
    bool flipped = false;        // Swaps the two faces
    double partLength = 0.0;     // Only this much of one straight edge. 0 is all of it
    double partStart = 0.0;      // Where that begins, from one end of the edge
    bool partFromEnd = false;    // From the other end
};

enum class FaceSurfaceType {
    Plane,
    Cylinder,
    Cone,
    Sphere,
    Torus,
    BSpline,
    Bezier,
    Other,
};

struct FaceInfo {
    int index = -1;
    FaceSurfaceType surfaceType = FaceSurfaceType::Other;
    Vec3 centroid{};
    Vec3 normal{};
    double area = 0.0;
    BoundingBox bounds{};
    /// Of a flat face, the center of what its outer border encloses. Unlike `centroid`, it stays where it is
    /// when a hole is cut into the face. The same as `centroid` for other faces.
    Vec3 center{};
};

/// A place on a face, and the direction out of the body there.
struct SurfacePlace {
    Vec3 at{};
    Vec3 normal{};
};

enum class EdgeCurveType {
    Line,
    Circle, // full circle or arc
    Other,
};

struct EdgeInfo {
    int index = -1;
    EdgeCurveType curveType = EdgeCurveType::Other;
    Vec3 midpoint{};
    Vec3 start{};
    Vec3 end{};
    bool closed = false; // start and end are the same point
    /// Circles and arcs only. The arc runs counter-clockwise around `axis` from start to end.
    Vec3 center{};
    Vec3 axis{};
    double radius = 0.0;
    double length = 0.0;
    BoundingBox bounds{};
};

/// Where the faces and edges of a shape went during one operation. `faces[i]` holds the indices
/// in the result that old face `i` became: empty if it is gone, several if it was split. Two old
/// faces with the same index were merged. Result faces that appear nowhere are new.
struct TopologyHistory {
    std::vector<std::vector<int>> faces;
    std::vector<std::vector<int>> edges;
};

struct ValidationReport {
    bool isValid = false;
    bool isNull = true;
    int solidCount = 0;
    int faceCount = 0;
    int edgeCount = 0;
    std::string message;
};

template <typename T>
struct Result {
    bool ok = false;
    T value{};
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }

    static Result<T> Success(T v) {
        Result<T> r;
        r.ok = true;
        r.value = std::move(v);
        return r;
    }

    static Result<T> Failure(std::string msg) {
        Result<T> r;
        r.ok = false;
        r.error = std::move(msg);
        return r;
    }
};

struct ShapeImpl;

/// Opaque immutable-by-convention handle to an Open CASCADE TopoDS_Shape.
/// Zero OCCT headers leak into callers of /core/kernel.
class Shape {
public:
    Shape() = default;
    explicit Shape(std::shared_ptr<const ShapeImpl> impl) noexcept;

    [[nodiscard]] bool IsNull() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept { return !IsNull(); }

    [[nodiscard]] const std::shared_ptr<const ShapeImpl>& Impl() const noexcept { return impl_; }

    /// Whether both are the same shape in memory. Two shapes that only look the same are not equal.
    friend bool operator==(const Shape&, const Shape&) = default;

private:
    std::shared_ptr<const ShapeImpl> impl_;
};

} // namespace spark3d::kernel
