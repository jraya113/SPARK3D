#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/drawing/drawing_editor.hpp"
#include "spark3d/electronics/board_update.hpp"
#include "spark3d/electronics/device.hpp"
#include "spark3d/electronics/wiring.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/ui/desktop/spacemouse_controller.hpp"
#include "spark3d/ui/desktop/view_settings.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/shell/workspace_host.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QMainWindow>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QColor;
class QComboBox;
class QDockWidget;
class QFileSystemWatcher;
class QFrame;
class QGridLayout;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QDialog;
class QListWidget;
class QMenu;
class QTimer;
class QTabBar;
class QTabWidget;
class QToolBar;
class QToolButton;
class QAction;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace spark3d::sheetmetal {
struct FlatPattern;
}

namespace spark3d::document {
struct PointCloudLink;
}

namespace spark3d::io {
struct PointCloud;
struct AssemblyDocument;
} // namespace spark3d::io

namespace spark3d::mbd {
struct Annotation;
struct AnnotationSet;
struct Reference;
}

namespace spark3d::ui::help {
class HelpPopup;
}

namespace spark3d::ui::desktop {

class AssistantConnection;
class VoiceControl;
class DrawingCanvas;
class PdmPage;
class PdmTouchWindow;
class AliasBox;
class CommandCatalog;
class DecalImages;
struct AppOptions;
struct DocumentPicture;
struct CatalogCommand;
class RecoveryStore;
struct RecoveredDocument;
class RenderPage;
struct RenderSettings;
class ViewCubeWidget;
class MarkingMenuWidget;
class ParameterDialog;
class ValueBox;
class FormulaReader;
class SketchCanvas;
struct PickField;
struct RibbonItem;
class FeatureForm;
class Aircraft;
class SectionTool;
class PlaceTool;
class MoveTool;
class AssembleTool;
class RelationMarks;
class Simulation;
class FlightPlayer;
class RocketPanel;
class TitleLabel;

/// Autodesk Inventor-style Qt 6 desktop workspace:
/// - Quick access row and tabbed Ribbon toolbar, whose panels fold when space is short
/// - Left-side Model Browser tree with the feature history
/// - Command panels, a navigation bar and a mini toolbar over the 3D view
/// - A view cube that turns the model
class DesktopWorkspace : public QMainWindow, public shell::WorkspaceHost {
    Q_OBJECT

public:
    explicit DesktopWorkspace(document::ICommandSession& session, QWidget* parent = nullptr);

    /// Does what a report of a 3D mouse says. Movements are only remembered here, and moved by the
    /// timer, so that the speed does not depend on how often the device reports.
    void OnSpaceMouseReport(const SpaceMousePacket& packet);
    /// Moves the shared ViewportWidget into this workspace without recreating it.
    void AttachViewport(viewport::ViewportWidget* viewport);
    /// Replaces what shows a file in the file manager of the computer, such as in a test.
    void SetFolderOpener(std::function<bool(const QString& file)> open) { openFolder_ = std::move(open); }
    /// Gives the mouse and the background of the shared viewport back to its next owner.
    void ReleaseViewport();
    /// Reads a part, or takes the one that was read before when its file is still the same.
    [[nodiscard]] std::shared_ptr<const document::ComponentPart> LoadedPart(const std::string& file, const std::string& version) {
        return components_.Load(file, version);
    }
    /// Shows a form of the document in a window that stays open.
    void OpenForm(const std::string& name);
    /// Those that the user wants to see with the document.
    void OpenFormsOfDocument();
    void RefreshFromDocument();
    /// Shows the column for docked panels where there is a document to work on, if the user wants one.
    void ShowPanelColumn();
    /// Runs a command by its registry id, such as "model.hole".
    void ExecuteRegistryCommand(const QString& commandId);
    /// Its own material, that of its file for a placed part, or else that of the document.
    [[nodiscard]] materials::Material MaterialOfBody(const std::string& bodyId) const;

    /// A body of a model that a drawing shows.
    struct DrawnBody {
        std::string id; // In the drawing
        QString name;
        QString step{}; // That made it, unless the body has a name of its own. "Solid8" says little.
        [[nodiscard]] QString Label() const { return step.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(step, name); }
    };

    /// Opens a SPARK3D document or imports a STEP, IGES or BREP file, without asking about
    /// unsaved changes. Shows the reason and keeps the current document when that fails.
    bool OpenFile(const QString& file);
    /// The same in a tab of its own. A file that is open already is shown again.
    bool OpenInTab(const QString& file);
    /// Offers what a crash left. For the start of the program.
    void OfferRecovery();
    /// Shows the Home page, unless the user wants to begin with an empty part.
    void ShowStartPage();
    /// Copies unsaved changes into the recovery folder now, as the timer does every few minutes.
    void SaveForRecovery();
    /// For tests.
    void SetRecoveryFolder(const QString& folder);
    /// Adds the curves of a DXF, SVG or PDF file to the open sketch, after asking how.
    bool InsertDrawing(const QString& path);
    /// Adds the points of an Excel or CSV file to the open sketch, after asking how to join them.
    bool InsertPoints(const QString& path);
    /// Puts a picture under the open sketch, after asking for its size.
    bool InsertPicture(const QString& path);
    /// Puts a picture on a face, after asking where. False when the file cannot be used or the user cancels.
    bool AddDecal(const QString& path);
    /// Offers to save unsaved changes. False when the user cancels, and the document must stay.
    [[nodiscard]] bool ConfirmDiscard(bool forgetsRecovery = true);
    /// The same for every open document, before the program ends.
    [[nodiscard]] bool ConfirmDiscardAll();
    [[nodiscard]] bool IsModified() const;
    /// Of the shown document. They are only left out of the 3D view.
    /// What a body or a part is called in the browser.
    [[nodiscard]] QString NameOfPart(const std::string& bodyId) const;
    /// The same without the name that the user gave it in the browser.
    [[nodiscard]] QString UsualNameOf(const std::string& bodyId) const;
    [[nodiscard]] const std::set<std::string>& HiddenBodies() const noexcept { return hiddenBodies_; }
    /// The bodies that do not look like the rest of the document.
    [[nodiscard]] const std::vector<viewport::BodyLook>& BodyLooks() const noexcept { return bodyLooks_; }
    /// How the document shows lengths and takes them when they are typed.
    [[nodiscard]] document::LengthUnit Unit() const;
    /// The program that reads parts of SolidWorks and Inventor, when it is not beside the app.
    void SetCadmpegProgram(std::filesystem::path program) { cadmpegProgram_ = std::move(program); }
    /// The program that writes DWG files, when it is not beside the app.
    void SetDwgProgram(std::filesystem::path program) { dwgProgram_ = std::move(program); }
    /// The program that simulates circuits, when it is not beside the app.
    void SetCircuitProgram(std::filesystem::path program) { circuitProgram_ = std::move(program); }
    /// The folder with the aircraft to start from, and the program that calculates the airflow. Without
    /// a call, both are looked for beside the app.
    void SetAircraftFiles(std::filesystem::path designs, std::filesystem::path program) {
        designsFolder_ = std::move(designs);
        airflowProgram_ = std::move(program);
    }
    /// Treats the current content as saved, for example after creating the start document.
    void MarkSaved();

    /// Selects an item in the 3D view, or adds it to what is selected.
    void Select(const viewport::SelectionInfo& item, bool add = false);
    /// Command panels open over `host`, at its right edge. Null puts them back over the 3D view.
    void SetPanelHost(QWidget* host);
    /// Shows the home view of the document.
    void GoHome(bool animate);
    /// Switches between the light and the dark interface.
    void ApplyTheme(bool dark);

    // --- For the tablet interface, which shares the commands and the open sketch ---
    [[nodiscard]] std::vector<shell::HostCommand> Commands() const override;
    bool RunCommand(const std::string& name) override;
    [[nodiscard]] bool WantsPicks() const override;
    void AddStep(const std::function<document::FeatureNode()>& start) override;
    void EditStep(const std::string& featureId) override;
    void DeleteStep(const std::string& featureId) override;
    void SuppressStep(const std::string& featureId) override;
    void MoveStep(const std::string& featureId, const std::string& beforeId) override;
    void StartSketch(int standardPlane) override;
    void EditSketch(const std::string& featureId) override;
    [[nodiscard]] shell::HostSketchState SketchState() const override;
    [[nodiscard]] std::string LastSketchId() const override { return lastSketchId_; }
    [[nodiscard]] shell::HostSheetState SheetState() const override;
    void OnSheet(shell::SheetAction action) override;
    void ShowSheet(int index) override;
    [[nodiscard]] shell::HostRenderState RenderState() const override;
    void ShowRenderPage(bool show) override;
    [[nodiscard]] std::vector<shell::HostControl> RenderControls(shell::RenderPanel panel) const override;
    void SetRenderControl(const std::string& id, double value) override;
    [[nodiscard]] std::vector<shell::HostMaterial> RenderMaterials() const override;
    void SearchRenderMaterials(const std::string& text) override;
    void UseRenderMaterial(const std::string& id) override;
    [[nodiscard]] QImage RenderMaterialPicture(const std::string& id) const override;
    void SetRenderMargins(double left, double top, double right, double bottom) override;
    void TurnRender(double dx, double dy) override;
    void UseByTouch(bool on) override;
    void PointWith(shell::Pointer pointer) override;
    void PaintPage(QPainter& painter, int width, int height) override;
    void TouchPage(shell::PageTouch touch, double x, double y) override;
    void PanPage(double dx, double dy) override;
    void ZoomPage(double x, double y, double factor) override;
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
    /// The panel of a command was opened or closed.
    void PanelStateChanged();
    /// What is selected in the model has changed.
    void SelectionShown();
    /// The drawing sheet was opened or closed, or its tool, selection or sheets changed.
    void SheetStateChanged();
    /// The drawing sheet looks different now.
    void SheetRedrawn();
    /// Something on the page of the Render tab is another one now.
    void RenderChanged(shell::RenderChange what);

private:
    void BuildQuickAccessToolbar();
    void BuildShortcuts();
    /// Collects every command, with what the user has changed about it.
    void BuildCatalog();
    /// Whether the letters of this command mean something with what is open now.
    [[nodiscard]] bool WorksHere(const CatalogCommand& command) const;
    QAction* MakeKeyAction(const CatalogCommand& command);
    /// Takes over the keys, the own panel and the names of keys in tooltips.
    void ApplyCustomization();
    void ShowOwnPanel();
    /// Runs a command of the registry, or presses the button that has this name.
    void RunCatalogCommand(const QString& id);
    void PressInRibbon(QObject* control, const QString& name);
    void RunDelete();
    void OnCustomize(int page);
    /// The commands that the user has put around the pointer, if any.
    [[nodiscard]] std::optional<std::array<QString, 8>> OwnMenu(shell::SelectionContext selection, bool sketch) const;
    void BuildToolsTab();
    [[nodiscard]] const AppOptions& Options() const;
    void OnApplicationOptions();
    void ApplyOptions(const AppOptions& options);
    void UseOptions();
    void OnDocumentSettings();
    void BuildRibbon();
    QMenu* BuildFileMenu(QWidget* parent);
    void BuildPartTab();
    void BuildSketchTab();
    void BuildAssembleTab();
    void BuildDesignTab();
    void BuildRocketTab();
    void BuildRocketPanel();
    void OnRocketFlight();
    void PlayRocketFlight();
    void OnFinStrength();
    void OnRocketAirflow();
    void StopRocketFlight();
    void BuildSheetMetalTab();
    void BuildDrawingTab();
    void BuildRenderTab();
    void BuildPdmTab();
    void MakePdmPage();
    void ShowPdm(bool show);
    void ShowPdmByTouch();
    void LeavePdmByTouch();
    void RunPdm(int command); // A PdmCommand
    void UpdatePdmButtons();
    /// Asks before a save changes a copy from a vault that is not checked out.
    [[nodiscard]] bool MayWriteTo(const QString& file);
    /// Whether the vault takes this new document, with a question where it goes. Nothing to go on with the save dialog.
    std::optional<bool> SaveNewIntoVault();
    /// The files on this computer that the document refers to.
    [[nodiscard]] std::vector<QString> FilesItUses() const;
    void BuildInspectTab();
    void BuildAnnotateTab();
    void BuildManageTab();
    void BuildViewTab();
    void BuildSimulateTab();
    void BuildElectronicsTab();
    void BuildAircraftTab();
    /// A flight is only played while its tab is open.
    void ShowAircraft(bool show);
    void BuildPresentationTab();
    void BuildStatusBarAndDocumentTabs();
    /// Shows the sketch over the 3D view and switches the modeling commands off.
    void EnterSketchMode();
    void ExitSketchMode();
    void OnSelectionChanged(const viewport::SelectionInfo& selection);
    void PositionOverlays();

