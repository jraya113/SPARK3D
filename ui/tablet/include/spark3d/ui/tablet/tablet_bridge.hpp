#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/shell/workspace_host.hpp"
#include "spark3d/ui/tablet/live_edit.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QObject>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <optional>
#include <set>
#include <string>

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
    /// What can be done with the selection, each with id, label, icon and active
    Q_PROPERTY(QVariantList actions READ Actions NOTIFY EditUpdated)

    // The value that is being dragged or typed
    Q_PROPERTY(bool editActive READ EditActive NOTIFY EditUpdated)
    Q_PROPERTY(double editValue READ EditValue NOTIFY EditUpdated)
    Q_PROPERTY(QString editText READ EditText NOTIFY EditUpdated)
    /// Where the drag arrow is in the view: visible, x, y, and angle in degrees from pointing right
    Q_PROPERTY(QVariantMap handle READ Handle NOTIFY HandleUpdated)
    /// The camera's right, up and forward directions, for the orientation cube
    Q_PROPERTY(QVariantList viewAxes READ ViewAxes NOTIFY CameraUpdated)

    // Side panels
    Q_PROPERTY(QVariantList items READ Items NOTIFY DocumentUpdated)
    Q_PROPERTY(QVariantList history READ History NOTIFY DocumentUpdated)
    Q_PROPERTY(bool canUndo READ CanUndo NOTIFY DocumentUpdated)
    Q_PROPERTY(bool canRedo READ CanRedo NOTIFY DocumentUpdated)
    Q_PROPERTY(bool hasHidden READ HasHidden NOTIFY DocumentUpdated)
    Q_PROPERTY(QString displayMode READ DisplayModeName NOTIFY AppearanceUpdated)

    /// The open sketch: open, tool, construction, hasSelection and status
    Q_PROPERTY(QVariantMap sketch READ Sketch NOTIFY SketchUpdated)
    /// False when the tablet runs without the desktop workspace, and so without its commands
    Q_PROPERTY(bool hasHost READ HasHost NOTIFY HostUpdated)
    // The description of an icon: id, title, text, held and the icon's area x, y, width
    // and height. Empty when none is shown.
    Q_PROPERTY(QVariantMap help READ Help NOTIFY HelpUpdated)

public:
    explicit TabletBridge(document::ICommandSession& session, QObject* parent = nullptr);

    /// The desktop workspace, whose commands, files and sketches the tablet uses.
    void SetHost(shell::WorkspaceHost* host);
    void SetViewport(viewport::ViewportWidget* viewport);
    void SetQuickViewport(QuickVtkViewport* viewport);
    /// While false, changes in the shared viewport are left to the desktop.
    void SetShown(bool shown);

    /// The shared viewport selected something, or its selection is gone.
    void UpdateSelection(const viewport::SelectionInfo& sel);
    /// Result of a tap on the model.
    void Picked(const viewport::SelectionInfo& sel);
    void UpdateCamera(const viewport::CameraState& camera);
    void UpdateTitle(const QString& title);
    /// Call after every change of the document.
    void UpdateDocument();
    /// Call when the open sketch changed.
    void UpdateSketch();
    void ShowToast(const QString& message);
    void PaintSketch(QPainter& painter, int width, int height);

    [[nodiscard]] const viewport::SelectionInfo& Selection() const noexcept { return selection_; }
    [[nodiscard]] QString Title() const { return title_; }
    [[nodiscard]] QString ToastMessage() const { return toast_; }
    [[nodiscard]] QString SelectionKindString() const;
    [[nodiscard]] QString SelectionLabel() const;
    [[nodiscard]] QVariantList Actions() const;
    [[nodiscard]] bool EditActive() const noexcept { return edit_.Active(); }
    [[nodiscard]] double EditValue() const noexcept { return edit_.Value(); }
    [[nodiscard]] QString EditText() const;
    [[nodiscard]] QVariantMap Handle() const;
    [[nodiscard]] QVariantList ViewAxes() const;
    [[nodiscard]] QVariantList Items() const;
    [[nodiscard]] QVariantList History() const;
    [[nodiscard]] bool CanUndo() const;
    [[nodiscard]] bool CanRedo() const;
    [[nodiscard]] bool HasHidden() const noexcept { return !hidden_.empty(); }
    [[nodiscard]] QString DisplayModeName() const;
    [[nodiscard]] QVariantMap Sketch() const;
    [[nodiscard]] bool HasHost() const noexcept { return host_ != nullptr; }

    // --- Gestures, in view coordinates. While a sketch is open they go to the sketch. ---
    Q_INVOKABLE void setViewSize(double width, double height);
    Q_INVOKABLE void tap(double x, double y);
    Q_INVOKABLE void doubleTap(double x, double y);
    Q_INVOKABLE void orbit(double dx, double dy);
    Q_INVOKABLE void pan(double dx, double dy);
    Q_INVOKABLE void zoom(double x, double y, double factor);
    Q_INVOKABLE void drawStart(double x, double y);
    Q_INVOKABLE void drawMove(double x, double y);
    Q_INVOKABLE void drawEnd(double x, double y);
    Q_INVOKABLE void drawCancel(double x, double y);

    // --- Values ---
    Q_INVOKABLE void handlePress(double x, double y);
    Q_INVOKABLE void handleMove(double x, double y);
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
    /// Knows "Sketch", "Insert", "Construct", "Transform", "Tools" and "More".
    Q_INVOKABLE QVariantList menu(const QString& name) const;
    /// Every command whose name contains `text`.
    Q_INVOKABLE QVariantList search(const QString& text) const;
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void finishSketch();

    // --- Help ---
    /// Shows what the icon with this id does. A finger `held` it, or a mouse rests on it.
    Q_INVOKABLE void showHelp(const QString& id, const QRectF& icon, bool held);
    /// The mouse came to the icon or the description of `id`, or left it. The description stays for a
    /// moment, so that the mouse can go from one to the other.
    Q_INVOKABLE void hoverHelp(const QString& id, bool over);
    Q_INVOKABLE void hideHelp();
    /// Opens the manual at the description on show, or at the start.
    Q_INVOKABLE void openManual();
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

