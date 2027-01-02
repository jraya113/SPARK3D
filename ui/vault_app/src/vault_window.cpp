#include "vault_window.hpp"

#include "colors.hpp"
#include "file_dialogs.hpp"
#include "pdm_commands.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/help/program.hpp"
#include "theme.hpp"
#include "vault_host.hpp"
#include "whole_value_clicks.hpp"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::vault_app {

using desktop::PdmCommand;
using desktop::Settings;

namespace {

constexpr const char* kPlace = "vaultApp/window";
constexpr int kErrorTime = 12000; // Milliseconds

} // namespace

VaultWindow::VaultWindow(Starter start) : start_(std::move(start)) {
    desktop::WholeValueClicks::Install();
    setObjectName(QStringLiteral("vaultWindow"));
    setWindowTitle(tr("Spark Vault"));
    setContextMenuPolicy(Qt::NoContextMenu);
    auto* center = new QWidget(this);
    auto* column = new QVBoxLayout(center);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    ribbon_ = new QTabWidget(center);
    ribbon_->setObjectName(QStringLiteral("InventorRibbon"));
    ribbon_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    column->addWidget(ribbon_);
    error_ = new QLabel(center);
    error_->setObjectName(QStringLiteral("errorLabel"));
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    page_ = new desktop::PdmPage(HostWithoutDocument([this](const QString& file) { Open(file); }), center);
    column->addWidget(page_, 1);
    column->addWidget(error_); // Below the page, so that no row of the list moves under the mouse
    setCentralWidget(center);
    statusBar()->setSizeGripEnabled(false);
    errorTime_ = new QTimer(this);
    errorTime_->setSingleShot(true);
    errorTime_->setInterval(kErrorTime);
    connect(errorTime_, &QTimer::timeout, error_, &QWidget::hide);

    help::SetProgram(help::Program::SparkVault);
    BuildRibbon();
    connect(page_, &desktop::PdmPage::StateChanged, this, &VaultWindow::UpdateButtons);
    connect(page_, &desktop::PdmPage::Message, statusBar(), [this](const QString& text) { statusBar()->showMessage(text); });
    connect(page_, &desktop::PdmPage::Refused, this, &VaultWindow::ShowError);
    help::HelpPopup::Install(this);
    ApplyColors(*this, desktop::RememberedTheme());
    UpdateButtons();
    if (!restoreGeometry(Settings().value(QLatin1String(kPlace)).toByteArray())) {
        resize(1280, 800);
    }
}

void VaultWindow::BuildRibbon() {
    const auto openIn = [this](Program program) {
        errorTime_->stop();
        error_->hide();
        page_->UseSelected([this, program](const QString& file) { OpenIn(program, file); });
    };
    const std::vector<desktop::RibbonItem> openWith{
        {QStringLiteral("openInSpark3dButton"), tr("Open in Spark Designer"), QStringLiteral("part"), [openIn]() { openIn(Program::Spark3d); },
         tr("Opens the selected file, with its parts, in Spark Designer")},
        {QStringLiteral("openInSparkBuildButton"), tr("Open in Spark Build"), QStringLiteral("building"), [openIn]() { openIn(Program::SparkBuild); },
         tr("Opens the selected file, with its parts, in Spark Build, the program for buildings")},
        {QStringLiteral("openInInstructorButton"), tr("Open in %1").arg(NameOf(Program::Instructor)), QStringLiteral("presentation"), [openIn]() { openIn(Program::Instructor); },
         tr("Opens the selected file, with its parts, in %1, the program for work instructions").arg(NameOf(Program::Instructor))}};
    auto ribbon = desktop::MakePdmRibbon(this, [this](PdmCommand command) {
        errorTime_->stop();
        error_->hide();
        page_->Do(command);
    }, false, openWith);
    ribbon_->addTab(desktop::MakeRibbonTab(ribbon_, ribbon.groups), tr("Spark Vault"));
    buttons_ = std::move(ribbon.buttons);
    for (const auto& item : openWith) {
        buttons_.emplace_back(ribbon_->findChild<QToolButton*>(item.name), PdmCommand::Open);
    }
    ribbon_->addTab(MakeProgramTab(), tr("View"));
}

