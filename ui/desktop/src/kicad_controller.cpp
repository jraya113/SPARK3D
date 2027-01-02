#include "kicad_controller.hpp"

#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "kicad_library_panel.hpp"
#include "parameter_dialog.hpp"

#include "spark3d/document/linked_file.hpp"
#include "spark3d/electronics/board_update.hpp"
#include "spark3d/electronics/kicad.hpp"
#include "spark3d/electronics/kicad_libraries.hpp"
#include "spark3d/electronics/kicad_project.hpp"
#include "spark3d/ui/desktop/app_image.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QFileInfo>
#include <QLabel>
#include <QProcess>
#include <QProcessEnvironment>

#include <utility>

namespace spark3d::ui::desktop {

namespace {

using electronics::KicadWindow;

constexpr int kSettleMs = 400;
constexpr int kNoticeMs = 12000;
constexpr int kMargin = 12;
constexpr double kSmallestBoard = 1.0; // mm
constexpr double kLargestBoard = 1000.0;

QString PathText(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.generic_u16string());
}

QStringList Words(const std::vector<std::string>& command) {
    QStringList words;
    for (const auto& word : command) {
        words << QString::fromStdString(word);
    }
    return words;
}

/// KiCad on Linux is an AppImage too, and must not take the one of SPARK3D for its own. It finds the 3D models of the
/// libraries from SPARK3D by variables.
QProcessEnvironment EnvironmentOfKicad() {
    auto environment = QProcessEnvironment::systemEnvironment();
    if (!OwnAppImage().isEmpty()) {
        for (const auto* name : {"APPDIR", "APPIMAGE", "ARGV0", "OWD"}) {
            environment.remove(QString::fromLatin1(name));
        }
    }
    for (const auto& [name, value] : electronics::KicadLibraryVariables()) {
        environment.insert(QString::fromStdString(name), QString::fromStdString(value));
    }
    return environment;
}

bool StartAlone(const QStringList& command, const QString& folder) {
    QProcess process;
    process.setProgram(command.front());
    process.setArguments(command.mid(1));
    process.setWorkingDirectory(folder);
    process.setProcessEnvironment(EnvironmentOfKicad());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    return process.startDetached();
}

/// A project gets a folder of its own, because KiCad writes many files beside it.
QString ProjectPlace(const QString& chosen) {
    const QFileInfo file(chosen);
    const QString name = file.fileName().endsWith(QStringLiteral(".kicad_pro"), Qt::CaseInsensitive) ? file.completeBaseName() : file.fileName();
    const QDir folder = file.dir();
    const QString inside = name + QStringLiteral(".kicad_pro");
    return folder.dirName() == name ? folder.filePath(inside) : folder.filePath(name + QLatin1Char('/') + inside);
}

} // namespace

KicadController::KicadController(DesktopWorkspace& workspace)
    : QObject(&workspace), workspace_(workspace), start_(StartAlone) {
    setObjectName(QStringLiteral("kicadController"));
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, &KicadController::LookAtBoard);
    noticeEnd_.setSingleShot(true);
    noticeEnd_.setInterval(kNoticeMs);
    connect(&noticeEnd_, &QTimer::timeout, this, [this]() { delete notice_; });
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, &settle_, qOverload<>(&QTimer::start));
    connect(&watcher_, &QFileSystemWatcher::fileChanged, &settle_, qOverload<>(&QTimer::start));
}

KicadController* KicadController::Of(const DesktopWorkspace& workspace) {
    return workspace.findChild<KicadController*>(QStringLiteral("kicadController"), Qt::FindDirectChildrenOnly);
}