signals:
    void TitleUpdated();
    void ToastUpdated();
    void toastShown(); // Also when the same message comes twice
    void SelectionUpdated();
    void EditUpdated();
    void HandleUpdated();
    void CameraUpdated();
    void DocumentUpdated();
    void SketchUpdated();
    void AppearanceUpdated();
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
    /// Shows the value that the last drag asked for. False when the document refused it.
    bool ShowPendingValue();
    /// Keeps the current value.
    void CommitEdit();
    /// Shows the document as it is while a value is still changing.
    void SyncViews();
    void Changed(const document::CommandResult& result, const QString& success);
    void Select(const viewport::SelectionInfo& sel);
    void SelectSketch(const std::string& id);
    void ClearSelection();
    void DeleteFace();
    void LookAtFace();
    void AddPrimitive(const QString& kind);
    void ApplyHidden();
    void Travel(bool redo);
    void RunOnHost(const std::string& command);
    [[nodiscard]] bool SketchOpen() const;
    /// Screen distance for one millimeter along the arrow.
    [[nodiscard]] viewport::ScreenPoint ScreenPerMm() const;

    document::ICommandSession& session_;
    shell::WorkspaceHost* host_ = nullptr;
    viewport::ViewportWidget* viewport_ = nullptr;
    QuickVtkViewport* quick_ = nullptr;
    bool shown_ = true;

    viewport::SelectionInfo selection_{};
    std::string sketchId_; // The selected sketch
    bool pickBody_ = false;
    std::set<std::string> hidden_;

    LiveEdit edit_;
    QTimer* previewTimer_ = nullptr;
    std::optional<double> pendingValue_;
    bool syncing_ = false;
    viewport::ScreenPoint pressAt_{};
    viewport::ScreenPoint pressScale_{};
    double pressValue_ = 0.0;

    viewport::CameraState camera_{};
    QSizeF viewSize_;
    viewport::DisplayMode displayMode_ = viewport::DisplayMode::ShadedWithEdges;
    std::string quickAppearance_;
    QString title_;
    QString toast_;
    QVariantMap help_;
    QTimer* helpTimer_ = nullptr;
    int helpHovers_ = 0; // How many parts of it are under the mouse
};

} // namespace spark3d::ui::tablet
