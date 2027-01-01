#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "command_menu.hpp"
#include "context_actions.hpp"
#include "feature_labels.hpp"
#include "last_pointer.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/ask_window.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/shell/command_matching.hpp"
#include "spark3d/ui/tablet/text_input_pause.hpp"
#include "spark3d/ui/tablet/touch_sizes.hpp"
#include "tablet_bridge_parts.hpp"

#include <QApplication>
#include <QPainter>
#include <QRegion>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::tablet {

using namespace detail;

namespace {

const std::map<QString, shell::SheetAction>& SheetActions() {
    static const std::map<QString, shell::SheetAction> actions{{QStringLiteral("tablet.drawing"), shell::SheetAction::Open},
                                                               {QStringLiteral("tablet.drawing_done"), shell::SheetAction::Close},
                                                               {QStringLiteral("tablet.drawing_select"), shell::SheetAction::Select},
                                                               {QStringLiteral("tablet.drawing_edit"), shell::SheetAction::Edit},
                                                               {QStringLiteral("tablet.drawing_delete"), shell::SheetAction::Delete}};
    return actions;
}

/// Leaves out what only helps with a keyboard.
QString ForTouch(QString message) {
    static const QRegularExpression kChoice(QStringLiteral(",? or (press Esc|type )[^.]*(?=\\.)"));
    static const QRegularExpression kSentence(QStringLiteral("[^.]*\\bEsc\\b[^.]*\\.?"));
    const QString whole = message;
    message = message.remove(kChoice).remove(kSentence).replace(QStringLiteral("from the Content Center"), QStringLiteral("with Standard part")).trimmed();
    return message.isEmpty() ? whole : message;
}

} // namespace

TabletBridge::TabletBridge(document::ICommandSession& session, QObject* parent)
    : QObject(parent),
      session_(session),
      edit_(session),
      previewTimer_(new QTimer(this)),
      helpTimer_(new QTimer(this)),
      picturesTimer_(new QTimer(this)) {
    // A drag asks for more values than the model can be rebuilt for, so only the last one counts.
    previewTimer_->setSingleShot(true);
    connect(previewTimer_, &QTimer::timeout, this, &TabletBridge::ShowPendingValue);
    // The pictures of the materials come one by one, and each time all of them are loaded again.
    constexpr int kPicturesMs = 400;
    picturesTimer_->setSingleShot(true);
    picturesTimer_->setInterval(kPicturesMs);
    connect(picturesTimer_, &QTimer::timeout, this, [this]() {
        ++renderPictures_;
        emit RenderPicturesUpdated();
    });
    constexpr int kHelpGraceMs = 450;
    helpTimer_->setSingleShot(true);
    helpTimer_->setInterval(kHelpGraceMs);
    connect(helpTimer_, &QTimer::timeout, this, &TabletBridge::hideHelp);
    FingerWasLast(); // Watches from now on
}

void TabletBridge::SetHost(shell::WorkspaceHost* host) {
    host_ = host;
    emit HostUpdated();
    UpdateSketch();
    UpdateSheet();
    UpdateRender(shell::RenderChange::State);
}

void TabletBridge::SetViewport(viewport::ViewportWidget* viewport) {
    viewport_ = viewport;
    if (viewport_) {
        if (viewport_->HasFramedCamera()) {
            UpdateCamera(viewport_->CaptureCameraState());
        }
        AdoptSelection();
    }
}

void TabletBridge::SetQuickViewport(QuickVtkViewport* viewport) {
    quick_ = viewport;
}

void TabletBridge::SetViewOnly(bool viewOnly) {
    viewOnly_ = viewOnly;
}

void TabletBridge::StartOver() {
    pendingValue_.reset();
    edit_.Cancel();
    measuring_ = false;
    lastTap_.reset();
    hidden_.clear();
    ClearSelection();
    setSpread(0.0);
    section_.reset();
    ApplySection();
    ApplyHidden();
}

