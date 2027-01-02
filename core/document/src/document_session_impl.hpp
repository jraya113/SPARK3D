#pragma once

#include "assembly_model.hpp"
#include "body_record.hpp"
#include "molded_features.hpp"
#include "rebuild_checkpoints.hpp"
#include "target_bodies.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/sheet_metal_style.hpp"

#include <TDocStd_Application.hxx>
#include <TDocStd_Document.hxx>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the sources of DocumentSession share. `session_*.cpp` have its commands, and `feature_evaluation.cpp`
// builds a feature. Private to core/document.

namespace spark3d::document {

/// Everything that undo and rollback restore. Copies are cheap: shapes are immutable and
/// shared, so a copy holds references to geometry instead of duplicating it.
struct DocumentSnapshot {
    std::vector<FeatureNode> features;
    std::vector<BodyRecord> bodies;
    std::vector<BoundaryGroupBinding> boundaryGroups;
    ParameterTable globalParams;
    ConfigurationTable configurations;
    std::vector<DesignRule> rules;
    std::map<std::string, std::shared_ptr<const std::string>, std::less<>> records;
    Animation animation;
    int nextFeatureNum = 1;
    int nextBodyNum = 1;
    std::uint64_t contentId = 0;
};

inline constexpr const char* kModelIsElsewhere = "The model is in a file of its own. Open that file to change it";

/// Empty if features of this type read `name`, otherwise a message that lists the valid names.
[[nodiscard]] std::string UnknownParameterError(FeatureType type, std::string_view name);
[[nodiscard]] std::string UnknownParameterError(const FeatureNode& f);

/// A feature as messages name it.
[[nodiscard]] std::string NameOf(const FeatureNode& f);

struct DocumentSession::Impl : DocumentSnapshot {
    Handle(TDocStd_Application) app;
    Handle(TDocStd_Document) doc;

    // 1-to-1 mirror stacks aligned with OCAF's Undo / Redo delta list.
    std::vector<DocumentSnapshot> undoStack;
    std::vector<DocumentSnapshot> redoStack;

    bool inTransaction = false;
    std::string editedFeatureId;              // Empty unless a feature is being edited
    std::optional<DocumentSnapshot> unedited; // The whole document while a feature is being edited
    SketchSolveFunction solveSketch;
    PartLoader loadPart; // Without one, the files are read each time.
    SpaceSolveFunction solveSpace;
    int ocafRevision = 0;

    /// What features did to their bodies, for the patterns that repeat them. Filled when asked for
    /// and emptied whenever the model is built again.
    mutable std::map<std::string, std::vector<ToolStep>> steps;

    std::string onlyRecord; // See AllowOnlyRecord

    std::map<std::string, std::string> constraintErrors; // By feature ID, from the last rebuild

    /// The bodies of the components as they were placed last, so that a rebuild does not look at
    /// every face of every part again.
    struct PlacedBody {
        FeatureNode feature;
        BodyRecord body;
    };
    std::map<std::string, PlacedBody> placedBodies; // By feature ID
    std::map<std::string, kernel::Shape> madeAhead; // The same, only during a rebuild
    RebuildCheckpoints checkpoints;

    Impl();
    BodyRecord* FindBody(std::string_view id);
    const BodyRecord* FindBody(std::string_view id) const;
    FeatureNode* FindFeature(std::string_view id);
    const FeatureNode* FindFeature(std::string_view id) const;

    [[nodiscard]] DocumentSnapshot Capture() const { return *this; }

    void Restore(const DocumentSnapshot& snapshot);
    void CountInOcaf();

    /// Faces of boundary groups that `before` still had and this document does not.
    std::vector<std::string> LostReferences(const DocumentSnapshot& before) const;

    bool ValidateAllBodies(std::string& errorOut) const;

    /// Evaluates a feature like EvaluateFeature and also finds out what it joined and cut.
    CommandResult EvaluateSteps(FeatureNode& f, std::vector<BodyRecord>& targetBodies) const;

    kernel::Result<std::vector<ToolStep>> StepsOf(const std::string& featureId) const;

    CommandResult EvaluateFeature(FeatureNode& f, std::vector<BodyRecord>& targetBodies,
                                  std::vector<ToolStep>* stepsOut = nullptr) const;

    /// The part of EvaluateFeature for the features of EvaluateShapeOperation.
    CommandResult EvaluateShape(FeatureNode& f, TargetBodies& targets, std::vector<ToolStep>* stepsOut) const;

    /// The component that this body is.
    const FeatureNode* ComponentWith(std::string_view bodyId) const;

    [[nodiscard]] static AssemblyModel ModelOf(const std::vector<FeatureNode>& features,
                                               const std::vector<BodyRecord>& bodies);

    /// Moves the components to where all constraints hold. True when one of them moved.
    bool SolveConstraints(const std::vector<BodyRecord>& modeled);

    /// Puts a component where it was in the last rebuild, if it has not changed since.
    std::optional<CommandResult> PlaceAgain(const FeatureNode& f, std::vector<BodyRecord>& targetBodies) const;

    /// The body of a component in the last rebuild, or null when it has changed since.
    const BodyRecord* LastPlaced(const FeatureNode& f) const;

    /// Places the components from feature `first` on that are new or have moved, all at once.
    void PlaceAhead(std::size_t first);

