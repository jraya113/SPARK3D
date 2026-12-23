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
    // Operations with a `history` argument report where each face and edge of the first shape
    // went, when they succeed.

    [[nodiscard]] static Result<Shape> Boolean(
        const Shape& lhs,
        const Shape& rhs,
        BooleanOp op,
        TopologyHistory* history = nullptr);

    // --- Edge modifiers ---
    [[nodiscard]] static Result<Shape> FilletEdges(
        const Shape& solid,
        const std::vector<int>& edgeIndices,
        double radius,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> ChamferEdges(
        const Shape& solid,
        const std::vector<int>& edgeIndices,
        double distance,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> FilletEdges(
        const Shape& solid,
        const FilletSpec& spec,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> ChamferEdges(
        const Shape& solid,
        const ChamferSpec& spec,
        TopologyHistory* history = nullptr);

    // --- Direct modeling ---
    /// Offsets a single planar face along its outward normal by `offsetDistance`
    /// (positive = push outward / grow, negative = pull inward / shrink) using
    /// OCCT prism boolean + BRepTools_ReShape, falling back to BRepOffsetAPI where needed.
    [[nodiscard]] static Result<Shape> PushPullFace(
        const Shape& solid,
        int faceIndex,
        double offsetDistance,
        TopologyHistory* history = nullptr);

    /// Replaces a specific face sub-shape inside a compound/solid using BRepTools_ReShape.
    [[nodiscard]] static Result<Shape> ReplaceFace(
        const Shape& shape,
        int faceIndex,
        const Shape& replacementFace);

    /// Uniform shell/thick-solid offset via BRepOffsetAPI_MakeThickSolid.
    [[nodiscard]] static Result<Shape> HollowSolid(const Shape& solid, const HollowSpec& spec, TopologyHistory* history = nullptr);
    [[nodiscard]] static Result<Shape> HollowSolid(
        const Shape& solid,
        const std::vector<int>& openFaceIndices,
        double thickness,
        TopologyHistory* history = nullptr);

    // --- v0.3.0 Advanced Part Features ---
    [[nodiscard]] static Result<Shape> MakeHole(
        const Shape& solid,
        const HoleSpec& spec,
        TopologyHistory* history = nullptr);

    /// Drills all holes in one step. Each of them must take something away.
    [[nodiscard]] static Result<Shape> MakeHoles(
        const Shape& solid,
        const std::vector<HoleSpec>& specs,
        TopologyHistory* history = nullptr,
        Shape* removed = nullptr); // Set to the shape that was cut away

    [[nodiscard]] static Result<Shape> MakeShell(
        const Shape& solid,
        const std::vector<int>& openFaceIndices,
        double thickness,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> MakeRib(
        const Shape& solid,
        const RibSpec& spec,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> ApplyDraft(
        const Shape& solid,
        const DraftSpec& spec,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> LoftWithGuides(
        const std::vector<Shape>& sections,
        const std::vector<Shape>& guideRails,
        bool solid = true);

    [[nodiscard]] static Result<Shape> SweepAlongPath3D(
        const Shape& profileFace,
        const std::vector<Vec3>& pathPoints);

    [[nodiscard]] static Result<Shape> PatternRectangular(
        const Shape& shape,
        const Vec3& dir1,
        int count1,
        double spacing1,
        const Vec3& dir2,
        int count2,
        double spacing2);

    [[nodiscard]] static Result<Shape> PatternCircular(
        const Shape& shape,
        const Axis3& axis,
        int count,
        double totalAngleDegrees = 360.0);

    [[nodiscard]] static Result<Shape> MirrorShape(
        const Shape& shape,
        const Plane3& mirrorPlane);

    // --- v0.3.0 Shapr3D-Style Direct Modeling ---
    [[nodiscard]] static Result<Shape> MoveFace(
        const Shape& solid,
        int faceIndex,
        const Vec3& translation,
        TopologyHistory* history = nullptr);

    [[nodiscard]] static Result<Shape> RotateFace(
        const Shape& solid,
        int faceIndex,
        const Axis3& axis,
        double angleDegrees,
        TopologyHistory* history = nullptr);

    /// Offsets a planar face along its normal, or changes the radius of a complete hole or
    /// boss by `offsetDistance` (positive = larger radius, for holes and bosses alike).
    [[nodiscard]] static Result<Shape> OffsetFace(
        const Shape& solid,
        int faceIndex,
        double offsetDistance,
        TopologyHistory* history = nullptr);

    /// Divides faces of a body where `tool`, a sheet or a wire, crosses or lies on them. The
    /// space that the body fills stays the same. `marks` also takes lines that end within a face, and
    /// only draws them on it.
    [[nodiscard]] static Result<Shape> SplitFaces(
        const Shape& body,
        const std::vector<int>& faceIndices,
        const Shape& tool,
        TopologyHistory* history = nullptr,
        bool marks = false);

    /// Removes unwanted fillets/holes/features and heals surrounding topology
    /// using OCCT BRepAlgoAPI_Defeaturing.
    [[nodiscard]] static Result<Shape> DeleteFaceAndHeal(
        const Shape& solid,
        const std::vector<int>& faceIndices,
        TopologyHistory* history = nullptr);

    // --- v0.5.0 Surfacing Operations ---
    /// Creates a surface patch filling a closed loop of boundary edges.
    [[nodiscard]] static Result<Shape> BoundaryPatch(
        const std::vector<Shape>& boundaryEdges);

    /// Creates an open lofted surface across two or more wire/edge sections.
    [[nodiscard]] static Result<Shape> LoftedSurface(
        const std::vector<Shape>& sections);

    /// Trims a surface shape using a cutting tool (solid or surface).
    [[nodiscard]] static Result<Shape> TrimSurface(
        const Shape& surface,
        const Shape& cuttingTool);

    /// Extends a planar/bounded surface face along its U/V boundaries by `extensionMm`.
    [[nodiscard]] static Result<Shape> ExtendSurface(
        const Shape& surfaceFace,
        double extensionMm);

    /// Stitches adjacent surface faces together using BRepBuilderAPI_Sewing.
    /// If `makeSolid` is true and the sewn shell is closed, converts it into a watertight solid.
    [[nodiscard]] static Result<Shape> StitchSurfaces(
        const std::vector<Shape>& faces,
        double tolerance = 1.0e-3,
        bool makeSolid = true);

    /// Thickens a face or open shell into exactly one solid. Positive = along the normal.
    [[nodiscard]] static Result<Shape> ThickenSurface(
        const Shape& surface,
        double thickness);

    // --- Cloning & serialization ---
    [[nodiscard]] static Result<Shape> DeepCopy(const Shape& shape);
    [[nodiscard]] static Result<std::string> SerializeBrep(const Shape& shape);
    [[nodiscard]] static Result<Shape> DeserializeBrep(std::string_view brepText);
    /// Leaves out the triangles that the 3D view or another program added to exact geometry, so that
    /// the text only depends on the shape. A mesh keeps its triangles.
    [[nodiscard]] static Result<std::string> SerializeBrepWithoutDisplay(const Shape& shape);

    // --- Inspection & validation ---
    [[nodiscard]] static ValidationReport Validate(const Shape& shape);
    [[nodiscard]] static Result<double> ComputeVolume(const Shape& shape);
    [[nodiscard]] static Result<double> ComputeSurfaceArea(const Shape& shape);
    /// True if the solids share volume. False if they are apart or only touch.
    [[nodiscard]] static Result<bool> SolidsOverlap(const Shape& a, const Shape& b);
    [[nodiscard]] static Result<BoundingBox> ComputeBoundingBox(const Shape& shape);
    [[nodiscard]] static std::vector<FaceInfo> EnumerateFaces(const Shape& shape);
    [[nodiscard]] static std::vector<EdgeInfo> EnumerateEdges(const Shape& shape);
    [[nodiscard]] static Result<Shape> GetFaceSubShape(const Shape& shape, int faceIndex);
    [[nodiscard]] static Result<Shape> GetEdgeSubShape(const Shape& shape, int edgeIndex);

    /// Points along an edge, from start to end, that stay within `deflection` mm of the curve.
    [[nodiscard]] static Result<std::vector<Vec3>> SampleEdge(
        const Shape& shape,
        int edgeIndex,
        double deflection = 0.01);

    /// Places spread over a face, at most `rows` times `rows`, with the directions out of the body.
    /// A narrow face may have none.
    [[nodiscard]] static std::vector<SurfacePlace> SampleFace(const Shape& shape, int faceIndex, int rows);

    /// Redirects Open CASCADE's default messenger printers away from stdout onto stderr
    /// so library diagnostics never corrupt structured stdout transports (e.g., MCP stdio).
    static void SilenceStdoutDiagnostics();
};

} // namespace spark3d::kernel