    // The page shown before a document is opened, with the recent files
    void BuildHomePage();
    void ShowHome(bool show);
    void AddRecentFile(const QString& file);
    /// After the file got another name.
    static void MoveRecentFile(const QString& from, const QString& to);
    /// Where the picture of a document for the Home page is kept, on this computer only.
    [[nodiscard]] static QString PicturePath(const QString& file);
    [[nodiscard]] static QIcon PictureOf(const QString& file);
    /// Takes one of what is on the screen.
    void KeepPicture(const QString& file);

    // Model browser
    void BuildModelBrowser();
    void FilterBrowser(const QString& text);
    void ShowBrowserMenu(const QPoint& at);
    void RefreshBrowser();
    /// Which rows of the model browser are open, by their group.
    [[nodiscard]] std::map<QString, bool> OpenRows() const;
    QToolButton* MakeBrowserFilter(QWidget* parent);
    void AddBodyActions(QMenu& menu, const std::vector<std::string>& bodies);
    void AddBodyDetails(QMenu& menu, const std::vector<std::string>& bodies);
    void AddSketchActions(QMenu& menu, const document::FeatureNode& sketch);
    void AddPartActions(QMenu& menu, const document::FeatureNode& part);
    void AddDocumentActions(QMenu& menu);
    /// Offers to show a file in the file manager. The entry is gray while `file` is empty.
    void AddLocationAction(QMenu& menu, const QString& file);
    void OnOpenFileLocation(const QString& file);
    /// Changes names, folders or colors as one step for Undo. True when there was nothing to change.
    bool ChangeBrowserNotes(const std::function<void(document::BrowserNotes&)>& change, const QString& success);
    void RenameBody(const std::string& body, const QString& name);
    void RenameFolder(int folder, const QString& name);
    /// The feature of this row, or of all selected rows when it is one of them.
    [[nodiscard]] std::vector<std::string> ChosenFeatures(const QTreeWidgetItem* row) const;
    /// Into a folder, out of all folders (0) or into a new one (negative).
    void PutInFolder(const std::vector<std::string>& features, int folder);
    void ShareSketch(const std::string& sketch, bool shared);
    void ShowSketch(const std::string& sketch, bool shown);
    /// Moves a sketch to the face or plane that is clicked next.
    void RedefineSketch(const std::string& sketch);
    /// An invalid color brings that of the material back.
    void ColorBodies(const std::vector<std::string>& bodies, const QColor& color);
    void ChooseColor(const std::vector<std::string>& bodies);
    void ShowDocumentProperties();
    void ShowBodyProperties(const std::string& bodyId);
    void AddPhysicalPage(QTabWidget* pages, const std::vector<std::string>& bodies) const;
    void EditFeature(const QString& featureId, bool inSteps = false);
    void ToggleSuppressed(const QString& featureId);
    void DeleteFeature(const QString& featureId);
    /// Moves a feature, or the End of Part marker when `featureId` is empty, to right before
    /// another feature. An empty `beforeId` is the end of the history.
    void MoveInHistory(const QString& featureId, const QString& beforeId);
    /// Moves what was dragged to the place in the browser where it was dropped.
    void DropInBrowser(const QPoint& at);
    /// Replaces a feature. When later features fail, the user decides whether to keep the change.
    bool ChangeFeature(const document::FeatureNode& feature, const QString& success);
    [[nodiscard]] QString NamesOf(const std::vector<std::string>& featureIds) const;
    /// The feature that has the keyboard focus in the browser, or an empty string.
    [[nodiscard]] QString FocusedFeature() const;
    void UpdateBodyCount(int count);

    // Mouse, keyboard and tools over the 3D view
    void BuildNavigationBar();
    void BuildMiniToolbar();
    void ShowMiniToolbar();
    void ShowMarkingMenu(const QPoint& at);
    /// The menu while a command panel is open: OK, Cancel and the options of the command.
    void ShowPanelMenu(const QPoint& at);
    /// Runs a "panel." entry of that menu. False for other commands.
    bool RunPanelCommand(const QString& id);
    /// Says beside the pointer what to pick next, when something is missing. `at` is in the view.
    void ShowPickHint(const QPoint& at);

    // Selecting. See selecting.cpp.
    QComboBox* MakeFilterChoice(QWidget* parent);
    /// Clicks select every face of a feature.
    [[nodiscard]] bool SelectsFeatures() const;
    [[nodiscard]] viewport::SelectionFilter ChosenFilter() const;
    /// Puts all faces of their features in the place of single faces.
    [[nodiscard]] std::vector<viewport::SelectionInfo> WithWholeFeatures(const std::vector<viewport::SelectionInfo>& items) const;
    /// Says whether a drag that starts on a body moves it. Otherwise it opens a window to select with.
    void UpdateBodyDrags();
    /// Selects exactly these items, or adds them to the selection.
    void SelectItems(const std::vector<viewport::SelectionInfo>& items);
    void SelectAlso(const std::vector<viewport::SelectionInfo>& items);
    /// What an item is called in a list, such as "Face of Extrusion 1, 20 mm²".
    [[nodiscard]] QString ItemName(const viewport::SelectionInfo& item) const;
    /// Lists everything under a point of the 3D view.
    void ShowSelectOther(const QPoint& inView, const QPoint& globalPos);
    /// Offers that list when the pointer rests on several items.
    void WaitForPause(const QPoint& inView);
    void StopPause();
    void OfferSelectOther();
    void OnItemActivated(const viewport::SelectionInfo& item);
    /// Fills a menu with the rules that fit what is selected.
    void FillSelectMenu(QMenu& menu);
    void OnSelectMore();
    void OnSelectBodies();
    void SelectRegion();
    /// Runs a command that also works while a panel is open.
    bool RunSelectCommand(const std::string& id);
    /// Lets the user click what a number of the panel is to be as long as.
    void MeasureInto(ParameterDialog& panel, ValueBox& box);
    void HidePickHint();
    /// Says the same in the status bar.
    void ShowPrompt();

    // Commands that begin before there is a sketch for them
    enum class FirstShape { None, Rectangle, Circle };
    /// The interface for touch shows this workspace's commands.
    [[nodiscard]] bool OnTablet() const;
    /// A feature is made from this sketch already.
    [[nodiscard]] bool IsSketchUsed(const std::string& id, const std::string& exceptBy = {}) const;
    /// There is a sketch that a new solid can start from.
    [[nodiscard]] bool HasProfile();
    /// What a sheet metal command needs to have been drawn.
    struct SheetSketch {
        enum class Kind { Closed, Open, Lines, Points };
        const char* command;
        Kind kind;
        int count = 1;
    };
    [[nodiscard]] static std::optional<SheetSketch> SheetSketchOf(document::FeatureType type);
    [[nodiscard]] static bool Fits(const SheetSketch& wanted, const document::FeatureNode& sketch);
    /// There are sketches for it that nothing was made from yet, or one is selected in the browser.
    [[nodiscard]] bool HasSketchFor(const SheetSketch& wanted);
    /// Lets the user choose a plane and draw a profile, and then runs the command. With a shape, the
    /// sketch ends as soon as that is drawn.
    void StartWithSketch(const char* commandId, FirstShape shape = FirstShape::None);
    [[nodiscard]] QString PlanePrompt() const;
    void ForgetStart();
    /// Finishes the sketch, and goes on with the command that asked for it.
    void FinishAndResume();
    void UpdateNavigationButtons(viewport::NavigationTool tool);

    // View cube, projection and turning the view
    struct ViewCenter {
        kernel::Vec3 at{};
        double radius = 0.0;
    };
    void BuildViewCube();
    /// Shows the cube when it is switched on and there is a model to turn.
    void ShowViewCube();
    void ChangeViewOptions(const ViewOptions& options);
    void ChangeDocumentView(const DocumentView& view);
    void UpdateViewButtons();
    void SetProjection(Projection projection);
    /// This camera, with or without perspective as the user has chosen.
    [[nodiscard]] viewport::CameraState InProjection(const viewport::CameraState& camera) const;
    void OnCameraChanged(const viewport::CameraState& camera);
    [[nodiscard]] std::optional<ViewCenter> CenterOfSelection() const;
    /// What the view turns around: the locked place, the selection or the middle of the view.
    [[nodiscard]] kernel::Vec3 TurnCenter(const viewport::CameraState& camera) const;
    /// Turns the view to the side of the model that `direction` points to.
    void LookFrom(const kernel::Vec3& direction);
    void LookFromZone(const viewport::CubeZone& zone) { LookFrom(viewport::DirectionOf(zone, documentView_.frame)); }
    /// Looks squarely at a flat face from outside, without changing the zoom.
    void LookStraightAt(const kernel::Vec3& center, const kernel::Vec3& normal);
    /// Turns the picture by a quarter.
    void RollView(bool clockwise);
    /// Goes to the closest side, edge or corner of the cube, if it is close enough.
    void SnapView();
    /// Makes the current view the home view. `fits` always shows the whole model from this side.
    void SetHome(bool fits);
    void SetCubeFrame(const viewport::CubeFrame& frame, const QString& message);
    void ShowViewCubeMenu(const QPoint& at);
    void OnViewCubeOptions();
    /// True when the key was used, for example F2 to pan while it is held.
    bool HandleViewKey(const QKeyEvent* event, bool pressed);
    /// Runs a "view." command. False when there is no such command.
    bool RunViewCommand(const std::string& id);
    void RunRegistryCommand(const std::string& id);
    void BuildCommandSearch(QLineEdit* search);
    [[nodiscard]] static QString CommandLabel(const QString& commandId);
    /// A ribbon button for a registry command, with its icon and shortcut.
    [[nodiscard]] RibbonItem CommandItem(const char* name, const QString& text, const char* commandId,
                                         const QString& tip = {});
    /// The name of the command with its shortcut.