void TabletBridge::SetShown(bool shown) {
    if (!shown) {
        CommitEdit();
        measuring_ = false;
    }
    if (section_ || (viewport_ && viewport_->Section())) {
        section_.reset(); // Each interface has its own.
        ApplySection();
        if (viewport_) {
            viewport_->SetSection(std::nullopt);
        }
    }
    shown_ = shown;
    if (host_) {
        host_->UseByTouch(shown);
    }
    if (viewport_) {
        viewport_->SetStyle(shown ? viewport::SceneStyle::Paper : viewport::SceneStyle::Backdrop);
        viewport_->SetPickRadius(shown ? PickRadius() : kMouseRadius);
    }
    ApplyHidden();
    if (shown && viewport_) {
        AdoptSelection();
    }
}

// --- State ---

void TabletBridge::UpdateTitle(const QString& title) {
    title_ = title;
    emit TitleUpdated();
}

void TabletBridge::ShowToast(const QString& original) {
    const QString message = ForTouch(original);
    if (message.isEmpty()) {
        return;
    }
    toast_ = message;
    emit ToastUpdated();
    emit toastShown();
    emit StatusMessage(message);
}

void TabletBridge::UpdateDocument() {
    for (auto it = hidden_.begin(); it != hidden_.end();) {
        it = session_.GetBodyShape(*it) ? std::next(it) : hidden_.erase(it);
    }
    if ((!sketchId_.empty() && !session_.GetFeature(sketchId_)) || (!datumId_.empty() && !session_.GetFeature(datumId_))) {
        ClearSelection();
    }
    if (edit_.Active() && !edit_.HasResult() && !pendingValue_) {
        StartEdit(edit_.Kind()); // The arrow's place may have moved.
    }
    if (measuring_) {
        UpdateMeasurement();
    }
    emit SelectionUpdated(); // What is selected may have another size now.
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_ && host_ && quickAppearance_ != host_->Appearance()) {
        quickAppearance_ = host_->Appearance();
        quick_->ApplyAppearancePreset(quickAppearance_);
    }
#endif
    emit DocumentUpdated();
}

void TabletBridge::UpdateCamera(const viewport::CameraState& camera) {
    camera_ = camera;
    emit CameraUpdated();
    emit HandleUpdated();
}

void TabletBridge::UpdateSketch() {
    if (SketchOpen()) {
        ClearSelection();
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_ && host_) {
        quick_->SetOpenSketch(host_->SketchState().id);
    }
#endif
    emit SketchUpdated();
    emit PageRedrawn();
    emit DocumentUpdated(); // Undo and Redo now belong to the sketch, or to the model again.
}

void TabletBridge::UpdatePanel() {
    emit SelectionUpdated();
    emit EditUpdated();
    emit HandleUpdated();
}

void TabletBridge::UpdateSheet() {
    if (SheetOpen() && (!items_.empty() || !sketchId_.empty())) {
        ClearSelection();
    }
    emit SheetUpdated();
    emit SketchUpdated(); // It may be covered now, or show again.
    emit PageRedrawn();
    emit DocumentUpdated();
}

bool TabletBridge::PanelOpen() const {
    return hostBusy_ || (host_ && host_->WantsPicks());
}

QVariantList TabletBridge::Actions() const {
    if (measuring_ || PanelOpen()) {
        return {};
    }
    return ContextActions({session_, items_, sketchId_, datumId_, edit_.Kind(), viewOnly_, host_ != nullptr});
}

bool TabletBridge::CanUndo() const {
    return RenderOpen() ? host_->RenderState().canUndo : SheetOpen() ? host_->SheetState().canUndo : SketchOpen() || edit_.HasResult() || session_.CanUndo();
}

bool TabletBridge::CanRedo() const {
    return RenderOpen() ? host_->RenderState().canRedo : SheetOpen() ? host_->SheetState().canRedo : SketchOpen() || (!edit_.HasResult() && session_.CanRedo());
}

