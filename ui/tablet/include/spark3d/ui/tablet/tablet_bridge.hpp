#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/shell/workspace_host.hpp"
#include "spark3d/ui/tablet/live_edit.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/section_cut.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QPainter;
class QTimer;

namespace spark3d::ui::tablet {

class QuickVtkViewport;

/// Everything the QML interface shows and can ask for. It changes the document itself for direct
/// modeling, and runs the desktop workspace's commands for everything else.
class TabletBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString title READ Title NOTIFY TitleUpdated)
    Q_PROPERTY(QString toastMessage READ ToastMessage NOTIFY ToastUpdated)

    // What is selected: "none", "face", "edge", "body" or "sketch"
    Q_PROPERTY(QString selectionKind READ SelectionKindString NOTIFY SelectionUpdated)
    Q_PROPERTY(QString selectionLabel READ SelectionLabel NOTIFY SelectionUpdated)
    /// The body of the selected item, or empty with several items
    Q_PROPERTY(QString selectionBody READ SelectionBody NOTIFY SelectionUpdated)
    /// The size of the selected item, such as "R 5 mm"
    Q_PROPERTY(QString selectionSize READ SelectionSize NOTIFY SelectionUpdated)
    /// A command of the desktop has its panel open, and taps on the model belong to it
    Q_PROPERTY(bool panelOpen READ PanelOpen NOTIFY SelectionUpdated)
    /// What can be done with the selection, each with id, label, icon and active
    Q_PROPERTY(QVariantList actions READ Actions NOTIFY EditUpdated)

    // The value that was dragged or typed last
    Q_PROPERTY(bool editActive READ EditActive NOTIFY EditUpdated)
    Q_PROPERTY(double editValue READ EditValue NOTIFY EditUpdated)
    Q_PROPERTY(QString editText READ EditText NOTIFY EditUpdated)
    /// What can be dragged in the view, each with visible, kind ("arrow", "turn" or "section"),
    /// x, y, angle in degrees from pointing right, name, value, unit, text and labeled
    Q_PROPERTY(QVariantList handles READ Handles NOTIFY HandleUpdated)
    Q_PROPERTY(int handleCount READ HandleCount NOTIFY HandleUpdated)
    /// The camera's right, up and forward directions, for the orientation cube
    Q_PROPERTY(QVariantList viewAxes READ ViewAxes NOTIFY CameraUpdated)

    /// The Measure command: on, hint, error, and rows with label and value
    Q_PROPERTY(QVariantMap measure READ MeasureState NOTIFY SelectionUpdated)
    /// The line between two measured items in the view: visible, x1, y1, x2, y2 and text
    Q_PROPERTY(QVariantMap measureLine READ MeasureLine NOTIFY HandleUpdated)
    /// The section view: on, base ("side", "front", "top" or "face"), offset, text and flipped, and
    /// low and high, the offsets at both ends of the model
    Q_PROPERTY(QVariantMap section READ SectionState NOTIFY SectionUpdated)

    /// How far apart the exploded view of a view-only interface draws the parts, in percent of the
    /// usual gap. 0 shows them in their places.
    Q_PROPERTY(double spread READ Spread WRITE setSpread NOTIFY SpreadUpdated)

    // Side panels
    Q_PROPERTY(QVariantList items READ Items NOTIFY DocumentUpdated)
    Q_PROPERTY(QVariantList history READ History NOTIFY DocumentUpdated)
    Q_PROPERTY(bool canUndo READ CanUndo NOTIFY DocumentUpdated)
    Q_PROPERTY(bool canRedo READ CanRedo NOTIFY DocumentUpdated)
    Q_PROPERTY(bool hasHidden READ HasHidden NOTIFY DocumentUpdated)
    Q_PROPERTY(QString displayMode READ DisplayModeName NOTIFY AppearanceUpdated)

    /// The open sketch: open, tool, construction, hasSelection and status
    Q_PROPERTY(QVariantMap sketch READ Sketch NOTIFY SketchUpdated)
    Q_PROPERTY(bool pageCovered READ PageCovered NOTIFY PageRedrawn)
    /// The open drawing sheet: open, tool, hasSelection, canUndo, canRedo, sheets and current
    Q_PROPERTY(QVariantMap sheet READ Sheet NOTIFY SheetUpdated)
    /// The photorealistic picture: open, canUndo, canRedo, and the material of what is selected
    Q_PROPERTY(QVariantMap render READ Render NOTIFY RenderUpdated)
    /// Its text, and how much of the finished picture is made: saving, from 0 to 1, or negative
    Q_PROPERTY(QVariantMap renderProgress READ RenderProgress NOTIFY RenderProgressed)
    /// "materials", "lighting", "background", "camera", "picture", or empty while no panel is open
    Q_PROPERTY(QString renderPanel READ RenderPanel WRITE SetRenderPanel NOTIFY RenderUpdated)
    /// What the open panel can set, each with kind, id, label, text, value, least, most, unit,
    /// choices and usable
    Q_PROPERTY(QVariantList renderControls READ RenderControls NOTIFY RenderUpdated)
    Q_PROPERTY(int renderControlCount READ RenderControlCount NOTIFY RenderUpdated)
    /// The materials that fit the search, each with id and name
    Q_PROPERTY(QVariantList renderMaterials READ RenderMaterials NOTIFY RenderMaterialsUpdated)
    /// Another number whenever there are more pictures of materials
    Q_PROPERTY(int renderPictures READ RenderPictures NOTIFY RenderPicturesUpdated)
    /// False when the tablet runs without the desktop workspace, and so without its commands
    Q_PROPERTY(bool hasHost READ HasHost NOTIFY HostUpdated)
    // The description of an icon: id, title, text, held and the icon's area x, y, width
    // and height. Empty when none is shown.
    Q_PROPERTY(QVariantMap help READ Help NOTIFY HelpUpdated)
    Q_PROPERTY(bool canAsk READ CanAsk NOTIFY HelpUpdated)