    void ShowSelection(const viewport::SelectionInfo& selection);
    [[nodiscard]] QString SelectionText() const;
    /// How many of each kind are selected, for a selection of several kinds or on several bodies.
    [[nodiscard]] QString MixedSelectionText() const;
    /// What a field of a panel takes from the selection.
    [[nodiscard]] QString PickText() const;
    /// The selected faces or edges on the body that was picked last.
    [[nodiscard]] std::vector<std::string> SelectedIds() const;
    /// The feature that made the selected face or edge and that has values to edit.
    [[nodiscard]] QString FeatureOfSelection() const;
    /// Shows what a pick field holds, and lets clicks pick what it takes.
    void ShowPickField(const PickField& field);
    /// Lets clicks pick what the user has chosen in the filter list again.
    void ResetPicking();
    /// Opens the panel of a command that makes one type of feature. False for other commands.
    bool RunFeatureCommand(const std::string& id);
    /// `values` are parameters to start from.
    void CreateFeature(document::FeatureType type, const char* name, const std::map<std::string, double>& values = {},
                       std::shared_ptr<const document::PictureFile> picture = {});
    /// Adds a line to the panel that asks for faces, edges or a body, and lets clicks pick only
    /// those while the panel is open.
    void AddPick(ParameterDialog& dialog, viewport::SelectionKind kind, const QString& label,
                 const QString& request, bool many);

    // Every modeling command goes through these, so that success is only reported for a change
    // that the document has committed.
    /// Adds the feature. Shows `success`, or the reason why the document refused it.
    bool Commit(const document::FeatureNode& feature, const QString& success);
    bool Report(const document::CommandResult& result, const QString& success);
    void Refuse(const QString& reason);
    /// Shows a message over the view for a few seconds.
    void ShowError(const QString& message);
    void ClearError();
    /// Asks for something of this kind with `request`, unless it is selected already. False when
    /// the user cancels.
    bool RequireSelection(viewport::SelectionKind kind, const QString& request);
    /// The selected body, or the only one there is, or else one that the user picks.
    std::optional<std::string> TargetBody(const QString& request);
    /// False, with a message, while the document has no body.
    bool RequireBodies();
    bool RequireBodiesToDraw();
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
    /// Appends the work features of this type to a choice, with their feature ID as item data.
    void AddReferences(QComboBox* choice, document::FeatureType type) const;