QString TabletBridge::DisplayModeName() const {
    for (const auto& [name, mode] : kDisplayModes) {
        if (mode == displayMode_) {
            return QLatin1String(name);
        }
    }
    return {};
}

bool TabletBridge::SketchOpen() const {
    return host_ && host_->SketchState().open && !SheetOpen() && !RenderOpen();
}

bool TabletBridge::SheetOpen() const {
    return host_ && host_->SheetState().open;
}

QVariantMap TabletBridge::Sheet() const {
    const auto state = host_ ? host_->SheetState() : shell::HostSheetState{};
    QStringList sheets;
    for (const auto& name : state.sheets) {
        sheets << QString::fromStdString(name);
    }
    return {{QStringLiteral("open"), state.open},
            {QStringLiteral("tool"), QString::fromStdString(state.tool)},
            {QStringLiteral("hasSelection"), state.hasSelection},
            {QStringLiteral("canUndo"), state.canUndo},
            {QStringLiteral("canRedo"), state.canRedo},
            {QStringLiteral("sheets"), sheets},
            {QStringLiteral("current"), state.current}};
}

QVariantMap TabletBridge::Sketch() const {
    const auto state = host_ ? host_->SketchState() : shell::HostSketchState{};
    return {{QStringLiteral("open"), SketchOpen()},
            {QStringLiteral("tool"), QString::fromStdString(state.tool)},
            {QStringLiteral("construction"), state.construction},
            {QStringLiteral("hasSelection"), state.hasSelection},
            {QStringLiteral("status"), QString::fromStdString(state.constraintStatus)}};
}

void TabletBridge::PaintPage(QPainter& painter, int width, int height) {
    if (host_ && shown_) {
        painter.setClipRegion(QRegion(0, 0, width, height) - covered_);
        host_->PaintPage(painter, width, height);
    }
}

void TabletBridge::SetCovered(const QRect& place) {
    if (covered_ != place) {
        covered_ = place;
        emit PageRedrawn();
    }
}

// --- Selection ---

void TabletBridge::Select(std::vector<viewport::SelectionInfo> items) {
    items_ = std::move(items);
    sketchId_.clear();
    datumId_.clear();
    if (viewport_) {
        const bool before = std::exchange(syncing_, true);
        viewport_->SetSelectedItems(items_); // Tells the desktop as well
        syncing_ = before;
    }
    UpdateMeasurement();
    StartDefaultEdit();
    emit SelectionUpdated();
}

// --- Gestures ---

void TabletBridge::setViewSize(double width, double height) {
    viewSize_ = {width, height};
    emit HandleUpdated();
}

double TabletBridge::PickRadius() const { return finePointer_ ? kPenRadius : kFingerRadius; }

// --- Commands ---

void TabletBridge::Changed(const document::CommandResult& result, const QString& success) {
    ShowToast(result.ok ? success : QString::fromStdString(result.error));
    if (result.ok) {
        emit DocumentMutated();
        UpdateDocument();
    }
}

void TabletBridge::RunOnHost(const std::string& command) {
    if (!host_) {
        ShowToast(tr("This command is not available."));
        return;
    }
    WithHost([this, command](shell::WorkspaceHost& host) {
        if (!host.RunCommand(command)) {
            ShowToast(tr("This command is not available now."));
        }
    });
}

void TabletBridge::WithHost(const std::function<void(shell::WorkspaceHost&)>& action) {
    if (!host_) {
        ShowToast(tr("This command is not available."));
        return;
    }
    if (measuring_) {
        toggleMeasure();
    }
    // The command may open a dialog, which must not run inside the tap that asked for it.
    RunWithoutKeyboard(this, [this, action]() {
        if (!host_) {
            return;
        }
        const bool before = std::exchange(hostBusy_, true);
        emit SelectionUpdated();
        emit EditUpdated();
        action(*host_); // Comes back when its panel is closed
        hostBusy_ = before;
        const auto features = session_.ListFeatures();
        if (!sketchId_.empty() && std::any_of(features.begin(), features.end(), [this](const auto& f) {
                return f.referenceFeatureId == sketchId_ || std::ranges::find(f.referenceFeatureIds, sketchId_) != f.referenceFeatureIds.end();
            })) {
            ClearSelection(); // It is used up, and the next command would open it again.
        }
        if (PanelOpen()) {
            return;
        }
        if (viewport_ && viewport_->SelectedItems() != items_) {
            AdoptSelection();
        } else {
            if (!edit_.Active()) {
                StartDefaultEdit();
            }
            emit SelectionUpdated();
            emit EditUpdated();
        }
    });
}

