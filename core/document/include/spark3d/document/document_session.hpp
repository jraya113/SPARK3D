#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/parameter_table.hpp"

#include <functional>
#include <memory>

namespace spark3d::document {

/// Concrete OCAF-backed parametric document session implementing ICommandSession.
/// Zero Qt dependencies.
using PartLoader = std::function<std::shared_ptr<const ComponentPart>(const std::string& file, const std::string& configuration)>;

class DocumentSession final : public ICommandSession {
public:
    DocumentSession();
    ~DocumentSession() override;

    DocumentSession(const DocumentSession&) = delete;
    DocumentSession& operator=(const DocumentSession&) = delete;
    DocumentSession(DocumentSession&&) noexcept;
    DocumentSession& operator=(DocumentSession&&) noexcept;

    CommandResult AddFeature(const FeatureNode& feature) override;
    CommandResult AddFeatures(const std::vector<FeatureNode>& features) override;
    CommandResult SetParameter(
        std::string_view featureId,
        std::string_view paramName,
        double value) override;
    CommandResult Rebuild() override;
    CommandResult UpdateFeature(
        const FeatureNode& feature,
        LaterFailures later = LaterFailures::Refuse) override;
    CommandResult ReloadComponents(ComponentLibrary& library) override;
    CommandResult SetPartsLoaded(const std::vector<std::string>& featureIds, bool loaded, ComponentLibrary& library) override;
    CommandResult ReplaceComponents(const std::vector<std::string>& featureIds,
                                    const std::shared_ptr<const ComponentPart>& part) override;
    CommandResult PutComponentForBody(std::string_view bodyId, const std::vector<std::string>& movedFeatureIds,
                                      const FeatureNode& component) override;
    CommandResult SetComponentPlaces(const std::vector<ComponentPlace>& places) override;
    [[nodiscard]] kernel::Result<std::shared_ptr<ComponentDrag>> DragComponent(
        std::string_view bodyId, const kernel::Vec3& grabbed) const override;
    [[nodiscard]] kernel::Result<std::shared_ptr<ConstraintDrive>> DriveConstraint(
        std::string_view featureId, assembly::DrivenValue what, bool stopAtContact) const override;
    CommandResult KeepDriven(const ConstraintDrive& drive) override;
    CommandResult SetAssemblyValues(const AssemblyValues& values, std::string_view record, std::string text) override;
    [[nodiscard]] AssemblyState GetAssemblyState() const override;
    CommandResult RemoveFeature(std::string_view featureId, bool withDependents = false) override;
    CommandResult ReplaceFeature(
        std::string_view featureId, const std::vector<FeatureNode>& replacement) override;
    [[nodiscard]] int NextFeatureNumber() const override;
    CommandResult SetSuppressed(std::string_view featureId, bool suppressed) override;
    CommandResult MoveFeature(std::string_view featureId, std::string_view beforeFeatureId) override;
    CommandResult MoveEndOfPart(std::string_view beforeFeatureId) override;
    CommandResult BeginFeatureEdit(std::string_view featureId) override;
    void EndFeatureEdit() override;
    [[nodiscard]] std::string EditedFeatureId() const override;
    [[nodiscard]] kernel::Result<FeaturePreview> PreviewFeature(const FeatureNode& feature) const override;
    CommandResult SetSketch(std::string_view featureId, const SketchData& sketch) override;
    [[nodiscard]] kernel::Result<kernel::Plane3> PlaneForSketch(const FeatureNode& sketch) const override;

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
    CommandResult SetGlobalParameter(std::string_view name, std::string_view expression) override;
    [[nodiscard]] ConfigurationTable Configurations() const override;
    CommandResult SetConfigurations(ConfigurationTable table) override;
    CommandResult ActivateConfiguration(std::string_view name) override;
    [[nodiscard]] std::vector<DesignRule> Rules() const override;
    CommandResult SetRules(std::vector<DesignRule> rules) override;

    [[nodiscard]] std::string Record(std::string_view name) const override;
    CommandResult SetRecord(std::string_view name, std::string text) override;
    CommandResult SetRecords(std::map<std::string, std::string> texts) override;
    void AllowOnlyRecord(std::string_view name) override;
    [[nodiscard]] Animation GetAnimation() const override;
    CommandResult SetAnimation(Animation animation) override;
    [[nodiscard]] std::unique_ptr<ICommandSession> Copy() const override;
    CommandResult Adopt(std::string_view commandName, const ICommandSession& changed) override;
    CommandResult SetGlobalParameters(const std::vector<ParameterInput>& parameters) override;
    CommandResult ChangeParameters(const ParameterChange& change) override;
    CommandResult RemoveGlobalParameter(std::string_view name) override;
    CommandResult RenameGlobalParameter(std::string_view name, std::string_view newName) override;
    [[nodiscard]] kernel::Result<double> EvaluateFormula(std::string_view formula) const override;
    [[nodiscard]] kernel::Result<std::vector<kernel::Vec2>> EvaluateCurve(const CurveEquation& equation) const override;
    /// Sketch dimensions with a formula need a solver, which this library does not have. A 3D sketch
    /// needs one of its own.
    void SetSketchSolver(SketchSolveFunction solver, SpaceSolveFunction spaceSolver = {});
    /// Reads another version of a placed part, for a table of sizes that chooses it. Like ComponentLibrary::Load.
    void SetPartLoader(PartLoader loader);
    /// Gives a feature parameter a formula, such as the name of a global parameter.
    CommandResult BindFeatureParameter(
        std::string_view featureId,
        std::string_view paramName,
        std::string_view formula);
    [[nodiscard]] std::optional<double> GetGlobalParameterValue(std::string_view name) const;
    [[nodiscard]] std::vector<GlobalParameter> ListGlobalParameters() const override;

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

    [[nodiscard]] DocumentState ExportState() const override;
    CommandResult LoadState(const DocumentState& state) override;
    void Reset() override;
    [[nodiscard]] std::unique_ptr<SetAsideDocument> Exchange(std::unique_ptr<SetAsideDocument> next) override;
    [[nodiscard]] std::uint64_t ContentId() const override;

private:
    struct Impl;
    struct SetAside;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::document
