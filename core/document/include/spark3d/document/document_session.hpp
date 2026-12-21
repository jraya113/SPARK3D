#pragma once

#include "spark3d/document/command_session.hpp"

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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::document