RibbonGroup KicadController::Panel() {
    auto* create = MakeLargeButton(&workspace_, {QStringLiteral("newCircuitButton"), tr("New\nCircuit"), QStringLiteral("circuit-new"), [this]() { NewCircuit(); },
                                                 tr("Starts a schematic and a circuit board in KiCad")});
    auto* edit = MakeLargeButton(&workspace_, {QStringLiteral("editCircuitButton"), tr("Edit\nCircuit"), QStringLiteral("circuit-edit"), [this]() { EditCircuit(); },
                                               tr("Opens the schematic and the board of this device in KiCad")});
    const auto open = [this](KicadWindow window) { return [this, window]() { Open(window); }; };
    auto* tools = new DropButton(&workspace_, tr("KiCad\nTools"),
                                 {{QStringLiteral("kicadButton"), tr("KiCad"), QStringLiteral("kicad-project"), open(KicadWindow::Project),
                                   tr("Opens KiCad's own start window, with the editor for symbols, the add-ons and all other tools")},
                                  {QStringLiteral("footprintEditorButton"), tr("Footprint Editor"), QStringLiteral("kicad-footprint"),
                                   open(KicadWindow::FootprintEditor), tr("Draws the pads that a component is soldered to")},
                                  {QStringLiteral("kicadLibrariesButton"), tr("KiCad Libraries"), QStringLiteral("kicad-libraries"),
                                   [this]() { ChooseLibraries(); }, tr("Brings your own symbols and footprints into KiCad, from a folder that several computers can share")},
                                  {QStringLiteral("gerberViewerButton"), tr("Gerber Viewer"), QStringLiteral("kicad-gerber"), open(KicadWindow::GerberViewer),
                                   tr("Shows the files that a board is manufactured from")},
                                  {QStringLiteral("imageConverterButton"), tr("Image Converter"), QStringLiteral("kicad-image"),
                                   open(KicadWindow::ImageConverter), tr("Makes a symbol or a footprint of a picture, such as a logo")},
                                  {QStringLiteral("circuitCalculatorButton"), tr("Circuit Calculator"), QStringLiteral("kicad-calculator"),
                                   open(KicadWindow::Calculator), tr("Calculates resistors, track widths and other values for circuits")},
                                  {QStringLiteral("circuitSheetButton"), tr("Drawing Sheet Editor"), QStringLiteral("kicad-sheet"),
                                   open(KicadWindow::SheetEditor), tr("Changes the frame and title block around a schematic or a board")}});
    return {tr("KiCad"), {create, edit, tools}};
}

QString KicadController::BoardFilter() const {
    return tr("KiCad Boards (*.kicad_pcb)");
}

void KicadController::NewCircuit() {
    ParameterDialog panel(tr("New Circuit"), &workspace_);
    const auto* length = panel.AddLength(QStringLiteral("boardLength"), tr("Board length:"), 60.0, kSmallestBoard, kLargestBoard);
    const auto* width = panel.AddLength(QStringLiteral("boardWidth"), tr("Board width:"), 40.0, kSmallestBoard, kLargestBoard);
    panel.AddNote(QStringLiteral("circuitNote"))->setText(tr("Next you choose where to save the circuit. Then KiCad opens with it. The outline can be changed there at any time."));
    if (!panel.Run()) {
        return;
    }
    const QString chosen = files::SaveFileName(&workspace_, tr("Save the New Circuit"), tr("Circuit") + QStringLiteral(".kicad_pro"), tr("KiCad Projects (*.kicad_pro)"));
    if (chosen.isEmpty()) {
        return;
    }
    const QString project = ProjectPlace(chosen);
    if (const auto made = electronics::MakeKicadProject(ToPath(project), {length->value(), width->value()}); !made) {
        workspace_.Refuse(QString::fromStdString(made.error) + QLatin1Char('.'));
        return;
    }
    OpenFile(project);
}

QString KicadController::BoardOnShow() const {
    if (!workspace_.device_) {
        return {};
    }
    const auto source = electronics::ParseBoardRecord(workspace_.boardRecord_).source;
    if (source.file.empty() || workspace_.documentPath_.isEmpty()) {
        return QString::fromStdString(source.file);
    }
    return QString::fromStdString(document::LinkedFile(ToPath(workspace_.documentPath_), source.file));
}

void KicadController::EditCircuit() {
    if (const QString board = BoardOnShow(); !board.isEmpty() && QFileInfo::exists(board)) {
        OpenFile(board);
        return;
    }
    const QString file = files::OpenFileName(&workspace_, tr("Edit Circuit"), board_, tr("KiCad Files (*.kicad_pro *.kicad_sch *.kicad_pcb)"));
    if (!file.isEmpty()) {
        OpenFile(file);
    }
}

void KicadController::OpenFile(const QString& file) {
    const QFileInfo info(file);
    QString board = info.dir().filePath(info.completeBaseName() + QStringLiteral(".kicad_pcb"));
    if (const auto project = electronics::KicadProjectOf(ToPath(file)); !project.empty()) {
        Open(KicadWindow::Project, PathText(project));
    } else {
        Open(info.suffix() == QStringLiteral("kicad_sch") ? KicadWindow::Schematic : KicadWindow::Board, file);
    }
    Follow(board);
}

