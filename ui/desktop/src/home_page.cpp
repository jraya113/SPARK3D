#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <QDockWidget>
#include <QDir>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

namespace {

const QString kRecentFiles = QStringLiteral("recentFiles");
constexpr int kMostRecentFiles = 12;

} // namespace

void DesktopWorkspace::BuildHomePage() {
    homePage_ = new QWidget(viewportHost_);
    homePage_->setObjectName(QStringLiteral("homePage"));
    homePage_->setAttribute(Qt::WA_StyledBackground);
    auto* grid = new QGridLayout(homePage_);
    grid->setContentsMargins(40, 32, 40, 32);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(12);

    const auto heading = [this](const QString& text) {
        auto* label = new QLabel(text, homePage_);
        label->setObjectName(QStringLiteral("homeHeading"));
        return label;
    };
    struct Entry {
        const char* name;
        QString text;
        const char* icon;
        void (DesktopWorkspace::*run)();
    };
    const Entry entries[] = {
        {"homeNewPart", tr("New Part"), "new-part", &DesktopWorkspace::OnNewPart},
        {"homeNewAssembly", tr("New Assembly"), "new-assembly", &DesktopWorkspace::OnNewAssembly},
        {"homeOpen", tr("Open..."), "open", &DesktopWorkspace::OnOpen},
    };
    auto* logo = new QLabel(homePage_);
    logo->setObjectName(QStringLiteral("homeLogo"));
    logo->setAccessibleName(QStringLiteral("SPARK3D"));
    const qreal scale = devicePixelRatioF();
    QPixmap picture = QPixmap::fromImage(icons::RenderLogo(qRound(84 * scale)));
    picture.setDevicePixelRatio(scale);
    logo->setPixmap(picture);
    grid->addWidget(logo, 0, 0, 1, 4);
    grid->setRowMinimumHeight(1, 8);
    grid->addWidget(heading(tr("Start")), 2, 0, 1, 4);
    int column = 0;
    for (const auto& entry : entries) {
        auto* button = new QToolButton(homePage_);
        button->setObjectName(QString::fromLatin1(entry.name));
        button->setText(entry.text);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setMinimumSize(130, 96);
        SetThemedIcon(button, QString::fromLatin1(entry.icon), 40);
        connect(button, &QToolButton::clicked, this, [this, run = entry.run]() {
            ParameterDialog::RunCommand(this, [this, run]() { (this->*run)(); });
        });
        grid->addWidget(button, 3, column++);
    }
    grid->addWidget(heading(tr("Recent")), 4, 0, 1, 4);
    recentFiles_ = new QListWidget(homePage_);
    recentFiles_->setObjectName(QStringLiteral("recentFiles"));
    connect(recentFiles_, &QListWidget::itemActivated, this, [this](const QListWidgetItem* item) {
        const QString file = item->data(Qt::UserRole).toString();
        // Opening changes this list, so let it finish with the click first.
        QMetaObject::invokeMethod(this, [this, file]() {
            if (ConfirmDiscard()) {
                OpenFile(file);
            }
        }, Qt::QueuedConnection);
    });
    grid->addWidget(recentFiles_, 5, 0, 1, 4);
    grid->setColumnStretch(3, 1);
    grid->setRowStretch(5, 1);
    homePage_->hide();
}

void DesktopWorkspace::ShowHome(bool show) {
    homeTab_->setChecked(show);
    activeDocTab_->setChecked(!show);
    if (homePage_->isHidden() != show) {
        return;
    }
    if (show) {
        if (auto* panel = ParameterDialog::Current()) {
            panel->reject();
        }
        recentFiles_->clear();
        for (const auto& file : Settings().value(kRecentFiles).toStringList()) {
            const QFileInfo info(file);
            if (info.exists()) {
                auto* item = new QListWidgetItem(
                    QStringLiteral("%1\n%2").arg(info.fileName(), QDir::toNativeSeparators(info.absolutePath())),
                    recentFiles_);
                item->setData(Qt::UserRole, file);
            }
        }
        homePage_->setGeometry(viewportHost_->rect());
        homePage_->raise();
    }
    homePage_->setVisible(show);
    browserDock_->setVisible(!show);
    if (show) {
        rocketDock_->hide();
    }
    ribbon_->setEnabled(!show);
}

void DesktopWorkspace::AddRecentFile(const QString& file) {
    auto settings = Settings();
    const QString path = QFileInfo(file).absoluteFilePath();
    QStringList files = settings.value(kRecentFiles).toStringList();
    files.removeAll(path);
    files.prepend(path);
    settings.setValue(kRecentFiles, QStringList(files.mid(0, kMostRecentFiles)));
}

} // namespace spark3d::ui::desktop
