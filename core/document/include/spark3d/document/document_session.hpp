#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/document/parameter_table.hpp"

#include <cstdint>
#include <memory>

namespace spark3d::document {

/// Concrete OCAF-backed parametric document session implementing ICommandSession.
/// Zero Qt dependencies.
class DocumentSession final : public ICommandSession {
public:
    DocumentSession();
    ~DocumentSession() override;

    DocumentSession(const DocumentSession&) = delete;
    DocumentSession& operator=(const DocumentSession&) = delete;
    DocumentSession(DocumentSession&&) noexcept;
    DocumentSession& operator=(DocumentSession&&) noexcept;

    CommandResult AddFeature(const FeatureNode& feature) override;
    CommandResult SetParameter(
        std::string_view featureId,
        std::string_view paramName,
        double value) override;
    CommandResult Rebuild() override;

    CommandResult ExecuteTransaction(
        std::string_view commandName,
        const std::function<CommandResult()>& action) override;

    CommandResult PushPullFace(
        std::string_view bodyId,
        std::string_view faceId,
        double offsetDistance) override;
    CommandResult FilletEdges(
        std::string_view bodyId,
        const std::vector<std::string>& edgeIds,
        double radius) override;
    CommandResult ChamferEdges(
        std::string_view bodyId,
        const std::vector<std::string>& edgeIds,
        double distance) override;
    CommandResult OffsetFace(
        std::string_view bodyId,
        std::string_view faceId,
        double offsetDistance) override;
    CommandResult MoveFace(
        std::string_view bodyId,
        std::string_view faceId,
        const kernel::Vec3& translation) override;
    CommandResult RotateFace(
        std::string_view bodyId,
        std::string_view faceId,
        const kernel::Axis3& axis,
        double angleDegrees) override;
    CommandResult DeleteFacesAndHeal(
        std::string_view bodyId,
        const std::vector<std::string>& faceIds) override;
    CommandResult ShellBody(
        std::string_view bodyId,
        const std::vector<std::string>& openFaceIds,
        double thickness) override;

    // --- ExprTk fx Global Parameter Table & feature equation binding ---
    CommandResult SetGlobalParameter(std::string_view name, std::string_view expression);
    CommandResult BindFeatureParameter(
        std::string_view featureId,
        std::string_view paramName,
        std::string_view globalParamName);
    [[nodiscard]] std::optional<double> GetGlobalParameterValue(std::string_view name) const;
    [[nodiscard]] std::vector<GlobalParameter> ListGlobalParameters() const;

    [[nodiscard]] bool CanUndo() const override;
    [[nodiscard]] bool CanRedo() const override;
    CommandResult Undo() override;
    CommandResult Redo() override;

    [[nodiscard]] std::vector<FeatureNode> ListFeatures() const override;
    [[nodiscard]] std::optional<FeatureNode> GetFeature(
        std::string_view featureId) const override;
    [[nodiscard]] std::optional<double> GetParameter(
        std::string_view featureId,
        std::string_view paramName) const override;

    [[nodiscard]] std::vector<BodySummary> ListBodies() const override;
    [[nodiscard]] std::vector<FaceRef> ListFaces(std::string_view bodyId) const override;
    [[nodiscard]] std::vector<EdgeRef> ListEdges(std::string_view bodyId) const override;
    [[nodiscard]] kernel::Result<kernel::Shape> GetBodyShape(
        std::string_view bodyId) const override;
    [[nodiscard]] kernel::Result<double> GetBodyVolume(
        std::string_view bodyId) const override;
    [[nodiscard]] kernel::Result<kernel::BoundingBox> GetBodyBoundingBox(
        std::string_view bodyId) const override;

    [[nodiscard]] std::optional<int> ResolveFaceIndex(
        std::string_view bodyId,
        std::string_view faceId) const override;
    [[nodiscard]] std::optional<int> ResolveEdgeIndex(
        std::string_view bodyId,
        std::string_view edgeId) const override;
    [[nodiscard]] kernel::Result<kernel::Plane3> GetFacePlane(
        std::string_view bodyId,
        std::string_view faceId) const override;

    bool AssignBoundaryGroup(
        std::string_view groupName,
        std::string_view bodyId,
        const std::vector<std::string>& faceIds) override;
    [[nodiscard]] std::vector<BoundaryGroupBinding> ListBoundaryGroups() const override;
    [[nodiscard]] std::vector<int> ResolveBoundaryFaceIndices(
        std::string_view groupName) const override;

    [[nodiscard]] kernel::ValidationReport ValidateBody(
        std::string_view bodyId) const override;
    [[nodiscard]] bool ValidateAll(std::string* errorOut = nullptr) const override;

    /// Returns the number of OCAF undo deltas currently available (for diagnostics/tests).
    [[nodiscard]] int OcafUndoCount() const;
    /// Returns the number of OCAF redo deltas currently available (for diagnostics/tests).
    [[nodiscard]] int OcafRedoCount() const;

    // --- Saving and opening ---
    /// Everything needed to rebuild this document. `properties` is left empty for the caller.
    [[nodiscard]] DocumentState ExportState() const;

    /// Replaces the document by `state` and clears undo. On failure this document stays as it was.
    CommandResult LoadState(const DocumentState& state);

    /// Replaces the document by an empty one and clears undo.
    void Reset();

    /// Identifies the current content. It changes with every command, and undoing the command
    /// brings the earlier value back, so equal values mean equal content.
    [[nodiscard]] std::uint64_t ContentId() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::document