std::filesystem::path KicadController::Program() {
    auto cli = electronics::FindKicadCli();
    if (cli.empty()) {
#ifdef Q_OS_ANDROID
        workspace_.Refuse(tr("KiCad runs on computers with Windows or Linux, not on this device."));
#else
        workspace_.Refuse(tr("KiCad is missing. Install Spark Designer again, or get KiCad from www.kicad.org."));
#endif
    }
    return cli;
}

void KicadController::ChooseLibraries() {
    const auto cli = Program();
    if (cli.empty()) {
        return;
    }
    if (const QString result = RunKicadLibraryPanel(&workspace_, cli); !result.isEmpty()) {
        Tell(result);
    }
}

void KicadController::Open(KicadWindow window, const QString& file) {
    const auto cli = Program();
    if (cli.empty()) {
        return;
    }
    const QString problem = ListKicadLibraries(cli);
    const QString folder = file.isEmpty() ? QString() : QFileInfo(file).absolutePath();
    const auto command = Words(electronics::KicadWindowCommand(cli, window, file.isEmpty() ? std::filesystem::path() : ToPath(file)));
    emit workspace_.StatusMessage(tr("KiCad is starting…"));
    if (!problem.isEmpty()) {
        Tell(problem);
    } else if (window == KicadWindow::FootprintEditor) {
        Tell(tr("KiCad is starting. Click Footprint Editor there."));
    }
    const auto check = Words(electronics::KicadCheckCommand(cli));
    if (check.isEmpty()) {
        Start(command, folder);
        return;
    }
    auto* test = new QProcess(this);
    test->setProcessEnvironment(EnvironmentOfKicad());
    connect(test, &QProcess::finished, this, [this, test, command, folder](int code, QProcess::ExitStatus status) {
        test->deleteLater();
        if (status == QProcess::NormalExit && code == 0) {
            Start(command, folder);
        } else {
            workspace_.Refuse(tr("KiCad cannot start on this computer. Install the package fuse3 with your Linux system's package manager, then try again."));
        }
    });
    connect(test, &QProcess::errorOccurred, this, [this, test](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            test->deleteLater();
            workspace_.Refuse(tr("KiCad could not be started. Install Spark Designer again."));
        }
    });
    test->start(check.front(), check.mid(1));
}

void KicadController::Start(const QStringList& command, const QString& folder) {
    if (!start_(command, folder)) {
        workspace_.Refuse(tr("KiCad could not be started. Install Spark Designer again."));
    }
}

void KicadController::Follow(const QString& board) {
    if (const auto watched = watcher_.files() + watcher_.directories(); !watched.isEmpty()) {
        watcher_.removePaths(watched);
    }
    board_ = board;
    saved_ = QFileInfo(board).lastModified();
    // KiCad puts a new file in place of the old one, which only the folder notices.
    watcher_.addPath(QFileInfo(board).absolutePath());
    if (QFileInfo::exists(board)) {
        watcher_.addPath(board);
    }
}

void KicadController::LookAtBoard() {
    const QFileInfo info(board_);
    if (!info.exists()) {
        return;
    }
    if (!watcher_.files().contains(board_)) {
        watcher_.addPath(board_);
    }
    if (info.lastModified() == saved_) {
        return;
    }
    saved_ = info.lastModified();
    const bool isOnShow = QFileInfo(BoardOnShow()) == info;
    Tell((isOnShow ? tr("%1 was saved in KiCad. Update Board brings in the changes.")
                   : tr("%1 was saved in KiCad. Open Board makes a 3D device from it."))
             .arg(info.fileName()));
}

void KicadController::Tell(const QString& message) {
    auto* view = workspace_.viewportHost_;
    if (!notice_) {
        notice_ = new QLabel(view);
        notice_->setObjectName(QStringLiteral("boardNotice"));
    }
    notice_->setText(message);
    notice_->adjustSize();
    notice_->move((view->width() - notice_->width()) / 2, view->height() - notice_->height() - kMargin);
    notice_->show();
    notice_->raise();
    noticeEnd_.start();
    emit workspace_.StatusMessage(message);
}

} // namespace spark3d::ui::desktop
