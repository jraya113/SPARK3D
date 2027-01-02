#pragma once

#include "spark3d/document/animation.hpp"
#include "spark3d/document/assembly_state.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/document/parameter_table.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

class ComponentLibrary;

/// A document that is set aside while another one is open, with its undo steps.
class SetAsideDocument {
public:
    virtual ~SetAsideDocument() = default;
};

struct AssemblyValues;

/// In front of the ID of a sketch dimension, see FormulaLink.
inline constexpr char kDimensionPrefix[] = "dimension:";

/// A formula for a value of a feature. One that is only a number leaves no formula behind.
struct FormulaLink {
    std::string featureId;
    std::string parameter; // Or "dimension:7" for the dimension with this ID in a sketch
    std::string formula;
};

/// Changes that belong together.
struct ParameterChange {
    std::vector<ParameterInput> parameters;
    std::map<std::string, std::string> records; // By name, see ICommandSession::Record
    std::vector<FormulaLink> links;             // They can use the parameters
};

/// Abstract transactional session API consumed headlessly by /tests, /services/mcp,
/// and UI layers (/ui/desktop, /ui/tablet). Zero Qt dependencies.
class ICommandSession {
public:
    virtual ~ICommandSession() = default;

    // --- Transactional feature commands (all pass through the safety gate) ---
    virtual CommandResult AddFeature(const FeatureNode& feature) = 0;
    /// Adds several features in this order, as one undo step. When one of them fails, none is added.
    virtual CommandResult AddFeatures(const std::vector<FeatureNode>& features) = 0;
    virtual CommandResult SetParameter(
        std::string_view featureId,
        std::string_view paramName,
        double value) = 0;
    virtual CommandResult Rebuild() = 0;

    // --- Feature history ---
    /// Replaces the feature with the same ID by `feature`, in one undo step, and rebuilds
    /// everything after it. The feature itself must work, and it keeps its type and its place.
    virtual CommandResult UpdateFeature(
        const FeatureNode& feature,
        LaterFailures later = LaterFailures::Refuse) = 0;
    /// Reads the files of the components again and takes over the parts that changed. Does nothing, and
    /// is no undo step, when there are none. A feature that fails after it stays, with its error.
    virtual CommandResult ReloadComponents(ComponentLibrary& library) = 0;
    /// Takes these components out of a large assembly with everything that needs them, or brings them back. The
    /// bill of materials still counts them. Components that are suppressed for another reason stay as they are.
    virtual CommandResult SetPartsLoaded(const std::vector<std::string>& featureIds, bool loaded, ComponentLibrary& library) = 0;
    /// Uses another part in these components, which stay where they are. A constraint on a face that the
    /// new part does not have stays, with its error.
    virtual CommandResult ReplaceComponents(const std::vector<std::string>& featureIds,
                                            const std::shared_ptr<const ComponentPart>& part) = 0;
    /// Puts a component where a body was modeled, after PartFromBody. These features go away. Without any,
    /// the body only gives way to the component, because later features still need what made it.
    virtual CommandResult PutComponentForBody(std::string_view bodyId, const std::vector<std::string>& movedFeatureIds,
                                              const FeatureNode& component) = 0;
    /// Moves components, in one undo step. The constraints still hold afterwards, so a place that
    /// does not fit to them is only a start.
    virtual CommandResult SetComponentPlaces(const std::vector<ComponentPlace>& places) = 0;
    /// Begins to drag a component by a point of the model. Fails when it is grounded.
    [[nodiscard]] virtual kernel::Result<std::shared_ptr<ComponentDrag>> DragComponent(
        std::string_view bodyId, const kernel::Vec3& grabbed) const = 0;
    /// Begins to move a constraint or a joint through its values. With `stopAtContact`, all parts stop
    /// when they run into each other, and otherwise only those of a contact set.
    [[nodiscard]] virtual kernel::Result<std::shared_ptr<ConstraintDrive>> DriveConstraint(
        std::string_view featureId, assembly::DrivenValue what, bool stopAtContact) const = 0;
    /// Leaves the parts where a drive has brought them, in one undo step.
    virtual CommandResult KeepDriven(const ConstraintDrive& drive) = 0;
    /// Changes what holds the parts, and a record with it, in one undo step. See ActivatePosition.
    virtual CommandResult SetAssemblyValues(const AssemblyValues& values, std::string_view record, std::string text) = 0;
    [[nodiscard]] virtual AssemblyState GetAssemblyState() const = 0;
    /// Takes a feature out of the history. Unless `withDependents` is set, this fails while other
    /// features need it, and `failedFeatureIds` says which.
    virtual CommandResult RemoveFeature(std::string_view featureId, bool withDependents = false) = 0;
    /// Puts other features in the place of one that makes a body, such as an imported part. The last
    /// of them must leave a body with the same ID. Later features keep the faces and edges they use,
    /// as long as the new body has them at the same places.
    virtual CommandResult ReplaceFeature(
        std::string_view featureId, const std::vector<FeatureNode>& replacement) = 0;
    /// The number in the ID of the next new feature: "feat_<number>".
    [[nodiscard]] virtual int NextFeatureNumber() const = 0;
    /// Suppressing takes the features along that need this one, and unsuppressing brings them back.
    virtual CommandResult SetSuppressed(std::string_view featureId, bool suppressed) = 0;
    /// Puts a feature right before another one, or at the end when `beforeFeatureId` is empty.
    virtual CommandResult MoveFeature(std::string_view featureId, std::string_view beforeFeatureId) = 0;
    /// Rolls the model back to right before a feature, or forward to the end when the ID is empty.
    /// New features go in at this place.
    virtual CommandResult MoveEndOfPart(std::string_view beforeFeatureId) = 0;