QWidget* VaultWindow::MakeProgramTab() {
    const auto theme = [this](desktop::ThemeName name) {
        return [this, name]() {
            desktop::RememberTheme(name);
            ApplyColors(*this, name);
        };
    };
    auto* colors = desktop::MakeSmallButtons(this, {{QStringLiteral("lightThemeButton"), tr("Light"), QStringLiteral("light-theme"), theme(desktop::ThemeName::Light), {}},
                                                    {QStringLiteral("darkThemeButton"), tr("Dark"), QStringLiteral("dark-theme"), theme(desktop::ThemeName::Dark), {}},
                                                    {QStringLiteral("blueprintThemeButton"), tr("Blueprint"), QStringLiteral("blueprint-theme"), theme(desktop::ThemeName::Blueprint), {}}});
    const auto choose = [this](Program program) {
        return [this, program]() { ChooseProgram(program); };
    };
    const QString tip = tr("Sets which program on this computer opens the files");
    auto* programs = desktop::MakeSmallButtons(
        this, {{QStringLiteral("chooseSpark3dButton"), NameOf(Program::Spark3d), QStringLiteral("part"), choose(Program::Spark3d), tip},
               {QStringLiteral("chooseSparkBuildButton"), NameOf(Program::SparkBuild), QStringLiteral("building"), choose(Program::SparkBuild), tip},
               {QStringLiteral("chooseInstructorButton"), NameOf(Program::Instructor), QStringLiteral("presentation"), choose(Program::Instructor), tip}});
    auto* about = desktop::MakeSmallButtons(
        this, {{QStringLiteral("vaultManualButton"), tr("Manual"), QStringLiteral("help"), []() { help::OpenManual(); },
                tr("Opens the user manual of Spark Vault")},
               {QStringLiteral("vaultAboutButton"), tr("About"), QStringLiteral("about"), []() { help::OpenAbout(); },
                tr("Shows the version, the license and the open source software in Spark Vault")}});
    return desktop::MakeRibbonTab(ribbon_, {{tr("Colors"), {colors}}, {tr("Programs"), {programs}}, {tr("Help"), {about}}});
}

void VaultWindow::UpdateButtons() {
    for (const auto& [button, command] : buttons_) {
        button->setEnabled(page_->Can(command));
    }
}

void VaultWindow::ShowError(const QString& reason) {
    error_->setText(reason);
    error_->setVisible(!reason.isEmpty());
    errorTime_->start();
}

void VaultWindow::Open(const QString& file) {
    const auto programs = ProgramsFor(file);
    if (programs.empty()) {
        // Never starts a file that someone else put into the vault. It could be a program.
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
        statusBar()->showMessage(tr("None of Spark Designer, Spark Build and %1 opens %2. This is its folder.").arg(NameOf(Program::Instructor), QFileInfo(file).fileName()));
        return;
    }
    // A model opens in the only program that is there. If none is, the question is about the first.
    const auto there = std::ranges::find_if(programs, [](Program program) { return !FindProgram(program).isEmpty(); });
    OpenIn(there == programs.end() ? programs.front() : *there, file);
}

void VaultWindow::OpenIn(Program program, const QString& file) {
    const QString name = QFileInfo(file).fileName();
    if (const auto programs = ProgramsFor(file); std::ranges::find(programs, program) == programs.end()) {
        ShowError(tr("%1 cannot open %2.").arg(NameOf(program), name));
        return;
    }
    QString path = FindProgram(program);
    if (path.isEmpty()) {
        path = AskForMissing(program);
        if (path.isEmpty()) {
            return;
        }
    }
    if (start_(path, file)) {
        statusBar()->showMessage(tr("Opening %1 in %2.").arg(name, NameOf(program)));
    } else {
        ShowError(tr("%1 did not start: %2").arg(NameOf(program), QDir::toNativeSeparators(path)));
    }
}

QString VaultWindow::AskForMissing(Program program) {
    QMessageBox box(QMessageBox::Question, tr("Open"), tr("%1 was not found on this computer.").arg(NameOf(program)), QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("programMissing"));
    box.setInformativeText(tr("Install it, or show Spark Vault where it is."));
    auto* find = box.addButton(tr("Find It..."), QMessageBox::AcceptRole);
    find->setObjectName(QStringLiteral("findProgram"));
    box.setDefaultButton(find);
    box.exec();
    return box.clickedButton() == find ? ChooseProgram(program) : QString();
}

QString VaultWindow::ChooseProgram(Program program) {
#ifdef Q_OS_WIN
    const QString filter = tr("%1 (%2)").arg(NameOf(program), FileNamesOf(program).join(QLatin1Char(' ')));
#else
    const QString filter;
#endif
    const QString now = FindProgram(program);
    const QString path = QFileDialog::getOpenFileName(this, tr("Where Is %1?").arg(NameOf(program)), now.isEmpty() ? QDir::homePath() : now, filter);
    if (path.isEmpty()) {
        return {};
    }
    if (!QFileInfo(path).isExecutable()) {
        ShowError(tr("%1 is not a program.").arg(QDir::toNativeSeparators(path)));
        return {};
    }
    RememberProgram(program, path);
    statusBar()->showMessage(tr("Files for %1 open in %2.").arg(NameOf(program), QDir::toNativeSeparators(path)));
    return path;
}

void VaultWindow::closeEvent(QCloseEvent* event) {
    Settings().setValue(QLatin1String(kPlace), saveGeometry());
    QMainWindow::closeEvent(event);
}

} // namespace spark3d::ui::vault_app
