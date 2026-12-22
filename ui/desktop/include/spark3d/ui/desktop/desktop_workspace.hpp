#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/desktop/spacemouse_controller.hpp"
#include "spark3d/ui/shell/workspace_host.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMainWindow>
#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace spark3d::sheetmetal {
struct FlatPattern2D;
}

namespace spark3d::ui::desktop {

class ViewCubeWidget;
class MarkingMenuWidget;
class ParameterDialog;
class SketchCanvas;

/// Autodesk Inventor-style Qt 6 desktop workspace:
/// - Tabbed Ribbon toolbar (3D Model, Sketch, Inspect, Simulate, Presentation)
/// - Left-side collapsible Model Browser tree
/// - Top-right ViewCube navigation widget
/// - Right-side dockable Property Panel
class DesktopWorkspace : public QMainWindow, public shell::WorkspaceHost {
    Q_OBJECT

public:
    explicit DesktopWorkspace(document::ICommandSession& session, QWidget* parent = nullptr);

    /// Moves the shared ViewportWidget into this workspace without recreating it.
    void AttachViewport(viewport::ViewportWidget* viewport);
    void RefreshFromDocument();
    /// Runs a command by its registry id, such as "model.hole".
    void ExecuteRegistryCommand(const QString& commandId);

    /// Opens a SPARK3D document or imports a STEP, IGES or BREP file, without asking about
    /// unsaved changes. Shows the reason and keeps the current document when that fails.
    bool OpenFile(const QString& file);
    /// Offers to save unsaved changes. False when the user cancels, and the document must stay.
    [[nodiscard]] bool ConfirmDiscard();
    [[nodiscard]] bool IsModified() const;
    /// Treats the current content as saved, for example after creating the start document.
    void MarkSaved();

    // --- For the tablet interface, which shares the commands and the open sketch ---
    [[nodiscard]] std::vector<shell::HostCommand> Commands() const override;
    bool RunCommand(const std::string& name) override;
    void StartSketch(int standardPlane) override;
    void EditSketch(const std::string& featureId) override;
    [[nodiscard]] shell::HostSketchState SketchState() const override;
    [[nodiscard]] std::string LastSketchId() const override { return lastSketchId_; }
    void UseSketchByTouch(bool on) override;
    void PaintSketch(QPainter& painter, int width, int height) override;
    void TouchSketch(shell::SketchTouch touch, double x, double y) override;
    void PanSketch(double dx, double dy) override;
    void ZoomSketch(double x, double y, double factor) override;
    [[nodiscard]] std::string Appearance() const override { return activeAppearanceId_.toStdString(); }
    void SetAppearance(const std::string& presetId) override;

signals:
    void StatusMessage(const QString& message);
    void DocumentMutated();
    void ModeSwitchRequested();
    /// The document's name, with a star while it has unsaved changes.
    void DocumentTitleChanged(const QString& title);
    /// A sketch was opened or closed, or its tool, selection or constraint status changed.
    void SketchStateChanged();

private:
    void BuildQuickAccessToolbar();
    void BuildShortcuts();
    void BuildRibbon();
    void BuildPartTab();
    void BuildSketchTab();
    void BuildAssembleTab();
    void BuildSheetMetalTab();
    void BuildSurfacesTab();
    void BuildDrawingTab();
    void BuildVisualizeTab();
    void BuildInspectTab();
    void BuildSimulateTab();
    void BuildPresentationTab();
    void BuildStatusBarAndDocumentTabs();
    /// Shows the sketch in place of the 3D view and switches the modeling commands off.
    void EnterSketchMode();
    void ExitSketchMode();
    void BuildModelBrowser();
    void BuildPropertyPanel();
    void ApplyInventorStyle();
    void OnSelectionChanged(const viewport::SelectionInfo& sel);
    void PositionViewCube();

