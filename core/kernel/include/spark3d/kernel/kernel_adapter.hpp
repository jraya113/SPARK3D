#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::kernel {

/// Headless Open CASCADE (OCCT) adapter. Zero Qt or UI dependencies.
/// All operations wrap OCCT exceptions and return structured Result<T> values.
class KernelAdapter {
public:
    // --- Profile / wire / face builders ---
    [[nodiscard]] static Result<Shape> MakeRectangleFace(
        double width,
        double height,
        const Plane3& plane = {});

    [[nodiscard]] static Result<Shape> MakeCircleFace(
        double radius,
        const Plane3& plane = {});

    [[nodiscard]] static Result<Shape> MakePolygonFace(
        const std::vector<Vec2>& points,
        const Plane3& plane = {});

    [[nodiscard]] static Result<Shape> MakeWireFromPoints(
        const std::vector<Vec3>& points,
        bool closed = false);

    // --- B-Rep primitives ---
    [[nodiscard]] static Result<Shape> MakeBox(
        double dx,
        double dy,
        double dz,
        const Vec3& origin = {});

    [[nodiscard]] static Result<Shape> MakeCylinder(
        double radius,
        double height,
        const Axis3& axis = {});

    [[nodiscard]] static Result<Shape> MakeSphere(
        double radius,
        const Vec3& center = {});

    [[nodiscard]] static Result<Shape> MakeCone(
        double radiusBottom,
        double radiusTop,
        double height,
        const Axis3& axis = {});

    [[nodiscard]] static Result<Shape> MakeTorus(
        double majorRadius,
        double minorRadius,
        const Axis3& axis = {});

    // --- Feature operations ---
    [[nodiscard]] static Result<Shape> Extrude(
        const Shape& profileFace,
        const Vec3& direction,
        double distance);

    [[nodiscard]] static Result<Shape> Revolve(
        const Shape& profileFace,
        const Axis3& axis,
        double angleRadians);

    [[nodiscard]] static Result<Shape> Loft(
        const std::vector<Shape>& sections,
        bool solid = true,
        bool ruled = false);

    [[nodiscard]] static Result<Shape> Sweep(
        const Shape& profileFace,
        const Shape& spineWire);

    // --- Boolean operations ---
    [[nodiscard]] static Result<Shape> Boolean(
        const Shape& lhs,
        const Shape& rhs,
        BooleanOp op);

    // --- Edge modifiers ---
    [[nodiscard]] static Result<Shape> FilletEdges(
        const Shape& solid,
        const std::vector<int>& edgeIndices,
        double radius);

    [[nodiscard]] static Result<Shape> ChamferEdges(
        const Shape& solid,
        const std::vector<int>& edgeIndices,
        double distance);

    // --- Direct modeling ---
    /// Offsets a single planar face along its outward normal by `offsetDistance`
    /// (positive = push outward / grow, negative = pull inward / shrink) using
    /// OCCT prism boolean + BRepTools_ReShape, falling back to BRepOffsetAPI where needed.
    [[nodiscard]] static Result<Shape> PushPullFace(
        const Shape& solid,
        int faceIndex,
        double offsetDistance);

    /// Replaces a specific face sub-shape inside a compound/solid using BRepTools_ReShape.
    [[nodiscard]] static Result<Shape> ReplaceFace(
        const Shape& shape,
        int faceIndex,
        const Shape& replacementFace);

    /// Uniform shell/thick-solid offset via BRepOffsetAPI_MakeThickSolid.
    [[nodiscard]] static Result<Shape> HollowSolid(
        const Shape& solid,
        const std::vector<int>& openFaceIndices,
        double thickness);

    // --- Cloning & serialization ---
    [[nodiscard]] static Result<Shape> DeepCopy(const Shape& shape);
    [[nodiscard]] static Result<std::string> SerializeBrep(const Shape& shape);
    [[nodiscard]] static Result<Shape> DeserializeBrep(std::string_view brepText);

    // --- Inspection & validation ---
    [[nodiscard]] static ValidationReport Validate(const Shape& shape);
    [[nodiscard]] static Result<double> ComputeVolume(const Shape& shape);
    [[nodiscard]] static Result<double> ComputeSurfaceArea(const Shape& shape);
    [[nodiscard]] static Result<BoundingBox> ComputeBoundingBox(const Shape& shape);
    [[nodiscard]] static std::vector<FaceInfo> EnumerateFaces(const Shape& shape);
    [[nodiscard]] static std::vector<EdgeInfo> EnumerateEdges(const Shape& shape);
    [[nodiscard]] static Result<Shape> GetFaceSubShape(const Shape& shape, int faceIndex);
    [[nodiscard]] static Result<Shape> GetEdgeSubShape(const Shape& shape, int edgeIndex);

    /// Redirects Open CASCADE's default messenger printers away from stdout onto stderr
    /// so library diagnostics never corrupt structured stdout transports (e.g., MCP stdio).
    static void SilenceStdoutDiagnostics();
};

} // namespace spark3d::kernel