    void OnRevolve();
    void OnSweep();
    void OnLoft();
    void OnRib();
    void OnPlaceComponent();
    /// Hangs a part on the pointer, which puts a copy of it down with every click.
    void HangOnPointer(const document::FeatureNode& component);
    void BuildPartTools();
    /// Ends Place, Free Move, Free Rotate and an unfinished section.
    void FinishTools();
    /// One of the tools that use the clicks in the 3D view by themselves is running.
    [[nodiscard]] bool IsToolRunning() const;
    /// The signs of relationships in the 3D view: those of the selected parts, or of all.
    void OnShowRelations();
    void OnShowBrokenRelations();
    void OnHideRelations();
    void OnShowFreedom();
    /// Draws what the four commands above have asked for.
    void ShowRelations();
    void SelectParts(const std::vector<std::string>& bodies);
    [[nodiscard]] QString RelationText(const document::FeatureNode& relation) const;
    void ShowRelationMenu(const QString& featureId, const QPoint& global);
    void BuildAssembleTool();
    /// Runs a constraint or a joint through its values, with the parts that hang on it.
    void DriveConstraint(const QString& featureId);
    void ShowPlaces(const std::vector<document::ComponentPlace>& places);
    void OnAssemble();
    /// A corner, middle or center that a click for a constraint or a joint can mean.
    struct SnapPoint {
        std::string itemId; // See document::PointOnItem
        QPointF pixel;      // Where it is in the 3D view
    };
    /// The one nearest to a place in the view, on this face or edge. Only a near one unless `always`.
    [[nodiscard]] std::optional<SnapPoint> SnapAt(const QPointF& at, const viewport::SelectionInfo& item, bool always) const;
    [[nodiscard]] bool SnapsToPoints(bool& always) const;
    void WaitForSnap(const QPoint& at);
    void ShowSnap();
    void HideSnap();
    /// What a click on this item means now.
    [[nodiscard]] viewport::SelectionInfo Snapped(viewport::SelectionInfo item) const;
    /// A plane, axis or point as an item of a pick field.
    [[nodiscard]] viewport::SelectionInfo DatumItem(const std::string& itemId) const;
    [[nodiscard]] QString DatumName(const std::string& itemId) const;
    /// Gives it to the command that asks for one. False when none does.
    bool TakeDatum(const std::string& itemId);
    void OnFreeMove();
    void OnFreeRotate();
    void OnGridSnap();
    /// Draws parts away from their place. When `done`, those that nothing holds stay there.
    void ShowLoose(const std::map<std::string, kernel::Plane3>& motions, bool done);
    /// The relationships that hold this body in place.
    [[nodiscard]] bool IsHeld(const std::string& bodyId) const;
    void OnUpdateComponents();
    void OnReplaceComponent();
    /// The part in this file, or null after a message when it cannot be used here.
    /// `configuration` is as in FeatureNode::componentConfiguration.
    [[nodiscard]] std::shared_ptr<const document::ComponentPart> LoadPart(
        const std::string& file, const std::string& configuration = {}, bool needsBodies = true);
    void OnDerive();
    void OnPlasticRule();
    void OnPlyPatterns();
    void OnPartFromDrawing();
    /// The selected body, sketch or parameters that come from another file.
    [[nodiscard]] std::optional<document::FeatureNode> SelectedDerived() const;
    void OnOpenPart();
    void OnCreateComponent();
    void OnEditInPlace();
    void EditInPlace(const document::FeatureNode& component);
    /// Saves the part that was edited in place, before going back. False when the user has to do something first.
    bool FinishInPlace();
    void ShowSurroundings();
    void OnToggleSurroundings();
    void OnMakePart();
    void OnSimplify();
    void OnMakeComponents();
    void OnIMate();
    void OnConnectIMates();
    /// Connects the parts whose iMates fit, or only this one. Silent when there is nothing to do for this one.
    void ConnectIMates(const std::string& bodyId);
    void OnAdaptSize();
    struct Adapted {
        QStringList files; // Those that were changed
        QString problem;   // Empty when all parts fit
        bool declined = false; // The user wants the other files to stay as they are
    };
    /// Changes the files of the parts whose size follows the assembly. Asks first, except for `agreed`, a file that
    /// the user has just chosen.
    Adapted AdaptParts(const std::string& agreed = {});
    /// Names the files. False when the user does not want them to change.
    [[nodiscard]] bool MayAdapt(const std::vector<std::string>& files);
    /// A face or an edge as the 3D view selects it. Of no kind when it is gone.
    [[nodiscard]] viewport::SelectionInfo ItemOnBody(const std::string& itemId) const;
    void OnSaveFeature();
    void OnInsertFeature();
    void BuildReturnButton();
    /// False after a message when the assembly has no folder yet.
    bool HasPlaceForParts();
    [[nodiscard]] double IsFirstPart() const; // 1 when no part was placed yet, so that this one is grounded
    void OnExplodedView();
    /// What the 3D view shows now, as a file for the web browser. Empty with a problem.
    [[nodiscard]] QByteArray ViewToShare(QString& problem) const;
    /// Draws the parts apart, or together when the exploded view is off.
    void ShowExploded();
    /// Where the exploded view draws the bodies, also while it is off.
    [[nodiscard]] std::vector<viewport::BodyShift> ExplodedShifts() const;
    [[nodiscard]] std::vector<viewport::BodyShift> ExplodedShifts(double spacing, const std::map<std::string, kernel::Vec3>& moved) const;
    void LeaveExplodedView();
    void DragExploded(const kernel::Vec3& target);
    /// The panel of the exploded view. Changes `exploded_`, or puts it back and returns false.
    bool AskExploded();
    void OnReturnToAssembly();
    /// The component that is selected in the browser or the 3D view, also by one of its copies.
    [[nodiscard]] std::optional<document::FeatureNode> SelectedComponent() const;
    /// Why parts of this assembly are not shown, for example because their file is gone.
    [[nodiscard]] QStringList MissingComponents() const;
    void OnPlaceFastener();
    /// Adds or changes a standard part. With a hole or shaft that it sits on, an Insert constraint holds it there.
    bool PutOnSeat(const document::FeatureNode& part, const std::string& seatItem, bool isTurned, const QString& success);
    void OnConstrain();
    void OnJoint();
    void OnMotion();
    [[nodiscard]] bool HasComponents() const;
    /// Asks for a constraint or a joint between placed parts.
    /// `asBuilt` joins the parts where they are.
    void HoldParts(document::ConstraintKind kind, bool asBuilt = false);
    /// Says after the first constraint of an assembly that nothing in it is grounded.
    void HintToGround();
    void OnAsBuiltJoint();
    void OnRigidGroup();
    void OnContactSet();
    void OnJointOrigin();
    void OnCopyWithJoints();
    /// Draws the joint origins of the document and of its parts.
    void ShowJointOrigins();
    void StartBodyDrag(const std::string& bodyId, const kernel::Vec3& grabbed);
    void DragBodyTo(const kernel::Vec3& target);
    void FinishBodyDrag();
    /// Puts the values that a joint has now into its free motions.
    void ShowPosition(document::FeatureNode& joint) const;
    void OnAnalyzeInterference();
    void OnRemovalPath();
    void OnAttachPointCloud();
    /// Asks where the cloud lies, and stores it.
    void EditPointCloud(document::PointCloudLink link, bool isNew);
    /// Puts another cloud in place of the one with this ID, or removes it.
    void ChangePointCloud(int id, const std::optional<document::PointCloudLink>& to, const QString& done);
    /// Draws the clouds of the document, with `draft` in place of the one with its ID. Reads those that are missing.
    void ShowPointClouds(const document::PointCloudLink* draft = nullptr);
    /// Reads the file unless that was done before. Null when it cannot be used, which the user is told.
    std::shared_ptr<const io::PointCloud> PointsOf(const std::string& file);
    void AddPointCloudRows(QTreeWidgetItem* root);
    [[nodiscard]] std::optional<document::PointCloudLink> PointCloudOf(const QTreeWidgetItem* item) const;
    bool AddPointCloudActions(QMenu& menu, const QTreeWidgetItem* item);
    void OnFastenerStacks();
    void OnFillHoles();
    void OnSuggestConstraints();
    void OnShowBom();
    void OnShowCutList();
    /// Strength and life of machine parts, in a window beside the model.
    void OnShowCalculators();
    [[nodiscard]] std::vector<document::BomLine> PartLines() const;
    [[nodiscard]] static QString PartNumberOf(const document::BomLine& line);
    [[nodiscard]] static QString PartNameOf(const document::BomLine& line);
    void OnShowFlatPattern();
    /// Unfolds the selected sheet metal part. Shows the reason when that is not possible.
    std::optional<sheetmetal::FlatPattern> FlatPatternOfSelection();
    void OnExportFlatPattern();
    void SaveFlatPattern(const sheetmetal::FlatPattern& pattern);
    void OnLoftSurface();
    void OnMesh();
    /// Shows loads, supports and results in the 3D view, or takes them away.
    void ShowSimulation(bool show);
    // The studies of the document, for the file
    [[nodiscard]] std::string SaveSimulation() const;
    [[nodiscard]] std::string LoadSimulation(const std::string& text);
    [[nodiscard]] bool SimulationIsModified() const;
    void MarkSimulationSaved();
    /// Undoes in the studies while their tab is open. False when another part has to do it.
    bool UndoSimulation(bool redo);
    /// Deletes the study, load or support that is marked in the browser. False when none is.
    bool DeleteInSimulation();
    void OnOpen();
    void OnOpenPartly();
    void OnLoadParts();
    /// These ask which parts of the assembly to load. False when the user changed their mind.
    bool OpenPartly(const QString& file);
    bool ChooseLoadedParts();
    bool SetPartsLoaded(const std::vector<std::string>& featureIds, bool loaded);
    bool OnSave();
    bool OnSaveAs();
    bool SaveTo(const QString& file);
    /// Why this file cannot be replaced: another tab has it open. Empty when it can.
    [[nodiscard]] QString WhyNotOver(const QString& file) const;
    /// Writes the document without asking anything. Returns why that failed, or an empty text.
    [[nodiscard]] QString WriteDocument(const QString& file);
    // --- Presentations: views of a model that stays in a file of its own ---
    /// Saves the model with views of it as a presentation, and shows that in a tab of its own.
    void OnSaveAsPresentation();
    void OnOpenPresentedModel();
    /// Reads the model again.
    void OnUpdatePresentation();
    /// Keeps what is seen now as one more view.
    void OnNewView();
    /// Lets the shown view look from where the camera is now.
    void OnSaveViewCamera();
    /// False, with a message, while no presentation is shown.
    bool RequirePresentation();
    [[nodiscard]] document::PresentationViews PresentedViews() const;
    bool StoreViews(const document::PresentationViews& views, const QString& success);
    /// Writes what was changed in the 3D view into the shown view.
    bool StoreShownView(const QString& success);
    /// The other way round.
    void TakeShownView();
    void ShowView(int id, bool animate);
    void TurnToShownView(bool animate);
    void RenameView(int id, const QString& name);
    void DeleteView(int id);
    /// The view that has the keyboard focus in the browser, or 0.
    [[nodiscard]] int FocusedView() const;
    /// Only shows the tabs of the ribbon that the open document can use.
    void ShowUsableTabs();
    void BuildEnvironmentsTab();
    /// Notes what each tab is for, and gives the environments a button that closes them.
    void SortTabs();
    [[nodiscard]] bool ShowsTab(int tab) const;
    /// Whether the sheet of the drawing is shown while this tab is open.
    [[nodiscard]] bool IsSheetTab(int tab) const;
    /// What the document has in it comes with an open tab.
    [[nodiscard]] bool HasContentsFor(int tab) const;
    /// The one that a document of this kind opens with.
    [[nodiscard]] int FirstTab() const;
    void GoToTab(int tab);
    void OpenEnvironment(int tab);
    void CloseEnvironment(int tab);
    /// It was started as one, or has a placed part.
    [[nodiscard]] bool IsAssembly() const;
    /// What the file of this document is, or will be.
    [[nodiscard]] package::OwnFile KindOfFile() const;
    /// The model has a newer file, or one of its parts has.
    [[nodiscard]] QDateTime PresentedFileTime() const;
    void UpdateFromChangedModel();
    struct Presentation;
    /// Reads a presentation together with its model, and asks for the model when it is gone. The result
    /// is empty when the user cancels.
    [[nodiscard]] std::optional<kernel::Result<document::DocumentState>> LoadPresented(const QString& file, Presentation& presentation);
    /// The same without questions. `moved` is the model when it is no longer where the presentation says.
    [[nodiscard]] kernel::Result<document::DocumentState> PresentedState(const QString& file, Presentation& presentation, const std::optional<QString>& moved = std::nullopt);
    // --- Drawings in files of their own ---
    struct DrawnModel;
    struct DrawingFile;
    /// Shows the drawing inside of this document, and starts it when there is none.
    void OnDrawingOfDocument();
    void OnSaveDrawingAsFile();
    /// Asks to save a document that has no file yet. False when it still has none.
    bool HasFileToDraw();
    /// Makes the new and empty document a drawing. `model` is the file that Base View offers first.
    void StartDrawingFile(const drawing::Drawing& start, const QString& model);
    void BeDrawingFile();
    [[nodiscard]] document::SheetFile DrawingFileToSave(const QString& file, QStringList* left) const;
    [[nodiscard]] static kernel::Result<document::DocumentState> LoadDrawingFile(const QString& file);
    [[nodiscard]] QString StampOfModel() const;
    /// From the document that the members hold now. `unit` is that of the drawing.
    void TakeDrawnModel(int id, DrawnModel& into, double unit);
    /// Reads the model again when it has changed. False when it is still the same.
    bool UpdateDrawnModel(int id, DrawnModel& drawn);
    void UpdateDrawnModels();
    void CombineDrawnModels();
    [[nodiscard]] drawing::DocumentInfo DrawingFileInfo() const;
    /// The IDs of drawing::Source. Only 0 for the drawing inside of a document.
    [[nodiscard]] std::vector<int> DrawnIds() const;
    /// The one of the selected view, or of the first one on the sheet.
    [[nodiscard]] int DrawnIdInUse() const;
    /// The files that Base View offers, the most likely one first.
    [[nodiscard]] std::vector<QString> FilesToDraw() const;
    [[nodiscard]] QString AskWhatToDraw();
    /// Loads a file for the drawing. Nothing when that is not possible, and the user knows why.
    std::optional<int> DrawnIdOf(const QString& file);
    void OnReplaceDrawnModel(int id);
    /// Why some models of the drawing are missing.
    [[nodiscard]] QStringList LostDrawnModels() const;
    [[nodiscard]] document::PresentationFile PresentationToSave(const QString& file, QStringList* left) const;
    /// The animation of the document, or of the shown view of a presentation.
    [[nodiscard]] document::Animation CurrentAnimation() const;
    bool StoreAnimation(const document::Animation& animation);
    // --- Several documents ---
    /// What can be done with a file that holds more than one of them
    class FileContents;
    struct OpenDocument;
    void BuildDocumentTabs();
    std::shared_ptr<OpenDocument> AddDocumentTab();
    void SetShownTabVisible(bool visible);
    void RemoveDocumentTab(const std::shared_ptr<OpenDocument>& document);
    void MarkShownTab();
    /// Exchanges what the workspace holds with what was set aside there.
    void ExchangeDocument(OpenDocument& with);
    /// The same for what a drawing needs only. A second call brings everything back.
    void ExchangeForDrawing(OpenDocument& with);
    /// Ends open commands and the sketch. False when the sketch cannot be finished.
    bool LeaveDocument();
    void SetDocumentAside();
    void TakeDocument(const std::shared_ptr<OpenDocument>& next);
    void ShowTakenDocument();
    /// Runs `action` while another open document is held, and then shows the present one again.
    bool WithDocument(const std::shared_ptr<OpenDocument>& document, const std::function<bool()>& action);
    void UpdateParts();      // Of the shown document, if it is an assembly
    void UpdatePartsOfAll(); // Of those set aside when they are shown again
    void TellChangedParts(); // Files of parts that were saved since the shown assembly read them
    [[nodiscard]] std::vector<QString> OpenFiles(bool onlyModified) const;
    void MoveOpenFile(const QString& from, const QString& to);
    bool ShowDocument(const std::shared_ptr<OpenDocument>& next);
    /// Runs `open`, which replaces the document, in a new tab. When that fails, the document that was
    /// shown before comes back. The tab has the name `meanwhile` until `open` gives it another one.
    bool InNewTab(const std::function<bool()>& open, const QString& meanwhile = {});
    [[nodiscard]] std::shared_ptr<OpenDocument> DocumentAt(const QString& file) const;
    void OnCloseDocument();
    [[nodiscard]] QString NextRecoveryKey();
    /// Watches the linked spreadsheet of the document, or nothing.
    void WatchSheet();
    /// Fills the lists for the material and the finish.
    void ShowMaterial();
    /// Fills only that for the finish, and shows the finish on the model.
    void ShowAppearance();
    /// Everything that belongs into the file of the document. `file` is where it will be, and `left`
    /// gets the pictures that cannot be found from there.
    [[nodiscard]] document::DocumentState WholeState(const QString& file, QStringList* left) const;
    /// Gives a file with an old ending the new one, and returns its name. A file that cannot be renamed keeps
    /// its name. `note` tells the user about both.
    QString WithNewEnding(const QString& file, package::OwnFile kind, QString& note);
    /// Opens `file`. `recovered` says which document it is a copy of.
    bool ReadDocument(const QString& file, const RecoveredDocument* recovered);
    bool OpenRecovered(const RecoveredDocument& left);
    void BuildRecovery();
    void PlanRecovery();
    void ForgetRecovery();
    [[nodiscard]] document::DocumentState StateForRecovery() const;
    /// Stands for the model and the drawing as they are now.
    [[nodiscard]] QString ContentText() const;
    class PartParameterHost; // See part_parameter_host.hpp
    void OnAutomaticSaving();
    /// Clears the document after ConfirmDiscard. `name` holds %1 for the running number.
    bool StartNewDocument(const QString& name);
    void ClearDocument(const QString& name);
    void UpdateDocumentTitle();
    /// The parts of a file from another program, ready to be added to a document.
    struct ImportedParts {
        std::vector<document::FeatureNode> features; // None when the user canceled
        QString note; // Something the user should know, or nothing
        QString repairs; // What was changed to make solids of meshes, or nothing
        std::optional<electronics::Device> device{}; // Of a circuit board
        electronics::BoardSource board{};            // The same board. Its features are known once they are in a document
        std::vector<std::string> references{};       // Of the board and its components, for each of `features`
        std::shared_ptr<const io::AssemblyDocument> annotated{}; // The file itself, when it has annotations
        /// What the file says about the looks and the material of a part.
        struct Look {
            std::optional<std::array<double, 3>> color; // Red, green and blue from 0 to 1
            std::optional<materials::Material> material;
        };
        std::vector<Look> looks{}; // For each body of `features`, or none
        bool hasSteps = false;     // `features` are the steps of one body, with IDs of their own
    };
    /// Reads such a file. Asks what to do with a mesh. The steps of a native file get IDs that are free
    /// in `into`, the document that they will be added to.
    [[nodiscard]] kernel::Result<ImportedParts> ImportFile(const QString& file, const document::ICommandSession* into = nullptr);
    /// Puts what the file says about the looks of its parts into `out`. Returns a note about materials
    /// that are not known, or nothing.
    static QString TakeLooks(const io::AssemblyDocument& file, ImportedParts& out);
    /// The same for a part of SolidWorks or Inventor.
    [[nodiscard]] kernel::Result<ImportedParts> ImportNativePart(const QString& file, const document::ICommandSession* into);
    /// Puts what is written on the parts into `session`, where they have become `bodies`. Returns how
    /// many annotations it left out.
    static int AddFileAnnotations(const ImportedParts& parts, const std::vector<std::string>& bodies, document::ICommandSession& session);
    [[nodiscard]] static QString LeftOutAnnotations(int count);
    /// Puts the colors and materials of the parts into the document, where they have become `bodies`.
    document::CommandResult AddFileLooks(const ImportedParts& parts, const std::vector<std::string>& bodies, document::ICommandSession& session);
    /// The same for a document that is not open yet.
    static void AddFileLooks(const ImportedParts& parts, document::DocumentState& state);
    /// Lets KiCad make the 3D shape of a board and keeps its components and connections.
    /// With `update`, for the board that is open already, whose places in the model stay the same.
    [[nodiscard]] kernel::Result<ImportedParts> ImportKicadBoard(const QString& file, bool update = false);
    void OnOpenKicadBoard();
    /// Brings changes that were made in KiCad into this document.
    void OnUpdateBoard();
    /// Gives `state` a record of the board that it was made of, with its device.
    static void RecordBoard(document::DocumentState& state, const electronics::Device& device, const ImportedParts* parts, const QString& document);
    /// Shows the components and connections that belong to this step of the history.
    void FollowBoard();
    void OnNewPlc();
    /// Lists the connectors, components and connections of the board in this document.
    void OnShowDevice();
    void OnSimulateCircuit();
    void OnWiring();
    /// The electronic devices among the parts of this assembly, and `wires` with the length and area of their cables.
    [[nodiscard]] std::vector<electronics::PlacedDevice> PlacedDevices() const;
    [[nodiscard]] kernel::Result<std::vector<electronics::Wire>> CurrentWires() const;
    /// Opens a file of another program in a tab of its own. A tablet adds its parts to the document.
    void OnImport();
    /// Adds the parts of a file to the document on show.
    void OnImportHere();
    void OnMeshToSolid();
    /// Divides the mesh of a 3D scan into flat, round and free regions, which the user can change.
    void OnFindRegions();
    /// Moves a scan so that its sides lie along the axes.
    void OnPlaceScan();
    /// Colors a scan by how far a model is from it.
    void OnFitSurfaces();
    void OnFitFreeform();
    void OnScanSolid();
    void OnScanDeviation();
    void OnExportModel();
    /// Asks for a file and writes all bodies to it, or only `bodies` when there are any. `ending` allows only that format.
    void ExportBodies(const QString& title, const QString& ending = {}, const std::vector<std::string>& bodies = {});
    /// Writes these bodies, or all, in the format that belongs to the ending of the file. Returns the names of
    /// those that this format cannot hold.
    [[nodiscard]] kernel::Result<std::vector<std::string>> WriteBodies(const QString& file, const std::vector<std::string>& bodies);
    [[nodiscard]] QString BodiesWithAnotherSize(const document::DocumentState& saved) const;
    void OnExportStl();
    void OnExportStep();
    void OnAddBox();
    void OnAddCylinder();
    void OnNewPart();
    /// Without asking for the unit.
    void StartPart();
    void OnNewSheetMetal();
    void OnNewAssembly();
    void OnNewDrawing();
    void OpenDrawing();
    void OnNewPresentation();
    void OnMaterialChanged(int index);
    void OnShowMaterials();
    /// Gives single bodies a material of their own.
    void OnBodyMaterial();
    /// Mass, center of mass and moments of inertia of all or some bodies.
    void OnMassProperties();
    /// One of the materials in use, by its name, or Generic when nothing describes it.
    [[nodiscard]] materials::Material MaterialNamed(const std::string& name) const;
    [[nodiscard]] kernel::Result<document::MassReport> MassOfBodies(const std::vector<std::string>& bodyIds) const;
    /// Draws the bodies with a material of their own in its usual finish.
    void ShowBodyLooks();
    /// The bodies that the selected items belong to, each one once.
    [[nodiscard]] std::vector<std::string> SelectedBodies() const;
    /// Hidden bodies stay in the model, in drawings and in files. A document does not save them.
    void SetHiddenBodies(std::set<std::string> bodyIds);
    /// Hides what the active design view hides, when that is not what it was.
    void TakeDesignView();
    /// Returns false when the active view does not follow, because it is locked or the default one.
    bool ChangeActiveView(const std::function<void(document::DesignView&)>& change);
    void ActivateDesignView(int id);
    void ActivatePosition(int id);
    void OnNewDesignView();
    void OnNewPosition();
    /// `role` is the one that the row in the browser has, such as kRoleDesignView.
    void NameRepresentation(int role, int id);
    void RenameRepresentation(int role, int id, const QString& name);
    void AddRepresentationRows(QTreeWidgetItem* root);
    /// Returns false when the row has nothing to do with design views and positions.
    bool AddRepresentationActions(QMenu& menu, const QTreeWidgetItem* item);
    /// By body, from the document and its active view
    [[nodiscard]] std::map<std::string, std::array<double, 3>> ShownColors() const;
    void ShowHiddenBodies();
    void HideBodies(const std::vector<std::string>& bodyIds);
    void IsolateBodies(const std::vector<std::string>& bodyIds);
    void ShowBody(const std::string& bodyId);
    /// Draws the row of a hidden body faintly.
    void MarkHiddenBody(QTreeWidgetItem* item) const;
    void TogglePartColors();
    [[nodiscard]] std::vector<viewport::BodyLook> PartColors() const;
    /// False when `id` is another command.
    bool RunVisibilityCommand(const std::string& id);
    void ShowCenterOfMass();
    /// Gives the document this material, with its usual finish.
    void SetMaterial(const materials::Material& material);
    /// Takes the material and the finish of the version that the model shows, when they are columns of the table.
    void FollowConfiguration();
    /// The user chose another material or finish. Writes it into that version.
    void KeepMaterialInConfiguration();
    /// Fills the list above the 3D view with the favorites and the material of the document.
    void FillMaterialChoice();
    /// Writes the material and the finish to the document. An own material goes in whole.
    void StoreMaterial(document::DocumentState& state) const;
    /// Takes both from the document. Returns the name of a material that nothing describes.
    QString RestoreMaterial(const document::DocumentState& state);
    void OnAppearanceChanged(int index);
    void SelectRibbonTabByName(const QString& tabTitle);
    void OnDeleteFaceHeal();
    void OnEditFeature();
    void OnFindFeatures();
    void OnEditForm();
    void OnMeasure();
    void BuildSectionTool();
    /// Cuts the view open at the selected face or plane. With neither, the user picks one.
    void StartSection(viewport::SectionView::Kind kind);