public:
    explicit TabletBridge(document::ICommandSession& session, QObject* parent = nullptr);

    /// The desktop workspace, whose commands, files and sketches the tablet uses.
    void SetHost(shell::WorkspaceHost* host);
    void SetViewport(viewport::ViewportWidget* viewport);
    void SetQuickViewport(QuickVtkViewport* viewport);
    /// For an app that only shows models. Nothing changes the document then, a tap selects one whole
    /// body, and a second tap on it takes the selection away.
    void SetViewOnly(bool viewOnly);
    /// Forgets everything about the last document. Call when another one takes its place.
    void StartOver();
    /// While false, changes in the shared viewport are left to the desktop.
    void SetShown(bool shown);

    /// The shared viewport selected something, or its selection is gone.
    void UpdateSelection(const viewport::SelectionInfo& sel);
    /// Result of a tap on the model at a place in the view. `twice` is for a double tap.
    void Picked(const viewport::SelectionInfo& item, double x, double y, bool twice);
    /// A tap found a work plane, axis or point, where the model shows `item`.
    void DatumPicked(const std::string& id, const viewport::SelectionInfo& item, double x, double y);
    void UpdateCamera(const viewport::CameraState& camera);
    /// Puts the arrows away while an exploded view is shown.
    void PutArrowsAway();
    void UpdateTitle(const QString& title);
    /// Call after every change of the document.
    void UpdateDocument();
    /// Call when the open sketch changed.
    void UpdateSketch();
    /// Call when the panel of a command was opened or closed.
    void UpdatePanel();
    /// Call when the open drawing sheet changed.
    void UpdateSheet();
    /// Call when something on the page with the photorealistic picture changed.
    void UpdateRender(shell::RenderChange what);
    /// The picture of a material, by its place in `renderMaterials`. Empty until it is made.
    [[nodiscard]] QImage MaterialPicture(int index) const;
    void ShowToast(const QString& message);
    void PaintPage(QPainter& painter, int width, int height);
    /// Where the panel of a command lies. The sketch is drawn on top of everything, so it leaves
    /// this place out. Empty without a panel.
    void SetCovered(const QRect& place);
    [[nodiscard]] bool PageCovered() const noexcept { return !covered_.isEmpty(); }

    /// The selected items, in the order in which they were picked.
    [[nodiscard]] const std::vector<viewport::SelectionInfo>& SelectedItems() const noexcept { return items_; }
    /// The selected work plane, axis or point. Empty for none.
    [[nodiscard]] const std::string& SelectedDatum() const noexcept { return datumId_; }
    [[nodiscard]] QString Title() const { return title_; }
    [[nodiscard]] QString ToastMessage() const { return toast_; }
    [[nodiscard]] QString SelectionKindString() const;
    [[nodiscard]] QString SelectionLabel() const;
    [[nodiscard]] QString SelectionBody() const;
    [[nodiscard]] QString SelectionSize() const;
    [[nodiscard]] bool PanelOpen() const;
    [[nodiscard]] QVariantList Actions() const;
    [[nodiscard]] bool EditActive() const noexcept { return edit_.Active(); }
    [[nodiscard]] double EditValue() const noexcept { return edit_.Value(activeHandle_); }
    [[nodiscard]] QString EditText() const;
    [[nodiscard]] QVariantList Handles() const;
    [[nodiscard]] int HandleCount() const;
    [[nodiscard]] QVariantMap MeasureState() const;
    [[nodiscard]] QVariantMap MeasureLine() const;
    [[nodiscard]] QVariantMap SectionState() const;
    [[nodiscard]] double Spread() const noexcept { return spread_; }
    void setSpread(double percent);
    [[nodiscard]] QVariantList ViewAxes() const;
    [[nodiscard]] QVariantList Items() const;
    [[nodiscard]] QVariantList History() const;
    [[nodiscard]] bool CanUndo() const;
    [[nodiscard]] bool CanRedo() const;
    [[nodiscard]] bool HasHidden() const noexcept { return !hidden_.empty(); }
    [[nodiscard]] QString DisplayModeName() const;
    [[nodiscard]] QVariantMap Sketch() const;
    [[nodiscard]] QVariantMap Sheet() const;
    /// A sketch or a sheet takes the place of the 3D view.
    [[nodiscard]] bool SheetOpen() const;
    [[nodiscard]] bool RenderOpen() const;
    [[nodiscard]] bool PageOpen() const { return RenderOpen() || SheetOpen() || SketchOpen(); }
    [[nodiscard]] QVariantMap Render() const;
    [[nodiscard]] QVariantMap RenderProgress() const;
    [[nodiscard]] const QString& RenderPanel() const noexcept { return renderPanel_; }
    void SetRenderPanel(const QString& name);
    [[nodiscard]] const QVariantList& RenderControls() const noexcept { return renderControls_; }
    [[nodiscard]] int RenderControlCount() const noexcept { return static_cast<int>(renderControls_.size()); }
    [[nodiscard]] QVariantList RenderMaterials() const;
    [[nodiscard]] int RenderPictures() const noexcept { return renderPictures_; }
    [[nodiscard]] bool HasHost() const noexcept { return host_ != nullptr; }

    // --- Gestures, in view coordinates. While a sketch or a sheet is open they go to it. ---
    Q_INVOKABLE void setViewSize(double width, double height);
    /// How much of the view the panel at its right edge covers. Fit keeps the model beside it.
    Q_INVOKABLE void setCoveredRight(double width);
    /// Whether the next touches come from a pen or a mouse, which hit what they
    /// point at, or from a finger.
    Q_INVOKABLE void pointWith(bool fine);
    Q_INVOKABLE void tap(double x, double y);
    Q_INVOKABLE void doubleTap(double x, double y);
    /// A tap or the second of two, once the touch that made it is over. A panel that opened during the touch
    /// would keep its end away from Qt, and the next tap would then be lost.
    Q_INVOKABLE void tapWhenLifted(double x, double y, bool twice, bool fine);
    /// A tap on a handle that belongs to a double tap on the model: the first tap was here a moment
    /// ago, and made the handle appear. Runs doubleTap and returns true, or returns false.
    Q_INVOKABLE bool secondTap(double x, double y);
    Q_INVOKABLE void orbit(double dx, double dy);
    /// One finger starts to drag. A selected part of an assembly follows it. Anywhere else, the view turns.
    Q_INVOKABLE void grab(double x, double y);
    Q_INVOKABLE void dragTo(double x, double y, double dx, double dy);
    Q_INVOKABLE void drop();
    Q_INVOKABLE void pan(double dx, double dy);
    Q_INVOKABLE void zoom(double x, double y, double factor);
    Q_INVOKABLE void drawStart(double x, double y);
    Q_INVOKABLE void drawMove(double x, double y);
    Q_INVOKABLE void drawEnd(double x, double y);
    Q_INVOKABLE void drawCancel(double x, double y);

    // --- Values ---
    /// `handle` is an index in `handles`.
    Q_INVOKABLE void handlePress(int handle, double x, double y);
    Q_INVOKABLE void handleMove(double x, double y);
    /// Lengths are in millimeters here, and in the unit of the document in typeHandleValue.
    Q_INVOKABLE void setHandleValue(int handle, double value);
    Q_INVOKABLE void typeHandleValue(int handle, double value);
    /// Sets the value that was changed last.
    Q_INVOKABLE void setEditValue(double value);
    /// Keeps the current value and clears the selection.
    Q_INVOKABLE void finishEdit();
    Q_INVOKABLE void cancelEdit();

    /// Name of the drawing that stands for a step of the history.
    [[nodiscard]] static QString IconFor(const document::FeatureNode& feature);

    // --- Commands ---
    /// Runs an entry of `actions` or `menu`, or a desktop command by its name.
    Q_INVOKABLE void run(const QString& command);
    /// The groups of a menu, each with a title and commands that have id, label and icon.
    /// Knows "File", "Sketch", "Insert", "Construct", "Transform", "Tools" and "More".
    Q_INVOKABLE QVariantList menu(const QString& name) const;
    /// Every command whose name contains `text`.
    Q_INVOKABLE QVariantList search(const QString& text) const;
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void finishSketch();
    /// Shows another sheet of the drawing, counted from 0.
    Q_INVOKABLE void showSheet(int index);

    // --- The photorealistic picture ---
    /// Takes a value as shell::HostControl has it.
    Q_INVOKABLE void setRenderControl(const QString& id, double value);
    Q_INVOKABLE void searchMaterials(const QString& text);
    Q_INVOKABLE void useMaterial(const QString& id);
    /// The space around the picture that panels cover.
    Q_INVOKABLE void setRenderMargins(double left, double top, double right, double bottom);

    // --- Looking into the model ---
    Q_INVOKABLE void toggleMeasure();
    Q_INVOKABLE void toggleSection();
    /// Takes a base as in `section`. "face" uses the selected flat face.
    Q_INVOKABLE void setSectionBase(const QString& base);
    Q_INVOKABLE void flipSection();

    // --- Steps of the history ---
    Q_INVOKABLE void editStep(const QString& featureId);
    Q_INVOKABLE void deleteStep(const QString& featureId);
    Q_INVOKABLE void suppressStep(const QString& featureId);
    /// Moves a step by one place, earlier or later.
    Q_INVOKABLE void moveStep(const QString& featureId, bool later);
    /// Leaves out everything after a step, or brings all steps back when the ID is empty.
    Q_INVOKABLE void rollBackTo(const QString& featureId);

    // --- Help ---
    /// Shows what the icon with this id does. A finger `held` it, or a mouse rests on it.
    Q_INVOKABLE void showHelp(const QString& id, const QRectF& icon, bool held);
    /// The mouse came to the icon or the description of `id`, or left it. The description stays for a
    /// moment, so that the mouse can go from one to the other.
    Q_INVOKABLE void hoverHelp(const QString& id, bool over);
    Q_INVOKABLE void hideHelp();
    /// Opens the manual at the description on show, or at the start.
    Q_INVOKABLE void openManual();
    /// Listens to a question about the description on show.
    Q_INVOKABLE void askManual();
    [[nodiscard]] static bool CanAsk();
    [[nodiscard]] const QVariantMap& Help() const noexcept { return help_; }

    // --- View and side panels ---
    Q_INVOKABLE void fitAll();
    /// "front", "back", "left", "right", "top", "bottom" or "home"
    Q_INVOKABLE void setView(const QString& name);
    Q_INVOKABLE void setDisplayMode(const QString& name);
    Q_INVOKABLE void applyAppearance(const QString& presetId);
    /// Accepts "studio", "warm" or "lab".
    Q_INVOKABLE void applyLighting(const QString& presetId);
    Q_INVOKABLE QVariantList appearances() const;
    Q_INVOKABLE void selectItem(const QString& id);
    Q_INVOKABLE void toggleVisible(const QString& bodyId);
    Q_INVOKABLE void isolate(const QString& bodyId);
    Q_INVOKABLE void showAll();
    Q_INVOKABLE void setFeatureParameter(const QString& featureId, const QString& name, double value);
    /// The same with a length in the unit of the document.
    Q_INVOKABLE void typeFeatureParameter(const QString& featureId, const QString& name, double value);

