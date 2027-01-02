#include "spark3d/ui/shell/spark_shell_window.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"
#ifdef SPARK3D_HAS_UPDATES
#include "spark3d/ui/desktop/update_controller.hpp"
#endif
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/space_solver.hpp"
#endif

#include <QCloseEvent>
#include <QKeySequence>
#include <QShortcut>
#include <QStackedWidget>
#include <QThread>
#include <QUrl>

namespace spark3d::ui::shell {

SparkShellWindow::SparkShellWindow(QWidget* parent)
    : QMainWindow(parent) {
    resize(1360, 840);

#ifdef SPARK3D_HAS_SKETCH
    session_.SetSketchSolver(sketch::SolveConstraints, [](document::SpaceSketch& space) { return sketch::SolveSpaceConstraints(space); });
#endif

    // Single shared viewport instance reused across Desktop <-> Tablet modes.
    viewport_ = new viewport::ViewportWidget(this);

    desktop_ = new desktop::DesktopWorkspace(session_, this);
    tablet_ = new tablet::TabletWorkspace(session_, this);
    session_.SetPartLoader([this](const std::string& file, const std::string& version) { return desktop_->LoadedPart(file, version); });

    stack_ = new QStackedWidget(this);
    stack_->addWidget(desktop_);
    stack_->addWidget(tablet_);
    setCentralWidget(stack_);

    connect(desktop_, &desktop::DesktopWorkspace::DocumentMutated,
            this, &SparkShellWindow::SyncAllViews);
    connect(desktop_, &desktop::DesktopWorkspace::ModeSwitchRequested,
            this, &SparkShellWindow::ToggleMode);
    connect(tablet_, &tablet::TabletWorkspace::DocumentMutated,
            this, &SparkShellWindow::SyncAllViews);
    connect(desktop_, &desktop::DesktopWorkspace::StatusMessage,
            this, [this](const QString& msg) {
                if (mode_ == UiMode::Tablet) {
                    tablet_->Bridge()->ShowToast(msg);
                }
            });
    tablet_->Bridge()->SetHost(desktop_);
    connect(desktop_, &desktop::DesktopWorkspace::SketchStateChanged,
            tablet_->Bridge(), &tablet::TabletBridge::UpdateSketch);
    connect(desktop_, &desktop::DesktopWorkspace::PanelStateChanged, tablet_->Bridge(), &tablet::TabletBridge::UpdatePanel);
    connect(desktop_, &desktop::DesktopWorkspace::SheetStateChanged,
            tablet_->Bridge(), &tablet::TabletBridge::UpdateSheet);
    connect(desktop_, &desktop::DesktopWorkspace::SheetRedrawn,
            tablet_->Bridge(), &tablet::TabletBridge::PageRedrawn);
    connect(desktop_, &desktop::DesktopWorkspace::RenderChanged,
            tablet_->Bridge(), &tablet::TabletBridge::UpdateRender);

    const auto showTitle = [this](const QString& title) {
        setWindowTitle(tr("%1 — Spark Designer").arg(title));
        tablet_->Bridge()->UpdateTitle(title);
    };
    connect(desktop_, &desktop::DesktopWorkspace::DocumentTitleChanged, this, showTitle);
    showTitle(tr("Part1"));

    auto* toggle = new QShortcut(
        QKeySequence(QString::fromStdString(CommandRegistry::Instance().FindById("ui.toggle_mode")->shortcut)), this);
    connect(toggle, &QShortcut::activated, this, &SparkShellWindow::ToggleMode);
    // The desktop has its own shortcut, which knows the description on show.
    auto* manual = new QShortcut(
        QKeySequence(QString::fromStdString(CommandRegistry::Instance().FindById("help.manual")->shortcut)), tablet_);
    manual->setContext(Qt::WidgetWithChildrenShortcut);
    connect(manual, &QShortcut::activated, tablet_->Bridge(), &tablet::TabletBridge::openManual);

    // Also needed for a start in tablet mode, whose commands act on the desktop's selection.
    SetMode(UiMode::Desktop);
#if defined(SPARK3D_DEFAULT_TABLET_MODE)
    SetMode(UiMode::Tablet);
#endif
    SyncAllViews();
    desktop_->GoHome(false);
}

void SparkShellWindow::AddTestSolid() {
    document::FeatureNode block;
    block.name = "Test Solid Block";
    block.type = document::FeatureType::Box;
    block.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
    session_.AddFeature(block);
    SyncAllViews();
    desktop_->GoHome(false);
}

void SparkShellWindow::closeEvent(QCloseEvent* event) {
    if (!desktop_->ConfirmDiscardAll()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

bool SparkShellWindow::GoBack() { return mode_ == UiMode::Tablet && tablet_->GoBack(); }

void SparkShellWindow::OfferRecovery() {
    desktop_->OfferRecovery();
}

void SparkShellWindow::StartUpdates() {
#ifdef SPARK3D_HAS_UPDATES
    if (auto* updates = desktop::UpdateController::Of(*desktop_)) { // Not every program has them.
        updates->Start();
    }
#endif
}

void SparkShellWindow::ShowStartPage() {
    if (mode_ == UiMode::Desktop) {
        desktop_->ShowStartPage();
    }
}

void SparkShellWindow::OpenUrl(const QUrl& url) {
    if (QThread::currentThread() != thread()) { // Android delivers it on its own thread.
        QMetaObject::invokeMethod(this, [this, url]() { OpenUrl(url); }, Qt::QueuedConnection);
        return;
    }
    desktop_->OpenInTab(url.isLocalFile() ? url.toLocalFile() : url.toString(QUrl::FullyEncoded));
}

void SparkShellWindow::SyncAllViews() {
    viewport_->SyncDocument(session_);
    tablet_->SyncDocument();
    desktop_->RefreshFromDocument();
}

void SparkShellWindow::SetMode(UiMode mode) {
    // Capture live camera & selection before reparenting the single ViewportWidget.
    const auto savedCamera = viewport_->CaptureCameraState();
    const auto savedSelection = viewport_->CurrentSelection();

    mode_ = mode;
    // The stack is as wide as its widest page, and the ribbon is wider than many tablets.
    const auto wanted = mode_ == UiMode::Desktop ? QSizePolicy::Preferred : QSizePolicy::Ignored;
    desktop_->setSizePolicy(wanted, wanted);
    desktop_->SetPanelHost(mode_ == UiMode::Desktop ? nullptr : tablet_);
    if (mode_ == UiMode::Desktop) {
        tablet_->ReleaseViewport();
        desktop_->AttachViewport(viewport_);
        stack_->setCurrentWidget(desktop_);
    } else {
        desktop_->ReleaseViewport();
        tablet_->AttachViewport(viewport_);
        stack_->setCurrentWidget(tablet_);
    }

    // Restore exact camera state and selection so zero state is lost across switches.
    viewport_->RestoreCameraState(savedCamera);
    viewport_->SetSelection(savedSelection);
}

void SparkShellWindow::ToggleMode() {
    SetMode(mode_ == UiMode::Desktop ? UiMode::Tablet : UiMode::Desktop);
}

} // namespace spark3d::ui::shell
