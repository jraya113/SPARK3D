#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/document/document_types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// Abstract transactional session API consumed headlessly by /tests, /services/mcp,
/// and UI layers (/ui/desktop, /ui/tablet). Zero Qt dependencies.
class ICommandSession {
public:
    virtual ~ICommandSession() = default;

    // --- Transactional feature commands (all pass through the safety gate) ---
    virtual CommandResult AddFeature(const FeatureNode& feature) = 0;
    virtual CommandResult SetParameter(
        std::string_view featureId,
        std::string_view paramName,
        double value) = 0;
    virtual CommandResult Rebuild() = 0;

    /// Replaces the feature with the same ID by `feature`, in one undo step, and rebuilds
    /// everything after it. Changes parameters, the name, or whether it is suppressed. The type
    /// and the bodies that it makes stay as they are.
    virtual CommandResult UpdateFeature(const FeatureNode& feature) = 0;
    /// Takes a feature out of the history. Fails while a later feature still needs it.
    virtual CommandResult RemoveFeature(std::string_view featureId) = 0;

    /// Replaces the contents of a sketch and rebuilds everything made from it.
    virtual CommandResult SetSketch(std::string_view featureId, const SketchData& sketch) = 0;

    /// Where a Sketch feature that is not in the document yet would lie. Its contents may be empty.
    [[nodiscard]] virtual kernel::Result<kernel::Plane3> PlaneForSketch(const FeatureNode& sketch) const = 0;

    /// Executes an arbitrary mutating function inside the safety gate:
    /// snapshot -> execute -> BRepCheck_Analyzer::IsValid() -> commit or auto-rollback.
    virtual CommandResult ExecuteTransaction(
        std::string_view commandName,
        const std::function<CommandResult()>& action) = 0;

    // --- Direct modeling convenience commands (safety-gated) ---
    virtual CommandResult PushPullFace(
        std::string_view bodyId,
        std::string_view faceId,
        double offsetDistance) = 0;
    virtual CommandResult FilletEdges(
        std::string_view bodyId,
        const std::vector<std::string>& edgeIds,
        double radius) = 0;
    virtual CommandResult ChamferEdges(
        std::string_view bodyId,
        const std::vector<std::string>& edgeIds,
        double distance) = 0;

    // --- v0.3.0 Shapr3D-style direct modeling (all safety-gated w/ auto-rollback) ---
    virtual CommandResult OffsetFace(
        std::string_view bodyId,
        std::string_view faceId,
        double offsetDistance) = 0;
    virtual CommandResult MoveFace(
        std::string_view bodyId,
        std::string_view faceId,
        const kernel::Vec3& translation) = 0;
    virtual CommandResult RotateFace(
        std::string_view bodyId,
        std::string_view faceId,
        const kernel::Axis3& axis,
        double angleDegrees) = 0;
    virtual CommandResult DeleteFacesAndHeal(
        std::string_view bodyId,
        const std::vector<std::string>& faceIds) = 0;
    virtual CommandResult ShellBody(
        std::string_view bodyId,
        const std::vector<std::string>& openFaceIds,
        double thickness) = 0;

    // --- OCAF-backed Undo / Redo ---
    [[nodiscard]] virtual bool CanUndo() const = 0;
    [[nodiscard]] virtual bool CanRedo() const = 0;
    virtual CommandResult Undo() = 0;
    virtual CommandResult Redo() = 0;

    // --- Queries & stable ID resolution ---
    [[nodiscard]] virtual std::vector<FeatureNode> ListFeatures() const = 0;
    [[nodiscard]] virtual std::optional<FeatureNode> GetFeature(
        std::string_view featureId) const = 0;
    [[nodiscard]] virtual std::optional<double> GetParameter(
        std::string_view featureId,
        std::string_view paramName) const = 0;

    [[nodiscard]] virtual std::vector<BodySummary> ListBodies() const = 0;
    [[nodiscard]] virtual std::vector<FaceRef> ListFaces(std::string_view bodyId) const = 0;
    [[nodiscard]] virtual std::vector<EdgeRef> ListEdges(std::string_view bodyId) const = 0;
    [[nodiscard]] virtual kernel::Result<kernel::Shape> GetBodyShape(
        std::string_view bodyId) const = 0;
    [[nodiscard]] virtual kernel::Result<double> GetBodyVolume(
        std::string_view bodyId) const = 0;
    [[nodiscard]] virtual kernel::Result<kernel::BoundingBox> GetBodyBoundingBox(
        std::string_view bodyId) const = 0;

    [[nodiscard]] virtual std::optional<int> ResolveFaceIndex(
        std::string_view bodyId,
        std::string_view faceId) const = 0;
    [[nodiscard]] virtual std::optional<int> ResolveEdgeIndex(
        std::string_view bodyId,
        std::string_view edgeId) const = 0;
    [[nodiscard]] virtual kernel::Result<kernel::Plane3> GetFacePlane(
        std::string_view bodyId,
        std::string_view faceId) const = 0;

    // --- TNaming-backed Gmsh boundary group bindings ---
    virtual bool AssignBoundaryGroup(
        std::string_view groupName,
        std::string_view bodyId,
        const std::vector<std::string>& faceIds) = 0;
    [[nodiscard]] virtual std::vector<BoundaryGroupBinding> ListBoundaryGroups() const = 0;
    [[nodiscard]] virtual std::vector<int> ResolveBoundaryFaceIndices(
        std::string_view groupName) const = 0;

    [[nodiscard]] virtual kernel::ValidationReport ValidateBody(
        std::string_view bodyId) const = 0;
    [[nodiscard]] virtual bool ValidateAll(std::string* errorOut = nullptr) const = 0;

    // --- Saving and opening ---
    /// Everything needed to rebuild this document. `properties` is left empty for the caller.
    [[nodiscard]] virtual DocumentState ExportState() const = 0;

    /// Replaces the document by `state` and clears undo. On failure this document stays as it was.
    virtual CommandResult LoadState(const DocumentState& state) = 0;

    /// Replaces the document by an empty one and clears undo.
    virtual void Reset() = 0;

    /// Identifies the current content. It changes with every command, and undoing the command
    /// brings the earlier value back, so equal values mean equal content.
    [[nodiscard]] virtual std::uint64_t ContentId() const = 0;
};

} // namespace spark3d::document