signals:
    void TitleUpdated();
    void ToastUpdated();
    void toastShown(); // Also when the same message comes twice
    void SelectionUpdated();
    void EditUpdated();
    void HandleUpdated();
    void SectionUpdated();
    void SpreadUpdated();
    void CameraUpdated();
    void DocumentUpdated();
    void SketchUpdated();
    void SheetUpdated();
    void RenderUpdated();
    void RenderProgressed();
    void RenderMaterialsUpdated();
    void RenderPicturesUpdated();
    /// The open sketch or sheet looks different now.
    void PageRedrawn();
    void AppearanceUpdated();
    void FinishChosen(const QString& id);
    void HostUpdated();
    void HelpUpdated();
    /// The document changed for good, and other views must follow.
    void DocumentMutated();
    void StatusMessage(const QString& message);

private:
    /// Runs `change` on the viewport that the person sees.
    template <typename Change>
    void OnView(Change change);
    /// Also runs it on the hidden shared viewport, which the desktop shows later.
    template <typename Change>
    void OnEveryView(Change change);
    void StartEdit(EditKind kind);
    void StartDefaultEdit();
    /// True when every selected face can be moved along its normal.
    [[nodiscard]] bool CanOffset() const;
    /// Shows the value that the last drag asked for. False when the document refused it.
    bool ShowPendingValue();
    /// Keeps the current value.
    void CommitEdit();
    /// Shows the document as it is while a value is still changing.
    void SyncViews();
    void Changed(const document::CommandResult& result, const QString& success);
    /// Selects these items, and shows them in the shared viewport.
    void Select(std::vector<viewport::SelectionInfo> items);
    /// Takes over what the shared viewport has selected.
    void AdoptSelection();
    void PickedForMeasuring(const viewport::SelectionInfo& item, bool twice);
    /// The sketch that shows at a place in the view, where the model shows `behind`.
    [[nodiscard]] std::string SketchAt(double x, double y, const viewport::SelectionInfo& behind) const;
    void PickAt(double x, double y, bool twice);
    [[nodiscard]] double PickRadius() const;
    void UpdateMeasurement();
    void ApplySection();
    [[nodiscard]] bool Exploded() const;
    [[nodiscard]] std::optional<viewport::SectionCut> CutAtSelection() const;
    void Combine(kernel::BooleanOp op, const QString& success);
    /// The type of the selected items, or None.
    [[nodiscard]] viewport::SelectionKind Kind() const;
    [[nodiscard]] std::vector<std::string> SelectedIds() const;
    /// Runs something that may open a panel of the desktop workspace.
    void WithHost(const std::function<void(shell::WorkspaceHost&)>& action);
    void SelectSketch(const std::string& id);
    void ClearSelection();
    /// Moves a model that fills the view to where no panel covers it.
    void LeaveRoom();
    void DeleteFace();
    void LookAtFace();
    void AddPrimitive(const QString& kind);
    /// A shape of the usual size beside the bodies that are there. Nothing for an unknown one.
    [[nodiscard]] std::optional<document::FeatureNode> PrimitiveOf(const QString& kind) const;
    void ApplyHidden();
    void Travel(bool redo);
    void RunOnHost(const std::string& command);
    /// False while a drawing sheet covers the sketch.
    [[nodiscard]] bool SketchOpen() const;
    /// The section plane has a handle too, after those of the edit.
    [[nodiscard]] EditHandle HandleAt(int handle) const;
    [[nodiscard]] double HandleValue(int handle) const;
    [[nodiscard]] QVariantMap ShowHandle(int handle) const;
    /// Where a handle is now, without the offset that keeps a turning knob off the center.
    [[nodiscard]] kernel::Vec3 HandleBase(int handle) const;
    [[nodiscard]] std::optional<viewport::ScreenPoint> OnScreen(const kernel::Vec3& point) const;
    /// Screen distance for one millimeter along a direction. Zero when it points at the viewer.
    [[nodiscard]] viewport::ScreenPoint ScreenPerMm(const kernel::Vec3& base, const kernel::Vec3& direction) const;

    document::ICommandSession& session_;
    shell::WorkspaceHost* host_ = nullptr;
    viewport::ViewportWidget* viewport_ = nullptr;
    QuickVtkViewport* quick_ = nullptr;
    bool shown_ = true;
    bool finePointer_ = false;
    bool viewOnly_ = false;

    std::vector<viewport::SelectionInfo> items_;
    std::optional<QPointF> lastTap_; // On the model
    QElapsedTimer sinceTap_;
    std::string sketchId_; // The selected sketch
    std::string datumId_;  // The selected work plane, axis or point
    QRect covered_;
    bool hostBusy_ = false; // A command of the desktop is running, and may have a panel open
    std::set<std::string> hidden_;

    LiveEdit edit_;
    QTimer* previewTimer_ = nullptr;
    std::optional<double> pendingValue_; // Of the active handle
    int activeHandle_ = 0;
    bool syncing_ = false;
    viewport::ScreenPoint pressAt_{};
    viewport::ScreenPoint pressScale_{}; // Per millimeter, or per degree for a turn seen from the side
    viewport::ScreenPoint pressCenter_{};
    double pressTurn_ = 0.0; // 1 or -1 for a turn seen from the front: which way is clockwise. Else 0
    double pressAngle_ = 0.0;
    double pressValue_ = 0.0;
    int pressHandle_ = -1;

    bool renderOpen_ = false; // As it was told last
    QString renderPanel_ = QStringLiteral("materials");
    QVariantList renderControls_;
    std::vector<shell::HostMaterial> renderMaterials_;
    int renderPictures_ = 0;

    bool measuring_ = false;
    viewport::Measurement measurement_;
    std::optional<viewport::SectionCut> section_;
    double spread_ = 0.0;

    viewport::CameraState camera_{};
    QSizeF viewSize_;
    double coveredRight_ = 0.0;
    viewport::DisplayMode displayMode_ = viewport::DisplayMode::ShadedWithEdges;
    std::string quickAppearance_;
    QString title_;
    QString toast_;
    QVariantMap help_;
    QTimer* helpTimer_ = nullptr;
    QTimer* picturesTimer_ = nullptr;
    int helpHovers_ = 0; // How many parts of it are under the mouse
};

} // namespace spark3d::ui::tablet