    // Every modeling command goes through these, so that success is only reported for a change
    // that the document has committed.
    /// Adds the feature. Shows `success`, or the reason why the document refused it.
    bool Commit(const document::FeatureNode& feature, const QString& success);
    bool Report(const document::CommandResult& result, const QString& success);
    void Refuse(const QString& reason);
    /// False, with `request` shown, unless something of this kind is selected.
    bool RequireSelection(viewport::SelectionKind kind, const QString& request);
    /// The selected body, or the only one there is. Shows `request` when neither exists.
    std::optional<std::string> TargetBody(const QString& request);
    /// False, with a message, while the document has no body.
    bool RequireBodies();
    /// Shows whether a file was written. Unlike Report, it does not count as a document change.
    void ReportFile(const kernel::Result<bool>& result, const QString& success);
    /// Runs the assembly sequencer on a worker thread. Empty when the user cancels.
    std::optional<std::vector<std::string>> SequenceBodies();
    [[nodiscard]] document::FeatureNode NewFeature(document::FeatureType type, const char* name) const;
    [[nodiscard]] document::FeatureNode OnSelectedFace(document::FeatureType type, const char* name) const;
    /// A place beside all bodies for a new one that reaches back from there by `reach`.
    [[nodiscard]] kernel::Vec3 FreeSpot(double reach = 0.0) const;

    struct FacePair {
        QComboBox* fixed = nullptr;
        QComboBox* moving = nullptr;
        void ApplyTo(document::FeatureNode& f) const;
    };
    /// Lets the user pick a face on each of two bodies. Empty when there are not enough bodies.
    std::optional<FacePair> AddFacePair(ParameterDialog& dialog, bool flatOnly);
    QComboBox* AddAxisChoice(ParameterDialog& dialog, const QString& label) const;
    /// Appends the work features of this type to a choice, with their feature ID as item data.
    void AddReferences(QComboBox* choice, document::FeatureType type) const;

    void OnRevolve();
    void OnSweep();
    void OnLoft();
    void OnDraft();
    void OnThread();
    void OnRib();
    void OnWorkPlane();
    void OnWorkAxis();
    void OnWorkPoint();
    void OnRectangularPattern();
    void OnCircularPattern();
    void OnMirror();
    void OnPlaceComponent();
    void OnPlaceFastener();
    void OnConstrain();
    void OnJoint();
    void OnAnalyzeInterference();
    void OnShowBom();
    void OnSheetMetalFace();
    void OnSheetMetalFlange();
    void OnSheetMetalHem();
    void OnShowFlatPattern();
    /// Unfolds the selected sheet metal part. Shows the reason when that is not possible.
    std::optional<sheetmetal::FlatPattern2D> FlatPatternOfSelection();
    void OnExportFlatPattern();
    void OnBoundaryPatch();
    void OnLoftSurface();
    void OnExtendSurface();
    void OnTrimSurface();
    void OnStitch();
    void OnThicken();
    void OnMesh();
    void OnOpen();
    bool OnSave();
    bool OnSaveAs();
    bool SaveTo(const QString& file);
    /// Clears the document after ConfirmDiscard. `name` holds %1 for the running number.
    bool StartNewDocument(const QString& name);
    void UpdateDocumentTitle();
    [[nodiscard]] kernel::Result<document::DocumentState> ImportFile(const QString& file) const;
    [[nodiscard]] QString BodiesWithAnotherSize(const document::DocumentState& saved) const;
    void OnExportStl();
    void OnExportStep();
    void OnAddBox();
    void OnAddCylinder();
    void OnNewPart();
    void OnNewAssembly();
    void OnNewDrawing();
    void OnNewPresentation();
    void OnMaterialChanged(int index);
    void OnAppearanceChanged(int index);
    void SelectRibbonTabByName(const QString& tabTitle);
    void OnHoleWizard();
    void OnShellSelected();
    void OnDeleteFaceHeal();
    void OnShowParameterTable();
    void OnPushPullSelected();
    void OnFilletSelected();
    void OnChamferSelected();
    void OnUndo();
    void OnRedo();
    void OnShowStoryboard();
    void OnShowMbomBop();
    void OnShowSpaceMouseSettings();
    void RegisterSpaceMouseRawInput();
    void DispatchSpaceMouseCommand(const QString& commandId);
    void OnPublishHtml();
    void OnPublishPdf();
    void OnBrowserItemClicked(QTreeWidgetItem* item, int column);

