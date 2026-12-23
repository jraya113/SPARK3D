#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/sketch/sketch_solver.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::sketch {

enum class ProjectedCurveKind {
    Line,
    Arc,      // counter-clockwise from start to end around center
    Circle,   // start == end
    Polyline, // any other curve, or a circle seen at an angle
    Point,    // a straight edge seen end-on
};

struct ProjectedEdge2D {
    std::string bodyId;
    std::string edgeId;
    ProjectedCurveKind kind = ProjectedCurveKind::Line;
    kernel::Vec2 start{};
    kernel::Vec2 end{};
    kernel::Vec2 center{};            // Arc and Circle
    double radius = 0.0;              // Arc and Circle
    std::vector<kernel::Vec2> points; // Polyline
    bool isConstruction = true;
    bool valid = false;
};

struct SketchSegment2D {
    kernel::Vec2 start{};
    kernel::Vec2 end{};
    bool isConstruction = false;
};

struct SketchCircle2D {
    kernel::Vec2 center{};
    double radius = 5.0;
    bool isConstruction = false;
};

enum class InferredConstraintKind {
    None,
    Horizontal,
    Vertical,
    Tangent,
    Concentric,
};

struct AutoConstraintInference {
    InferredConstraintKind kind = InferredConstraintKind::None;
    kernel::Vec2 snappedStart{};
    kernel::Vec2 snappedEnd{};
    std::string label;
};

/// Parametric 2D sketch anchored to a planar B-Rep face via OCAF TNaming.
/// Supports associative Project Geometry (3D edges -> construction lines),
/// construction toggles, rectangular/circular patterns, live DOF reporting,
/// and smart auto-constraint inference for desktop & tablet workflows.
/// Zero Qt dependencies.
class FaceSketch {
public:
    FaceSketch() = default;

    /// Anchors this sketch plane to a planar face tracked by TNaming.
    [[nodiscard]] bool AnchorToFace(
        const document::ICommandSession& session,
        std::string_view bodyId,
        std::string_view faceId,
        std::string* errorOut = nullptr);

    /// Places the sketch on a plane that belongs to no face.
    void SetPlane(const kernel::Plane3& plane);

    /// Every edge of every body as seen in this plane, without adding any to the sketch.
    [[nodiscard]] std::vector<ProjectedEdge2D> ProjectModel(const document::ICommandSession& session) const;

    /// The edges of a shape that is no body of the document. A sketch that takes one over keeps it at its place,
    /// because it has no body and no edge to follow.
    [[nodiscard]] std::vector<ProjectedEdge2D> ProjectShape(const kernel::Shape& shape) const;

    /// Re-resolves the parent face plane via TNaming and re-projects all associative
    /// edge references after an upstream parametric rebuild or push/pull edit.
    [[nodiscard]] bool UpdateFromSession(
        const document::ICommandSession& session,
        std::string* errorOut = nullptr);

    /// Projects a 3D edge onto the active sketch plane as associative construction geometry.
    [[nodiscard]] bool ProjectEdge(
        const document::ICommandSession& session,
        std::string_view bodyId,
        std::string_view edgeId,
        std::string* errorOut = nullptr);

    /// Projects all boundary edges touching `faceId` onto the sketch plane.
    [[nodiscard]] int ProjectFaceBoundary(
        const document::ICommandSession& session,
        std::string_view bodyId,
        std::string_view faceId);

    void AddLine(const kernel::Vec2& start, const kernel::Vec2& end, bool isConstruction = false);
    void AddCircle(const kernel::Vec2& center, double radius, bool isConstruction = false);
    void AddRectangularPattern(
        const SketchSegment2D& seed,
        int cols,
        int rows,
        double spacingU,
        double spacingV);
    void AddCircularPattern(
        const kernel::Vec2& center,
        const SketchSegment2D& seed,
        int count,
        double totalAngleDegrees = 360.0);

    /// Evaluates the sketch with libslvs and returns full DOF status.
    [[nodiscard]] SolveResult Solve() const;

    /// Infers Horizontal, Vertical, Tangent, or Concentric constraint while snapping endpoints.
    [[nodiscard]] AutoConstraintInference InferAutoConstraints(
        const kernel::Vec2& start,
        const kernel::Vec2& end,
        double snapTol = 0.75) const;

    /// Projects a 3D world point onto the active sketch plane's (u, v) coordinates.
    [[nodiscard]] kernel::Vec2 ProjectPointToPlane(const kernel::Vec3& worldPt) const;

    /// Transforms a 2D sketch point back to 3D world space.
    [[nodiscard]] kernel::Vec3 PlaneToWorld(const kernel::Vec2& uv) const;

    [[nodiscard]] bool IsAnchored() const noexcept { return anchored_; }
    [[nodiscard]] const std::string& ParentBodyId() const noexcept { return parentBodyId_; }
    [[nodiscard]] const std::string& ParentFaceId() const noexcept { return parentFaceId_; }
    [[nodiscard]] const kernel::Plane3& Plane() const noexcept { return plane_; }
    [[nodiscard]] const std::vector<ProjectedEdge2D>& ProjectedEdges() const noexcept {
        return projectedEdges_;
    }
    [[nodiscard]] const std::vector<SketchSegment2D>& Segments() const noexcept {
        return segments_;
    }
    [[nodiscard]] const std::vector<SketchCircle2D>& Circles() const noexcept {
        return circles_;
    }

private:
    kernel::Vec3 YDir() const;
    bool ProjectCurve(
        const document::ICommandSession& session,
        const document::EdgeRef& source,
        ProjectedEdge2D& edge) const;
    /// `body` gives the shape that has the edge, for curves that need points.
    bool ProjectCurve(
        const std::function<kernel::Result<kernel::Shape>()>& body,
        const kernel::EdgeInfo& info,
        int index,
        ProjectedEdge2D& edge) const;
    bool RecomputeProjectedEdge(
        const document::ICommandSession& session,
        ProjectedEdge2D& edge) const;

    bool anchored_ = false;
    std::string parentBodyId_;
    std::string parentFaceId_;
    kernel::Plane3 plane_{};
    std::vector<ProjectedEdge2D> projectedEdges_;
    std::vector<SketchSegment2D> segments_;
    std::vector<SketchCircle2D> circles_;
};

} // namespace spark3d::sketch