    // How the 3D view looks. SPARK3D remembers the style, the ground and the shadows.
    [[nodiscard]] QWidget* MakeStyleButton();
    [[nodiscard]] QWidget* MakeShadowButtons();
    [[nodiscard]] QWidget* MakeVisibilityButton();
    void SetVisualStyle(viewport::DisplayMode mode);
    [[nodiscard]] static QStringList StyleNames();
    [[nodiscard]] int CurrentStyle() const; // In StyleNames
    void ChooseStyle(int style);
    void SetGroundAndShadows(const viewport::GroundAndShadows& wanted);
    void SetObjectVisibility(const viewport::ObjectVisibility& kinds);
    /// Gives all of this to the 3D view and to the buttons.
    void ShowViewLook();
    void OnValidate();
    void ShowFaults(); // A panel that colors them on the bodies
    void OnCheckDraft();
    void OnCheckOverhang();
    void OnSendToPrinter();
    void OnCheckRules();
    void OnCompareVersions();
    void OnEstimateCost();
    void OnCheckThickness();
    /// Looks in a vault or a folder for parts of the same form.
    void OnFindSimilar();
    void OnShowStripes();
    void OnShowCurvature();
    void OnCheckSmoothness();
    void OnShowCombs();
    void OnShowReflection();
    /// The body that a check colors, with the selected one filled in.
    PickField* AddCheckedBody(ParameterDialog& panel);
    /// A field for bodies that already has the selected ones, or all.
    PickField* AddCheckedBodies(ParameterDialog& panel);
    /// The bodies, and how large the largest one is across.
    [[nodiscard]] std::pair<std::vector<kernel::Shape>, double> ShapesAndSize(const std::vector<std::string>& ids) const;
    void RunCheck(ParameterDialog& panel, const std::function<void()>& show);
    void OnShowAppearanceStudio();
    void OnShowParameterTable();
    void OnFindSizes();
    void OnDocumentUnits();
    void OnSheetMetalDefaults();
    /// Gives a part without a sheet the sheet metal rule that new ones start with, if the user chose one.
    void UseRuleOfNewParts();
    /// Gives an empty document the unit that new ones start with.
    void UseUnitOfNewDocuments();
    [[nodiscard]] document::LengthUnit UnitOfNewDocuments() const;
    void RememberUnit(document::LengthUnit unit);
    /// Asks for metric or inch, and starts new documents with it from now on. False when canceled.
    bool AskForUnit(const QString& title);
    void ShowUnit();
    /// The table with one row for each version of the part.
    void OnShowConfigurations();
    void ActivateConfiguration(const QString& name);
    /// The rules that keep parameters and features in line with each other.
    void OnShowRules();
    void OnShowForms();
    void OnShowAnimation();
#ifdef SPARK3D_HAS_SCRIPTING
    /// Writes and runs scripts that build and change the part.
    void OnShowScripts();
#endif
#ifdef SPARK3D_HAS_ASSISTANT
    /// Lets AI assistants on this computer work on the document.
    void OnShowAssistant();
    AssistantConnection& Assistant();
    void StartAssistantWithProgram();
    /// What assistants do with files and drawings
    class AssistantFiles;
    /// Why nobody else may change the document right now, or an empty text.
    [[nodiscard]] QString BusyReason() const;
#endif
#ifdef SPARK3D_HAS_VOICE
    void OnShowVoice();
    VoiceControl& Voice();
    /// Lets the pop-ups of the icons hear questions to the manual.
    void BuildSpokenQuestions();
#endif
    /// Asks for a spreadsheet that sets the parameters from now on.
    void OnLinkSheet();
    void OnUnlinkSheet();
    void OnSaveSheet();
    /// Takes the parameters from the linked spreadsheet. True when it could be read and used.
    bool UpdateFromSheet();
    /// Does the same as soon as no command is open, when the file has changed.
    void UpdateFromChangedSheet();
    void SetSheet(const QString& file);
    /// The place of the spreadsheet as the document stores it: only from the folder of the document
    /// `document` down, so that it names no other folder of the computer. Otherwise empty.
    [[nodiscard]] QString SheetBeside(const QString& document) const;
    void OnUndo();
    void OnRedo();
    void OnShowStoryboard();
    void OnShowMbomBop();
    void OnShowSpaceMouseSettings();
    void RegisterSpaceMouseRawInput();
    void DispatchSpaceMouseCommand(const QString& commandId);
    void StartSpaceMouse();
    /// Moves the page that is shown for the time since the last step.
    void MoveBySpaceMouse();
    void OnPublishHtml();
    void OnPublishPdf();
    void OnBrowserItemClicked(QTreeWidgetItem* item, int column);
    /// Selects the bodies of the chosen rows, or adds them to the field of the open panel.
    void SelectBrowserBodies(const QTreeWidgetItem& clicked);