    /// Builds the bodies anew, from the first feature that changed on. A feature that fails leaves the bodies as they are and
    /// keeps its error. `failedFeatureIds` lists the ones that did not fail before.
    CommandResult RebuildAllBodies(LaterFailures failures = LaterFailures::Refuse);

    CommandResult EvaluateAll(std::vector<BodyRecord>& rebuiltBodies);

    /// Evaluates one feature of a rebuild, unless it is left out.
    RebuiltFeature EvaluateNext(FeatureNode& f, bool isRepeated, std::vector<BodyRecord>& rebuiltBodies);

    /// Adds what a feature did to the result of a rebuild.
    static void Report(const RebuiltFeature& rebuilt, CommandResult& result);

    /// A failure that names the features which cannot be rebuilt, with the reason for the first.
    CommandResult Failed(const std::vector<std::string>& ids) const;

    std::vector<FeatureNode>::iterator Locate(std::string_view id);

    /// Where the End of Part marker is: before this feature.
    std::vector<FeatureNode>::iterator EndOfPart();

    /// Fills in the ID of a new feature and of the body that it makes.
    [[nodiscard]] FeatureNode Prepared(FeatureNode f) const;

    /// Computes a prepared feature and puts it at the end of the part. Call it in a transaction.
    CommandResult Append(FeatureNode feature);

    /// Puts an element of a molded part in front of the features that finish the part.
    CommandResult InsertElement(FeatureNode element, const MoldedPlace& place);

    /// `f` as the new state of a feature that is in the history already.
    [[nodiscard]] FeatureNode Prepared(FeatureNode f, const FeatureNode& current) const;

    /// The features that take part in the model now.
    [[nodiscard]] std::vector<FeatureNode> WithoutFailed() const;

    [[nodiscard]] kernel::Result<FeaturePreview> PreviewConstraint(const FeatureNode& constraint) const;

    /// The feature that takes this parameter from another file, or null.
    [[nodiscard]] const FeatureNode* SourceOf(std::string_view parameter) const;

    /// Why this parameter cannot be changed here, or nothing.
    [[nodiscard]] std::string Locked(std::string_view parameter) const;

    /// Takes what a derived feature shows from its file. Something that is gone there stays as it was,
    /// and the feature gets an error when it is evaluated. Returns why it cannot be used, or nothing.
    [[nodiscard]] std::string TakeSource(FeatureNode& f, bool* parametersChanged = nullptr);

    /// Counts a body ID as used, so that no later feature gets it.
    void Claim(const std::string& bodyId);

    /// The same as ApplyFormulas, for the dimensions of a 3D sketch.
    [[nodiscard]] std::string ApplySizes(FeatureNode& f, bool* changed) const;

    [[nodiscard]] FormulaValue FormulaValues() const;
    static void Take(FeatureNode& f, const SheetFollower& follower);

    /// Gives the folds of a sheet the values that go with its new thickness and radius.
    void FoldsFollow(const FeatureNode& before, const FeatureNode& after, const SheetRule& rule);

    /// Computes the parameters that have a formula. Returns what is wrong, or nothing.
    [[nodiscard]] std::string ApplyFormulas(FeatureNode& f, bool* changed = nullptr) const;

    /// Writes what the model is now into the row of the active configuration, and drops the columns
    /// whose parameter or feature is gone.
    void KeepConfiguration();

    void RenameInConfigurations(std::string_view name, std::string_view newName);

    /// Fills in the cells that are missing. Returns why the table cannot be used, or nothing.
    [[nodiscard]] std::string Complete(ConfigurationTable& table) const;

    /// True when `f` is made with, or attached to, something that `maker` made.
    static bool Uses(const FeatureNode& f, const FeatureNode& maker);

    /// Changes the model to the active configuration.
    CommandResult ApplyConfiguration();

    /// Rebuilds after features were suppressed. Whatever needs one of them goes along with it.
    CommandResult RebuildWithSuppressed();

    /// Of the features that failed, suppresses those that need a suppressed one. Returns the others.
    std::vector<std::string> SuppressDependents(CommandResult& result);

    /// True for a component that is not loaded, and for what went along with one.
    bool IsLeftOut(const FeatureNode& f) const;

    /// Suppresses a feature, or brings it back with those that went along with it. Those in
    /// `decided` stay as they are.
    void Suppress(FeatureNode& f, bool suppress, const std::map<std::string, bool>& decided);

    /// Lets the rules change parameters and features until they agree. Does not rebuild, but sets
    /// `changed` when that is needed.
    CommandResult RunRules(bool& changed);

    /// Makes sure that the model follows the rules, whatever the command did.
    CommandResult EnforceRules();

    [[nodiscard]] std::string ApplyAllFormulas();

    /// Takes everything that is derived from other files as it is there now, and all that depends on it.
    [[nodiscard]] std::string TakeAllSources();

    /// Computes every formula again after the parameters changed, and rebuilds if that matters.
    CommandResult ParametersChanged();

    /// Calls `visit` with the equation of every sketch curve that has one.
    template <typename Visit>
    void ForEachEquation(const Visit& visit);

    /// Where the formula of a parameter or a sketch dimension is kept, see FormulaLink. Null when there is no such value.
    static std::string* FormulaOf(FeatureNode& f, const std::string& parameter);

    /// Calls `visit` with every formula of a feature or a sketch dimension.
    template <typename Visit>
    void ForEachFormula(const Visit& visit);
};

} // namespace spark3d::document