void TabletBridge::run(const QString& command) {
    if (command == QLatin1String("help.manual")) {
        openManual();
        return;
    }
    if (command == QLatin1String("help.about")) {
        help::OpenAbout();
        return;
    }
    if (const EditKind edit = EditOf(command); edit != EditKind::None) {
        CommitEdit();
        StartEdit(edit);
        return;
    }
    const std::string sketch = sketchId_;
    const std::string datum = datumId_;
    CommitEdit();
    if (command.startsWith(QLatin1String("add:"))) {
        AddPrimitive(command.mid(4));
    } else if (command.startsWith(QLatin1String("sketch:"))) {
        if (host_) {
            ClearSelection();
            host_->StartSketch(command.mid(7).toInt());
        }
    } else if (command == QLatin1String("tablet.delete_face")) {
        DeleteFace();
    } else if (command == QLatin1String("tablet.look_at")) {
        LookAtFace();
    } else if (command == QLatin1String("tablet.union")) {
        Combine(kernel::BooleanOp::Fuse, tr("Joined the bodies."));
    } else if (command == QLatin1String("tablet.subtract")) {
        Combine(kernel::BooleanOp::Cut, tr("Cut the other bodies out of the first one."));
    } else if (command == QLatin1String("tablet.intersect")) {
        Combine(kernel::BooleanOp::Common, tr("Kept what the bodies have in common."));
    } else if (command == QLatin1String("measureButton")) {
        toggleMeasure();
    } else if (command == QLatin1String("sectionButton")) {
        toggleSection();
    } else if (command == QLatin1String("tablet.isolate") || command == QLatin1String("tablet.hide")) {
        const auto ids = SelectedIds();
        const std::set<std::string> bodies(ids.begin(), ids.end());
        if (command == QLatin1String("tablet.hide")) {
            hidden_.insert(bodies.begin(), bodies.end());
            ClearSelection();
        } else {
            hidden_.clear();
            for (const auto& body : session_.ListBodies()) {
                if (!bodies.contains(body.id)) {
                    hidden_.insert(body.id);
                }
            }
        }
        ApplyHidden();
        if (command == QLatin1String("tablet.isolate")) {
            fitAll();
        }
    } else if (command == QLatin1String("tablet.edit_sketch")) {
        if (host_) {
            ClearSelection();
            host_->EditSketch(sketch);
        }
    } else if (command == QLatin1String("tablet.edit_datum")) {
        editStep(QString::fromStdString(datum));
    } else if (const auto action = SheetActions().find(command); action != SheetActions().end()) {
        WithHost([this, wanted = action->second](shell::WorkspaceHost& host) {
            if (wanted == shell::SheetAction::Open) {
                ClearSelection();
            }
            host.OnSheet(wanted);
        });
    } else if (command == QLatin1String("tablet.render") || command == QLatin1String("tablet.render_done")) {
        WithHost([show = command == QLatin1String("tablet.render")](shell::WorkspaceHost& host) { host.ShowRenderPage(show); });
    } else {
        RunOnHost(command.toStdString());
    }
}