    void OnStartFaceSketch();
    void StartSketchAt(document::FeatureNode place);
    void OpenSketch(const document::FeatureNode& place, document::SketchData contents);
    /// Puts the sketch into the document and closes it. False when the document refused it, and
    /// the sketch stays open.
    bool OnFinishSketch();
    void OnCancelSketch();
    void OnSketchEscape();
    void ShowSketchCanvas(bool show);
    void SketchUndo(bool redo);
    void FitSketch();
    [[nodiscard]] bool SketchHasChanges() const;
    void UpdateSketchDofStatus();
    void UpdateSketchButtons();
    /// Runs a command of the open sketch. False when there is no such command.
    bool RunSketchCommand(const std::string& id);
    /// Shows `success`, or the reason why the sketch refused an edit.
    bool EditedSketch(const std::string& error, const QString& success);
    bool RequireSketchSelection();
    void OnSketchDimension();
    void OnEditDimension(int constraintId);
    void OnSketchOffset();
    void OnSketchMove(bool copyByDefault);
    void OnSketchRotate();
    void OnSketchPatternRectangular();
    void OnSketchPatternCircular();

    /// What a solid made from a sketch does with the bodies that are already there.
    struct ResultChoice {
        QComboBox* operation = nullptr;
        QComboBox* body = nullptr;
        void ApplyTo(document::FeatureNode& f) const;
    };
    [[nodiscard]] bool HasSketch() const;
    QComboBox* AddSketchChoice(ParameterDialog& dialog) const;
    ResultChoice AddResultChoice(ParameterDialog& dialog, const QComboBox* sketches) const;
    void OnExtrude();
    void OnRevolveSketch();

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    document::ICommandSession& session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    viewport::SelectionInfo selection_;
    QWidget* viewportHost_ = nullptr;
    QVBoxLayout* viewportLayout_ = nullptr;
    ViewCubeWidget* viewCube_ = nullptr;
    QWidget* navBar_ = nullptr;
    MarkingMenuWidget* markingMenu_ = nullptr;

    SketchCanvas* sketchCanvas_ = nullptr; // Created with the first sketch
    bool inSketch_ = false;
    bool sketchByTouch_ = false;
    document::FeatureNode openSketch_; // Without an ID while the sketch is new
    std::string lastSketchId_;
    int sketchTabIndex_ = -1;
    std::vector<QToolButton*> sketchButtons_;
    std::vector<QWidget*> modelControls_; // Switched off while sketching

    QTabWidget* ribbon_ = nullptr;
    QTreeWidget* modelBrowser_ = nullptr;
    QToolButton* activeDocTab_ = nullptr;
    QComboBox* materialCombo_ = nullptr;
    QComboBox* appearanceCombo_ = nullptr;
    QString activeMaterialName_ = QStringLiteral("Generic");
    double activeMaterialDensityKgM3_ = 1000.0;
    QString activeAppearanceId_ = QStringLiteral("default");
    int docCounter_ = 1;
    QString documentPath_; // Empty until the document is saved
    QString documentName_ = QStringLiteral("Part1");
    QString documentTitle_;
    std::uint64_t savedContentId_ = 0;
    QString savedMaterialName_;
    QString savedAppearanceId_;
    std::vector<QAction*> sketchShortcuts_; // Active only while sketching
    std::vector<QAction*> modelShortcuts_;  // Active only while not sketching
    QLabel* selectionLabel_ = nullptr;
    QLabel* metricsLabel_ = nullptr;
    QLabel* errorLabel_ = nullptr;
    QDoubleSpinBox* offsetSpin_ = nullptr;
    QDoubleSpinBox* filletSpin_ = nullptr;
    QDoubleSpinBox* chamferSpin_ = nullptr;
    QLabel* dofStatusLabel_ = nullptr;
    bool spaceMouseRegistered_ = false;
    SpaceMouseController spaceMouse_;
};

} // namespace spark3d::ui::desktop