    /// Shows the model as it was right before a feature, so that the feature can be edited there.
    /// This is no undo step, and all other changes are refused until EndFeatureEdit.
    virtual CommandResult BeginFeatureEdit(std::string_view featureId) = 0;
    /// Brings the whole model back. Pass the edited feature to UpdateFeature after this.
    virtual void EndFeatureEdit() = 0;
    /// The feature that is being edited, or empty.
    [[nodiscard]] virtual std::string EditedFeatureId() const = 0;

    /// Computes a new feature, or the one being edited, without changing the document.
    [[nodiscard]] virtual kernel::Result<FeaturePreview> PreviewFeature(const FeatureNode& feature) const = 0;

    // --- Parameters and formulas ---
    /// Adds or changes a parameter, and everything whose formula uses it.
    virtual CommandResult SetGlobalParameter(std::string_view name, std::string_view expression) = 0;
    /// The same for several parameters, as one undo step.
    virtual CommandResult SetGlobalParameters(const std::vector<ParameterInput>& parameters) = 0;
    /// Parameters, records and formulas of features, as one undo step.
    virtual CommandResult ChangeParameters(const ParameterChange& change) = 0;
    /// Fails while a formula uses the parameter.
    virtual CommandResult RemoveGlobalParameter(std::string_view name) = 0;
    /// Also changes the name in every formula.
    virtual CommandResult RenameGlobalParameter(std::string_view name, std::string_view newName) = 0;
    [[nodiscard]] virtual std::vector<GlobalParameter> ListGlobalParameters() const = 0;
    [[nodiscard]] virtual kernel::Result<double> EvaluateFormula(std::string_view formula) const = 0;
    /// Places along a sketch curve that is given by an equation.
    [[nodiscard]] virtual kernel::Result<std::vector<kernel::Vec2>> EvaluateCurve(const CurveEquation& equation) const = 0;

    // --- Configurations: several versions of the part ---
    /// The table is up to date: a change to the model also goes into the row of the active configuration.
    [[nodiscard]] virtual ConfigurationTable Configurations() const = 0;
    /// Replaces the table and shows its active configuration, in one undo step. A row that leaves a
    /// column out gets the current value. An empty table ends the use of configurations.
    virtual CommandResult SetConfigurations(ConfigurationTable table) = 0;
    /// Changes the model to another configuration.
    virtual CommandResult ActivateConfiguration(std::string_view name) = 0;

    // --- Rules ---
    [[nodiscard]] virtual std::vector<DesignRule> Rules() const = 0;
    /// Replaces the rules and runs them, in one undo step. From then on they run after every
    /// command, and a command that a rule refuses fails.
    virtual CommandResult SetRules(std::vector<DesignRule> rules) = 0;

    // --- Records: what other parts of the program keep in the document, such as annotations ---
    /// Empty when there is no such record.
    [[nodiscard]] virtual std::string Record(std::string_view name) const = 0;
    /// Replaces a record in one undo step, without a change to the model. An empty text removes it.
    virtual CommandResult SetRecord(std::string_view name, std::string text) = 0;
    /// The same for several records at once, by their names.
    virtual CommandResult SetRecords(std::map<std::string, std::string> texts) = 0;
    /// From now on only this record can change, and every other command fails, until another document
    /// takes the place of this one. For a presentation, which shows a model that is in another file.
    virtual void AllowOnlyRecord(std::string_view name) = 0;

    // --- Animation ---
    [[nodiscard]] virtual Animation GetAnimation() const = 0;
    /// Replaces the animation that is saved with the document. The model does not change.
    virtual CommandResult SetAnimation(Animation animation) = 0;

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
    /// Its origin is the center inside the outer border, from where the offsets of new features count.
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

    /// A document of its own with the same content and nothing to undo. It shares the geometry, so
    /// this is quick. Another thread may use the copy.
    [[nodiscard]] virtual std::unique_ptr<ICommandSession> Copy() const = 0;

    /// Takes over the content of `changed`, a copy of this document that was worked on, in one undo
    /// step with this name.
    virtual CommandResult Adopt(std::string_view commandName, const ICommandSession& changed) = 0;

    /// Replaces the document by an empty one and clears undo.
    virtual void Reset() = 0;

    /// Continues with a document that was set aside, or with an empty one, and sets this one aside.
    /// This is quick, because nothing is built again.
    [[nodiscard]] virtual std::unique_ptr<SetAsideDocument> Exchange(std::unique_ptr<SetAsideDocument> next) = 0;

    /// Identifies the current content. It changes with every command, and undoing the command
    /// brings the earlier value back, so equal values mean equal content,
    /// also between documents.
    [[nodiscard]] virtual std::uint64_t ContentId() const = 0;
};

} // namespace spark3d::document