void TabletBridge::showHelp(const QString& id, const QRectF& icon, bool held) {
    const auto* topic = help::Manual::Instance().Find(id);
    if (!topic || topic->summary.isEmpty() || (!held && FingerWasLast())) {
        return;
    }
    helpTimer_->stop();
    helpHovers_ = 1;
    help_ = {{QStringLiteral("id"), topic->ids.first()},
             {QStringLiteral("title"), topic->title},
             {QStringLiteral("text"), help::ToHtml(topic->summary)},
             {QStringLiteral("held"), held},
             {QStringLiteral("x"), icon.x()},
             {QStringLiteral("y"), icon.y()},
             {QStringLiteral("width"), icon.width()},
             {QStringLiteral("height"), icon.height()}};
    emit HelpUpdated();
}

void TabletBridge::hoverHelp(const QString& id, bool over) {
    const auto* topic = help::Manual::Instance().Find(id);
    if (!topic || help_.value(QStringLiteral("held")).toBool() ||
        help_.value(QStringLiteral("id")).toString() != topic->ids.first()) {
        return;
    }
    helpHovers_ += over ? 1 : -1; // The mouse may enter the next part before it leaves the last one.
    if (helpHovers_ > 0) {
        helpTimer_->stop();
    } else {
        helpTimer_->start();
    }
}

void TabletBridge::hideHelp() {
    helpTimer_->stop();
    if (!help_.isEmpty()) {
        help_.clear();
        emit HelpUpdated();
    }
}

void TabletBridge::openManual() {
    const QString topic = help_.value(QStringLiteral("id")).toString();
    hideHelp();
    help::OpenManual(topic);
}

void TabletBridge::askManual() {
    const QString topic = help_.value(QStringLiteral("id")).toString();
    hideHelp();
    help::AskManual(topic, QApplication::activeWindow());
}

bool TabletBridge::CanAsk() {
    return help::QuestionListener::Current() != nullptr;
}

QString TabletBridge::IconFor(const document::FeatureNode& feature) {
    return QLatin1String(IconOf(feature));
}

QVariantList TabletBridge::menu(const QString& name) const {
    return MenuGroups(name, host_ ? host_->Commands() : std::vector<shell::HostCommand>{});
}

QVariantList TabletBridge::search(const QString& text) const {
    const auto entries = AllMenuEntries(host_ ? host_->Commands() : std::vector<shell::HostCommand>{});
    if (text.trimmed().isEmpty()) {
        return entries;
    }
    std::vector<shell::SearchableCommand> commands;
    for (const auto& entry : entries) {
        const auto command = entry.toMap();
        commands.push_back({command.value(QStringLiteral("label")).toString().toStdString(),
                            command.value(QStringLiteral("group")).toString().toStdString(), {}, {}});
    }
    QVariantList out;
    for (const auto index : shell::FindCommands(text.toStdString(), commands, commands.size())) {
        out << entries[static_cast<qsizetype>(index)];
    }
    return out;
}

void TabletBridge::Travel(bool redo) {
    if (viewOnly_) {
        return;
    }
    if (PageOpen()) {
        host_->RunCommand(redo ? "edit.redo" : "edit.undo");
        emit PageRedrawn();
        return;
    }
    ShowPendingValue();
    if (edit_.HasResult()) {
        if (!redo) {
            cancelEdit();
        }
        return;
    }
    Changed(redo ? session_.Redo() : session_.Undo(), redo ? tr("Redo") : tr("Undo"));
}

void TabletBridge::undo() {
    Travel(false);
}

void TabletBridge::redo() {
    Travel(true);
}

void TabletBridge::finishSketch() {
    if (!SketchOpen() || !host_->RunCommand("sketch.finish") || SketchOpen()) {
        return;
    }
    // Go on with the new sketch: its arrow makes a solid from it.
    const std::string id = host_->LastSketchId();
    const auto features = session_.ListFeatures();
    const bool used = std::any_of(features.begin(), features.end(),
                                  [&](const auto& f) { return f.referenceFeatureId == id; });
    if (!used && session_.GetFeature(id)) {
        SelectSketch(id);
    }
}

void TabletBridge::showSheet(int index) {
    if (SheetOpen()) {
        host_->ShowSheet(index);
    }
}

} // namespace spark3d::ui::tablet