    /// Sketches on the selected face or plane. With neither, the user picks one in the view or the tree.
    void OnStartFaceSketch();
    /// Where the selected round face was clicked, in degrees around its axis. Nothing for any other face.
    [[nodiscard]] std::optional<double> AngleOfSelectedFace() const;
    /// Asks for the plane of a new sketch, or stops asking.
    void ChoosePlane(bool on);
    /// Shows the planes and `request`, and lets clicks pick a flat face or a plane.
    void AskForPlane(const QString& request);
    void UseChosenPlane();
    void CutAtChosenPlane();

    // The planes and axes of the origin, and the work planes
    void SelectDatum(const std::string& id);
    void OnDatumPicked(const std::string& id, bool inView);
    /// Selects the row of a feature that is selected in the 3D view.
    void MarkFeature(const std::string& id);
    void MarkInBrowser(const std::string& datum);
    [[nodiscard]] std::optional<document::Datum> SelectedPlane() const;
    void ShowDatums(const std::vector<std::string>& ids, bool shown);

    /// Opens a new sketch on the face or plane that `place` names.
    void PlaceSketch(document::FeatureNode place);
    void OpenSketch(const document::FeatureNode& place, document::SketchData contents);
    /// Puts the sketch into the document and closes it. False when the document refused it, and
    /// the sketch stays open.
    bool OnFinishSketch();
    void OnCancelSketch();
    void OnSketchEscape();
    void ShowSketchCanvas(bool show);
    void PlaceSketchCanvas();
    /// Turns the view so that the open sketch is seen head-on.
    void FaceSketch();
    [[nodiscard]] bool FacesOpenSketch(const viewport::CameraState& camera) const;
    /// Turns back to the view from before the sketch, unless the person has turned it since.
    void LeaveSketchView();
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
    /// Puts a constraint on the selection, or asks for what it needs.
    void OnSketchConstraint(const std::string& id);
    void OnSketchPicked();
    /// Asks for the size of what is selected. False when it has none.
    bool AskDimension();
    void OnEditDimension(int constraintId);
    void OnSketchPolygon();
    void OnSketchCorner(bool round);
    /// Asks for a text. `place` returns the anchor of a new one; null changes `textId` instead.
    void OnSketchText(int textId, const std::function<int()>& place);
    /// For number fields that take formulas with the parameters of the document.
    [[nodiscard]] FormulaReader FormulaEvaluator() const;
    /// Like EvaluateFormula of the document, and also with the dimensions of the open sketch.
    [[nodiscard]] kernel::Result<double> EvaluateInOpenSketch(const std::string& formula) const;
    /// Hands the parameters of the document to the open sketch, whose dimensions follow them.
    void UseParametersInSketch();
    void OnSketchSnaps();
    /// The edges of the face that shows at a place of the 3D view, with the ID of their body.
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> EdgesOfFaceAt(const QPointF& at) const;
    void OnSketchOffset();
    /// Asks for the formulas of a new curve, or of this one.
    void OnSketchEquation(int curveId);
    void OnInsertDrawing();
    void OnSketchSlice();
    void OnInsertPicture();
    void OnInsertPoints();
    /// Draws the section of a mesh in the plane of the sketch.
    void OnMeshSection();
    void OnSketchStretch();
    void OnSketchAutoDimension();
    void OnSketchPicture(int imageId);
    void OnSketchMove(bool copyByDefault);
    void OnSketchRotate();
    void OnSketchPatternRectangular();
    void OnSketchPatternCircular();

    // Annotations on the model: sizes, tolerances, datums, signs and notes
    struct AnnotationModel;
    struct AnnotationRow {
        int id = 0;
        QString kind; // Such as "Datum"
        QString text;
        QString icon;
        bool hidden = false;
        bool lost = false; // A face or edge that it is about is gone
    };
    /// Up to date with the document. Valid until the document changes.
    [[nodiscard]] AnnotationModel& Annotations();
    [[nodiscard]] std::vector<drawing::ModelAnnotation> ShownAnnotations();
    [[nodiscard]] std::vector<AnnotationRow> AnnotationRows();
    bool StoreAnnotations(const mbd::AnnotationSet& set, const QString& success);
    void RefreshAnnotations();
    void ShowOnModel(std::vector<drawing::ModelAnnotation> annotations, int selected);
    [[nodiscard]] viewport::SelectionInfo ItemOf(const mbd::Reference& reference) const;
    /// Selects it together with the faces or edges that it is about.
    void SelectAnnotation(int id);
    void DragAnnotation(int id, const kernel::Vec3& by, bool done);
    /// False, with a message, when nothing can be annotated.
    bool MayAnnotate();
    void EditAnnotation(int id);
    /// One without an ID is new.
    void EditAnnotation(mbd::Annotation item);
    /// Edits it after a double-click.
    void OnAnnotationActivated(int id);
    void DeleteAnnotation(int id);
    void HideAnnotation(int id, bool hide);
    /// The annotation that has the keyboard focus in the browser or is selected in the view, or 0.
    [[nodiscard]] int FocusedAnnotation() const;
    void OnAnnotationSettings();
    void OnCheckAnnotations();
    void OnSuggestTolerances();
    void OnStackUp();
    void OnShowAnnotations();

    // Pictures. The render page takes the place of the 3D view while the Render tab is open.
    void ShowRender(bool show);
    void OpenRenderPanel(int panel);
    /// Brings the picture up to date with the model.
    void RefreshRender();
    void ResetRender(const RenderSettings& settings);

    // Drawings. The sheet takes the place of the 3D view while the Drawing tab is open.
    void ShowDrawing(bool show);
    [[nodiscard]] bool DrawingShown() const { return drawingShown_; }
    /// Goes back to the 3D view for a command that works on the model.
    void LeaveDrawing();
    /// Brings the sheet up to date with the model and the document.
    void RefreshDrawing();
    [[nodiscard]] std::shared_ptr<const drawing::Model> DrawingModel();
    /// Of the document in the session, for this drawing::Source.
    [[nodiscard]] std::shared_ptr<drawing::Model> MakeDrawingModel(int source);
    /// How a view on the sheet can show the parts, as names and the IDs of drawing::Arrangement.
    [[nodiscard]] std::vector<std::pair<QString, int>> DrawingArrangements(int source = 0) const;
    /// The one that a new base view starts with.
    [[nodiscard]] int ArrangementToStart(int source) const;
    [[nodiscard]] std::size_t CountOfBodies(int source) const;
    /// The bodies of this model.
    [[nodiscard]] std::vector<DrawnBody> DrawnBodies(int source) const;
    /// Those of the open document, with the prefix that this source gives them.
    [[nodiscard]] std::vector<DrawnBody> BodiesToDraw(int source) const;
    [[nodiscard]] drawing::DocumentInfo DrawingInfo() const;
    /// All sheets of the document that the members hold now.
    [[nodiscard]] std::vector<drawing::SheetGraphics> ComposeSheets();
    /// Runs `use` while the members hold another document: an open one, or the one in a file. Nothing on the screen
    /// changes. Gives the reason when the file cannot be read.
    void WithDocument(OpenDocument& other, const std::function<void()>& use);
    /// The documents that are open, with their names. The one that is shown comes first.
    [[nodiscard]] std::vector<std::pair<QString, std::shared_ptr<OpenDocument>>> OpenDocuments() const;
    QString WithDocumentIn(const QString& file, const std::function<void()>& use);
    void StartDrawingTool(const QString& button);
    void UpdateDrawingButtons();
    void UpdateSheetTabs();
    /// Goes to the sheet, and leaves the tab of the ribbon alone when it belongs to the sheet.
    void GoToSheet();
    void ShowDrawingTabs();
    [[nodiscard]] QString TabName(int index) const;
    void BuildDrawingBrowser(QWidget* pane);
    void RefreshDrawingBrowser();
    /// Marks what is selected on the sheet.
    void MarkInDrawingBrowser();
    void ShowDrawingBrowserMenu(const QPoint& at);
    void ShowDrawingMenu(const QPoint& at);
    /// While a section or a detail view is being made.
    void ShowDrawingToolMenu(const QPoint& at);
    /// A view without a model, to draw in.
    void OnDraftView();
    struct OverlayChoice;
    /// What an overlay can move in the model with this drawing::Source.
    [[nodiscard]] std::vector<OverlayChoice> OverlayChoices(int source = 0) const;
    void OnOverlayView(int id);
    void OnAutoCenters();
    // In drawing_style_commands.cpp
    /// How dimensions and texts look, under names of their own.
    void OnDrawingStyles();
    /// Colors and widths of the lines. With an item, it starts with a new layer for it.
    void OnDrawingLayers(int item = 0);
    /// Lets the user choose a layer and a style in the menu of an item.
    void AddLookMenus(QMenu& menu, int id);
    // In drawing_symbol_commands.cpp
    void OnOwnSymbol();
    /// Asks for the name of a new symbol, and lets the user place it. Refuses when there is no shape.
    void MakeOwnSymbol(std::optional<drawing::OwnTitleBlock> shape);
    void EditOwnSign(drawing::Symbol symbol);
    void EditBalloon(drawing::Symbol symbol);
    void EditMagneticLine(int id);
    void EditPartsList(int id);
    void OnVersionsTable();
    /// Puts the sizes that the part was made with on the sheet.
    void OnRetrieveDimensions();
    /// Lets `use` work on the document that a view shows. Says why when it is not open.
    [[nodiscard]] QString WithDrawnDocument(int source, const std::function<void()>& use);
    struct SizeInPart {
        double value = 0.0;
        QString formula;
        QString feature;
        QString problem; // Why it cannot be changed here
    };
    /// A size of the document in the session, by the ID of drawing::ModelDimension.
    [[nodiscard]] SizeInPart SizeOfPart(const std::string& id) const;
    /// Changes the part that the view shows. False when it stays as it was.
    bool ChangeSizeOfPart(int source, const std::string& id, double value, const QString& formula);
    /// Gives a dimension of this sketch another value. Returns why that is not possible, or an empty text.
    [[nodiscard]] static std::string ResizeSketch(document::FeatureNode& sketch, int constraint, double value, const std::string& formula);
    void OnFreeView(int id, bool isFree);
    void OnBaseView();
    void OnAutoDrawing();
    void OnEditDrawingItem(int id);
    /// Runs a panel about the sheet that is shown. The sheet shows what `change` does while the panel is open, and
    /// the change becomes one step when the user accepts. `show` runs first, after every change in the panel.
    bool RunDrawingPanel(ParameterDialog& panel, const QString& step, const std::function<void(drawing::Drawing&, drawing::Sheet&)>& change,
                         const std::function<void()>& show = {});
    /// The straight views that a command works on: the selected one, or else all of them.
    [[nodiscard]] std::vector<int> ViewsToChange(bool pictorial = false) const;
    void OnFlatView();
    void OnBendTable();
    /// Waits for the views of the sheet, so that a command can measure them. False when the user cancels.
    bool WaitUntilDrawn();
    void OnAutoDimension();
    void OnArrangeDimensions();
    void OnAutoBalloon();
    void OnAlignBalloons();
    void OnInsertSheetPicture();
    void EditDrawingPicture(int id);
    void EditDrawingSketch(int id);
    /// Asks for the cells of a table. 0 makes a new one.
    void EditCustomTable(int id);
    void OnPrintDrawings();
    void EditDrawingView(int id);
    /// Asks how deep a break-out of a view goes. An index past the last one adds it.
    void EditBreakOut(int viewId, std::size_t index, drawing::BreakOut breakOut);
    void EditDrawingDimension(int id);
    /// Asks for the text of a note. One without an ID is new.
    void EditDrawingNote(drawing::Note note);
    /// Asks for the texts of a sign. One without an ID is new.
    void EditDrawingSymbol(drawing::Symbol symbol);
    void OnPartsList();
    void OnWeldTable();
    void OnCutTable();
    void OnHarnessSheet();
    void EditHarnessScale(int id);
    /// A table that follows the model. Selects the one that is there already.
    void AddModelTable(drawing::TableKind kind, const QString& title);
    /// Adds a line to the revision table of the sheet, or changes one.
    void OnRevisionTable();
    void OnNewSheet();
    void OnDeleteSheet();
    void OnSheetSetup();
    void OnEditSheet();
    void EditSheet(bool withDrawing);
    enum class DrawingFormat { Pdf,
                               Dxf,
                               Dwg };
    void OnExportDrawing(DrawingFormat format);
    /// The program that writes DWG files. Empty when it is not there.
    [[nodiscard]] std::filesystem::path DwgProgram() const;
    void OnOpenTemplate();
    void OnSaveTemplate();
    void OnTitleBlock();
    /// The sheet of a new document: the standard one, or from the template that the user chose for it.
    [[nodiscard]] drawing::Drawing FreshDrawing() const;
    /// The template that the user starts new drawings with, or nothing.
    [[nodiscard]] std::optional<drawing::Drawing> StartTemplate() const;
    /// Nothing was asked about the drawing yet, and nothing is on it.
    [[nodiscard]] bool IsDrawingUntouched() const;
    /// Asks for the paper and makes the drawing new. False when the user cancels.
    bool StartDrawing();
    std::optional<drawing::Drawing> AskForPaper(bool asksForUnit);
    void PlaceDrawingCanvas();

