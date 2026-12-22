#include "spark3d/ui/shell/spark_shell_window.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolBar>

namespace spark3d::ui::shell {

SparkShellWindow::SparkShellWindow(QWidget* parent)
    : QMainWindow(parent) {
    resize(1360, 840);

    // Single shared viewport instance reused across Desktop <-> Tablet modes.
    viewport_ = new viewport::ViewportWidget(this);

    desktop_ = new desktop::DesktopWorkspace(session_, this);
    tablet_ = new tablet::TabletWorkspace(session_, this);

    stack_ = new QStackedWidget(this);
    stack_->addWidget(desktop_);
    stack_->addWidget(tablet_);
    setCentralWidget(stack_);

    BuildTopBar();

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
                } else {
                    statusBar()->showMessage(msg, 5000);
                }
            });
    tablet_->Bridge()->SetHost(desktop_);
    connect(desktop_, &desktop::DesktopWorkspace::SketchStateChanged,
            tablet_->Bridge(), &tablet::TabletBridge::UpdateSketch);
    connect(tablet_, &tablet::TabletWorkspace::StatusMessage,
            this, [this](const QString& msg) { statusBar()->showMessage(msg, 5000); });

    const auto showTitle = [this](const QString& title) {
        titleLabel_->setText(tr("SPARK3D Professional  —  %1").arg(title));
        setWindowTitle(tr("%1 — SPARK3D").arg(title));
        tablet_->Bridge()->UpdateTitle(title);
    };
    connect(desktop_, &desktop::DesktopWorkspace::DocumentTitleChanged, this, showTitle);
    showTitle(tr("Part1"));

    auto* toggle = new QShortcut(
        QKeySequence(QString::fromStdString(CommandRegistry::Instance().FindById("ui.toggle_mode")->shortcut)), this);
    connect(toggle, &QShortcut::activated, this, &SparkShellWindow::ToggleMode);

    SeedTestSolid();
    // Also needed for a start in tablet mode, whose commands act on the desktop's selection.
    SetMode(UiMode::Desktop);
#if defined(__ANDROID__) || defined(SPARK3D_DEFAULT_TABLET_MODE)
    SetMode(UiMode::Tablet);
#endif
    SyncAllViews();
    viewport_->SetStandardView(viewport::StandardView::Isometric);
    statusBar()->showMessage(
        tr("Ready — click any face or edge on the test solid, or toggle Desktop/Tablet Mode."));
}

void SparkShellWindow::BuildTopBar() {
    auto* topBar = new QToolBar(tr("SPARK3D Mode Bar"), this);
    topBar_ = topBar;
    topBar->setMovable(false);
    topBar->setFloatable(false);
    topBar->setStyleSheet(QStringLiteral(R"(
        QToolBar {
            background: #eef1f5;
            border-bottom: 1px solid #cbd5e1;
            padding: 3px 10px;
            spacing: 10px;
        }
        QLabel#AppBadge {
            background: #ea580c;
            color: #ffffff;
            font-weight: 800;
            font-size: 13px;
            border-radius: 3px;
            padding: 2px 7px;
        }
        QLabel#AppTitle {
            color: #1e293b;
            font-weight: 600;
            font-size: 12px;
        }
        QPushButton#ModeSwitch {
            background: #ffffff;
            color: #1e293b;
            border: 1px solid #94a3b8;
            border-radius: 4px;
            padding: 4px 12px;
            font-weight: 600;
            font-size: 11px;
        }
        QPushButton#ModeSwitch:hover {
            background: #dbeafe;
            border-color: #2563eb;
        }
    )"));

    auto* badge = new QLabel(QStringLiteral("S"), topBar);
    badge->setObjectName(QStringLiteral("AppBadge"));
    topBar->addWidget(badge);

    titleLabel_ = new QLabel(topBar);
    titleLabel_->setObjectName(QStringLiteral("AppTitle"));
    topBar->addWidget(titleLabel_);

    auto* spacer = new QWidget(topBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    topBar->addWidget(spacer);

    modeSwitchBtn_ = new QPushButton(tr("Switch to Tablet Mode"), topBar);
    modeSwitchBtn_->setObjectName(QStringLiteral("ModeSwitch"));
    connect(modeSwitchBtn_, &QPushButton::clicked, this, &SparkShellWindow::ToggleMode);
    topBar->addWidget(modeSwitchBtn_);

    addToolBar(Qt::TopToolBarArea, topBar);
}

void SparkShellWindow::SeedTestSolid() {
    document::FeatureNode baseBlock;
    baseBlock.id = "seed_block";
    baseBlock.name = "Test Solid Block";
    baseBlock.type = document::FeatureType::Box;
    baseBlock.outputBodyId = "body_1";
    baseBlock.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
    session_.AddFeature(baseBlock);
    desktop_->MarkSaved(); // Nothing is lost when the user leaves the sample block behind.
}

void SparkShellWindow::closeEvent(QCloseEvent* event) {
    if (!desktop_->ConfirmDiscard()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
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
    // The tablet interface fills the window and has its own way back.
    topBar_->setVisible(mode_ == UiMode::Desktop);
    statusBar()->setVisible(mode_ == UiMode::Desktop);
    // The stack is as wide as its widest page, and the ribbon is wider than many tablets.
    const auto wanted = mode_ == UiMode::Desktop ? QSizePolicy::Preferred : QSizePolicy::Ignored;
    desktop_->setSizePolicy(wanted, wanted);
    if (mode_ == UiMode::Desktop) {
        tablet_->ReleaseViewport();
        desktop_->AttachViewport(viewport_);
        stack_->setCurrentWidget(desktop_);
        modeSwitchBtn_->setText(tr("Desktop Mode  →  Switch to Tablet Mode"));
        statusBar()->showMessage(tr("Desktop Mode (Inventor-style) — camera & document preserved."));
    } else {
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