    /// True when a finished sketch can be used.
    [[nodiscard]] bool HasSketch() const;
    [[nodiscard]] bool HasSpaceSketch() const;
    void OnExtrude();

protected:
    void showEvent(QShowEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class FeatureForm; // The panels of the feature commands
    friend class ParameterDialog;
    friend class Simulation;  // The Simulate tab
    friend class Aircraft;    // The Aircraft tab
    friend class VoiceControl; // Spoken commands
    friend class SpokenQuestions;
    friend class PluginController; // The Addons tab
    friend class AddonHost;        // Add-ons with a program of their own
    friend class MachiningController; // The CAM tab
    friend class MotionController;    // The Motion tab
    friend class AssistantTools;      // What AI programs and the chat can use
    friend class ChatController;      // AI Chat
    friend class UpdateController;    // New versions of SPARK3D
    friend class FreeModeController;  // Lets the parts of an assembly go
    friend class BuildingController; // The Building tab
<<<<<<< HEAD
    friend class KicadController;    // Circuits and boards in KiCad
=======
    friend class WeldCommands;        // Many welds at once
>>>>>>> 99bf41a3 (Add the Weld feature, Weld All Joints and weld metal in the parts list [skip ci])
    friend class CustomPartsWindow;   // The user's parts in the Content Center

    document::ICommandSession& session_;
    document::ComponentLibrary components_;
    std::map<std::string, std::shared_ptr<const io::PointCloud>> loadedClouds_; // By file. Null: it cannot be read
    bool readsClouds_ = false;
    std::set<std::string> leaveOutOnOpen_; // Parts that the document which opens next does without
    std::string lastStandardPart_; // The key of the one that was placed last
    std::shared_ptr<document::ComponentDrag> drag_; // While the mouse drags a part
    std::vector<document::ComponentPlace> dragged_;
    QString stoppedAt_; // What the status bar says about a part that touches another one
    bool showsJointOrigins_ = false;
    /// The exploded view. A document keeps it, but opens with its parts together.
    struct ExplodedView {
        bool on = false;
        double spacing = 100.0;                     // In percent of the usual gap
        std::map<std::string, kernel::Vec3> moved;  // By hand, from where the spacing puts a body
        bool trails = true;                         // Only a presentation can switch them off
        [[nodiscard]] QString ToText() const;       // Empty when nothing was changed
        static ExplodedView FromText(const QString& text);
    };
    ExplodedView exploded_;
    QString savedExploded_;
    /// What a presentation has besides the session, which holds its model and, in a record, its views.
    struct Presentation {
        QString model; // The file
        QString savedModel;
        QDateTime modelTime; // See PresentedFileTime
        int shown = 0;       // The ID of the view
        std::vector<package::PackedEntry> unusedMedia{}; // Left out of the file, in case Undo needs them again
    };
    std::optional<Presentation> presentation_; // Empty for a part or an assembly
    std::shared_ptr<RecoveryStore> recovery_;
    QTimer* recoveryTimer_ = nullptr;
    bool recoveryFailed_ = false;
    bool isRecovered_ = false; // Has changes that were never saved
    struct ExplodedDrag {
        std::string bodyId;
        kernel::Vec3 grabbed{};
        kernel::Vec3 before{}; // What was in ExplodedView::moved
    };
    std::optional<ExplodedDrag> explodedDrag_;
    /// Takes the drags of a body while the panel of a form is open: the point, and whether it begins.
    std::function<void(const std::string&, const kernel::Vec3&, bool)> formDrag_;
    std::string formDragBody_;
    std::vector<viewport::SelectionInfo> keptSelection_; // What was selected before EditFeature
    /// What is drawn around a part that is edited in its assembly, as the assembly was at the start.
    struct Surroundings {
        QString assembly;
        std::vector<kernel::Shape> shapes; // Where the part has its own origin
        std::string version;               // Shown for the editing. Empty when the file showed it already
        std::string versionBefore;
        bool opened = false; // The part was not open before
    };
    std::shared_ptr<const Surroundings> surroundings_;
    std::shared_ptr<const Surroundings> shownSurroundings_; // In the 3D view
    bool hidesSurroundings_ = false;
    QToolButton* returnButton_ = nullptr;
    QAction* returnAction_ = nullptr;
    QStringList returnTo_;   // The assemblies that a part was opened from, the outer one first
    std::pair<std::string, std::string> placeAgain_; // The part file that "+" in the panel places next, and its version
    viewport::ViewportWidget* viewport_ = nullptr;
    viewport::SelectionInfo selection_;                 // Picked last
    std::vector<viewport::SelectionInfo> selectedItems_; // Everything that is selected
    bool showingPicks_ = false;                          // The selection changes for a pick field.
    bool pickedByMouse_ = false;                         // The next selection comes from a click.
    QString lastCommand_;                                // For "Repeat"
    QWidget* documentArea_ = nullptr; // Everything between the docks
    QGridLayout* documentGrid_ = nullptr;
    QWidget* viewportHost_ = nullptr; // The document that is worked on
    enum class WindowLayout { Single,
                              SideBySide,
                              Stacked };
    WindowLayout windowLayout_ = WindowLayout::Single;
    std::vector<QWidget*> windowParts_;  // Titles and pictures while several documents are shown
    QToolButton* windowTitle_ = nullptr; // Of the document that is worked on
    void BuildDocumentWindows();
    void ArrangeWindows(WindowLayout wanted);
    void ShowDocumentWindows();
    [[nodiscard]] QWidget* MakeWindowTitle(const QString& name, bool isShown, QToolButton* tab, QToolButton* close);
    [[nodiscard]] DocumentPicture PictureOfShown() const;
    [[nodiscard]] static DocumentPicture PictureOfAside(const OpenDocument& document);
    [[nodiscard]] static std::pair<QToolButton*, QToolButton*> ButtonsOf(const OpenDocument& document);
    QVBoxLayout* viewportLayout_ = nullptr;
    ViewCubeWidget* viewCube_ = nullptr;
    ViewOptions viewOptions_;
    DocumentView documentView_;
    DocumentView savedDocumentView_;
    std::optional<ViewCenter> viewLock_;
    kernel::Vec3 dragCenter_{}; // What a drag of the cube turns the view around
    QWidget* navBar_ = nullptr;
    std::vector<std::pair<viewport::NavigationTool, QToolButton*>> navButtons_;
    QFrame* miniToolbar_ = nullptr;
    std::vector<std::pair<viewport::SelectionKind, QToolButton*>> miniButtons_;
    QWidget* homePage_ = nullptr;
    QListWidget* recentFiles_ = nullptr;
    MarkingMenuWidget* markingMenu_ = nullptr;
    help::HelpPopup* help_ = nullptr;

    SketchCanvas* sketchCanvas_ = nullptr; // Created with the first sketch
    bool inSketch_ = false;
    /// How far beside something a click may land, as a multiple of what the
    /// mouse needs.
    [[nodiscard]] double PointerReach() const;
    bool byTouch_ = false; // The tablet shows the sketch and the drawing sheet
    shell::Pointer pointer_ = shell::Pointer::Finger;
    std::optional<viewport::CameraState> viewBeforeSketch_;
    std::optional<viewport::SectionView> sectionBeforeSketch_;
    bool sketchSliced_ = false;
    document::FeatureNode openSketch_; // Without an ID while the sketch is new
    std::string lastSketchId_;
    int sketchTabIndex_ = -1;
    int tabBeforeSketch_ = 0; // Where closing the sketch returns to
    std::vector<QToolButton*> sketchButtons_;
    std::vector<QWidget*> modelControls_; // Switched off while sketching

    std::shared_ptr<AnnotationModel> annotations_;
    int selectedAnnotation_ = 0;
    std::string selectedDatum_;
    std::string constraintTool_; // The command that the clicks in the sketch are for
    bool choosingPlane_ = false; // For a new sketch
    QLabel* planeHint_ = nullptr;
    QLabel* pickHint_ = nullptr; // Beside the pointer
    QString resumeCommand_;      // Goes on when the sketch for it is finished
    FirstShape firstShape_ = FirstShape::None;
    std::function<bool(const QKeyEvent&)> typeValue_; // Of the open panel, for numbers typed over the view

    SectionTool* sectionTool_ = nullptr;
    PlaceTool* placeTool_ = nullptr; // A part that hangs on the pointer
    MoveTool* moveTool_ = nullptr;   // Free Move and Free Rotate
    AssembleTool* assembleTool_ = nullptr;
    RelationMarks* relationMarks_ = nullptr;
    enum class Relations { None, All, OfParts, Broken };
    Relations shownRelations_ = Relations::None;
    std::vector<std::string> relationParts_; // The bodies, for Relations::OfParts
    bool showsFreedom_ = false;
    std::uint64_t assembled_ = 0; // The model right after Assemble has held two parts
    QPointF pressedAt_;           // In the 3D view
    QTimer* snapTimer_ = nullptr;
    QPoint snapPointer_;
    QWidget* snapMark_ = nullptr;
    /// Parts that the user has moved away from where their relationships hold them, until the next change.
    std::map<std::string, kernel::Plane3> loose_;
    viewport::DisplayMode visualStyle_ = viewport::DisplayMode::ShadedWithEdges;
    viewport::GroundAndShadows groundAndShadows_;
    viewport::ObjectVisibility objectVisibility_;

    Simulation* simulation_ = nullptr; // Null in builds that cannot simulate
    std::string unusedSimulation_;     // Kept for saving in such builds
    int simulateTabIndex_ = -1;

    drawing::DrawingEditor drawing_;
    std::optional<electronics::Device> device_; // The document is an electronic device
    std::string boardRecord_; // The record in the history that `device_` was read from
    std::string circuitSetup_; // How that device is simulated, or nothing
    std::string savedCircuitSetup_;
    std::string wiring_; // Wires between the devices of an assembly, or nothing
    std::string savedWiring_;
    std::filesystem::path circuitProgram_; // Empty: beside the app
    std::filesystem::path cadmpegProgram_; // Empty: beside the app
    std::filesystem::path dwgProgram_;     // Empty: beside the app
    Aircraft* aircraft_ = nullptr;         // Null in builds without JSBSim
    std::string aircraftData_;             // The text of a design.json when the document is an aircraft
    std::string savedAircraftData_;
    std::filesystem::path designsFolder_;  // Empty: beside the app
    std::filesystem::path airflowProgram_; // Empty: beside the app
    int aircraftTabIndex_ = -1;
    std::shared_ptr<const drawing::Model> drawingModel_;
    std::uint64_t drawingModelId_ = 0; // Content of the document that drawingModel_ shows
    bool drawingHasPartColors_ = false;
    QString drawingExploded_;          // The exploded view that drawingModel_ shows, see ExplodedView::ToText
    std::uint64_t savedDrawingId_ = 0;
    QWidget* drawingPage_ = nullptr; // Created when the Drawing tab is first opened
    DrawingCanvas* drawingCanvas_ = nullptr;
    QTabBar* sheetTabs_ = nullptr;
    std::vector<QToolButton*> drawingButtons_;
    int drawingTabIndex_ = -1;
    int sheetAnnotateTabIndex_ = -1;
    int modelAnnotateTabIndex_ = -1;
    bool drawingShown_ = false;
    bool ribbonOfDrawingFile_ = false; // The tabs were last chosen for a drawing in a file of its own
    bool drawingStarted_ = false; // The user has chosen the paper
    std::shared_ptr<DrawingFile> drawingFile_; // Null unless the document is a drawing in a file of its own
    int withDocument_ = 0;                     // How often WithDocument is running

    RenderPage* renderPage_ = nullptr; // Created when the Render tab is first opened
    int renderTabIndex_ = -1;
    bool renderShown_ = false;
    PdmTouchWindow* pdmTouchWindow_ = nullptr; // Created when the tablet first shows the vault
    PdmPage* pdmPage_ = nullptr; // Created when the Spark Vault tab is first opened
    int pdmTabIndex_ = -1;
    bool pdmShown_ = false;
    std::vector<std::pair<QToolButton*, int>> pdmButtons_; // With their PdmCommand
    std::shared_ptr<const RenderSettings> render_; // Of the document. Never null
    std::shared_ptr<const RenderSettings> savedRender_;

    QTabWidget* ribbon_ = nullptr;
    enum class TabUse { Model, Part, Assembly, Presentation, Sketch, Sheet, Environment, Tools, Always };
    static constexpr const char* kFinishEnvironment = "finishEnvironmentButton";
    std::vector<TabUse> tabUses_;    // By the number of the tab
    std::set<int> openEnvironments_; // Tabs
    int environmentsTabIndex_ = -1;
    bool isAssembly_ = false; // Started as one, also while it is still empty
    int tabBeforeHome_ = -1;
    bool atHome_ = false;     // The Home page is shown
    QTreeWidget* modelBrowser_ = nullptr;
    std::optional<std::map<QString, bool>> browserRows_; // Of a document that comes back: the rows that were open
    QTabBar* browserMode_ = nullptr; // Assembly or Modeling
    int browserFilter_ = 0;          // Of RowTrait: what to leave out
    std::string redefineSketch_;     // Waits for its new plane
    QTreeWidget* drawingBrowser_ = nullptr; // Sheets and views, in place of the model while a sheet is shown
    QDockWidget* browserDock_ = nullptr;
    QDockWidget* rocketDock_ = nullptr;
    RocketPanel* rocketPanel_ = nullptr;
    std::string savedRocketSetup_;
    int rocketTabIndex_ = -1;
    QDockWidget* rocketFlightDock_ = nullptr; // Created with the first flight that is shown
    FlightPlayer* rocketPlayer_ = nullptr;
    QToolButton* homeTab_ = nullptr;
    QToolButton* activeDocTab_ = nullptr;
    QToolBar* documentTabs_ = nullptr;
    QWidget* tabStrip_ = nullptr; // Around the tabs, see TabStrip
    std::vector<std::shared_ptr<OpenDocument>> documents_; // In the order of their tabs
    std::shared_ptr<OpenDocument> shown_;                  // The one that the members of this class hold
    bool isReplaceable_ = true;                            // The empty document of the start, which nobody asked for
    QString recoveryKey_;
    int recoveryCounter_ = 0;
    std::string rocketSetupToShow_; // On its way to the rocket panel
    TitleLabel* titleLabel_ = nullptr;
    QComboBox* filterChoice_ = nullptr; // The data of an entry is its SelectionFilter.
    std::vector<viewport::SelectionInfo> wholeFeatures_; // What the filter "Features" has selected
    std::string selectedFeature_;                        // The feature of the last one of them
    QMenu* otherMenu_ = nullptr;
    QMenu* moreMenu_ = nullptr;
    QToolButton* otherButton_ = nullptr; // Offers otherMenu_ beside the pointer
    QTimer* pauseTimer_ = nullptr;
    QPoint restedAt_;                // In the 3D view
    std::optional<QPoint> menuAt_;   // Where in the 3D view the marking menu was opened
    QComboBox* materialCombo_ = nullptr;
    QComboBox* appearanceCombo_ = nullptr;
    materials::Material activeMaterial_;
    std::optional<materials::Material> documentMaterial_; // Came with the document
    std::vector<materials::Material> materialsInFile_;    // Those of single bodies, with the values that the file has
    std::vector<viewport::BodyLook> bodyLooks_;
    std::shared_ptr<DecalImages> decalImages_;
    std::optional<document::Decal> previewedDecal_; // Of the open panel
    bool showsCenterOfMass_ = false;
    std::set<std::string> hiddenBodies_;
    std::pair<int, std::set<std::string>> takenView_; // The design view that hiddenBodies_ comes from, and what it hid
    bool partColors_ = false;
    QString activeMaterialName_ = QStringLiteral("Generic");
    double activeMaterialDensityKgM3_ = 1000.0;
    QString activeAppearanceId_ = QStringLiteral("default");
    int docCounter_ = 1;
    QString documentPath_; // Empty until the document is saved
    std::function<bool(const QString&)> openFolder_; // Shows a file in the file manager
    QString documentName_ = QStringLiteral("Part1");
    QString documentTitle_;
    QString sheetPath_; // The spreadsheet that sets the parameters, or empty
    QString savedSheetPath_;
    QByteArray sheetContent_; // What the parameters were last taken from
    std::set<std::string> sheetNames_; // Lower case. These parameters are changed in the spreadsheet only.
    QFileSystemWatcher* sheetWatcher_ = nullptr;
    QTimer* sheetTimer_ = nullptr;
    std::uint64_t savedContentId_ = 0;
    materials::Material savedMaterial_;
    QString savedAppearanceId_;
    std::vector<QAction*> sketchShortcuts_; // Active only while sketching
    std::vector<QAction*> modelShortcuts_;  // Active only while not sketching
    std::vector<QAction*> drawingShortcuts_; // Active only while the sheet is shown
    std::vector<QAction*> aliasActions_;     // One for every letter that a command begins with
    std::map<QString, QAction*> keyActions_; // By command
    std::map<QString, std::vector<QPointer<QObject>>> commandControls_; // Buttons and menu entries of each command
    std::shared_ptr<CommandCatalog> catalog_;
    AliasBox* aliasBox_ = nullptr;
    mutable std::shared_ptr<AppOptions> options_; // Read when they are first needed
    QLabel* errorLabel_ = nullptr;
    QTimer* errorTimer_ = nullptr;
    QLabel* bodyCountLabel_ = nullptr;
    QToolButton* unitButton_ = nullptr; // In the status bar
    QLabel* dofStatusLabel_ = nullptr;
#ifdef SPARK3D_HAS_ASSISTANT
    AssistantConnection* assistant_ = nullptr; // Created when it is first needed
    QDialog* assistantWindow_ = nullptr;
#endif
#ifdef SPARK3D_HAS_VOICE
    VoiceControl* voice_ = nullptr; // Created with its window
#endif
    SpaceMouseController spaceMouse_;
    QTimer* spaceMouseTimer_ = nullptr; // Runs while the cap is held
    double spaceMouseMovedAt_ = 0.0;
    kernel::Vec3 spaceMousePivot_{};
    bool spaceMousePivotKnown_ = false;
};

} // namespace spark3d::ui::desktop
