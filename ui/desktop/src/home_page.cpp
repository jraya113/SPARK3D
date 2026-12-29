#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "app_options.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QAction>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

const QString kRecentFiles = QStringLiteral("recentFiles");
constexpr QSize kPicture{160, 110};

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
        {"homeNewPart", tr("Part"), "new-part", &DesktopWorkspace::OnNewPart},
        {"homeNewSheetMetal", tr("Sheet Metal Part"), "sheet-face", &DesktopWorkspace::OnNewSheetMetal},
        {"homeNewAssembly", tr("Assembly"), "new-assembly", &DesktopWorkspace::OnNewAssembly},
        {"homeNewDrawing", tr("Drawing"), "new-drawing", &DesktopWorkspace::OnNewDrawing},
        {"homeNewPresentation", tr("Presentation"), "new-presentation", &DesktopWorkspace::OnNewPresentation},
        {"homeOpen", tr("Open..."), "open", &DesktopWorkspace::OnOpen},
    };
    auto* logo = new QLabel(homePage_);
    logo->setObjectName(QStringLiteral("homeLogo"));
    logo->setAccessibleName(QStringLiteral("SPARK3D"));
    const qreal scale = devicePixelRatioF();
    QPixmap picture = QPixmap::fromImage(icons::RenderLogo(qRound(84 * scale)));
    picture.setDevicePixelRatio(scale);
    logo->setPixmap(picture);
    grid->addWidget(logo, 0, 0, 1, 7);
    grid->setRowMinimumHeight(1, 8);
    grid->addWidget(heading(tr("New")), 2, 0, 1, 7);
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
    auto* recentRow = new QHBoxLayout();
    recentRow->addWidget(heading(tr("Recent")));
    recentRow->addStretch(1);
    auto* kinds = new QComboBox(homePage_);
    kinds->setObjectName(QStringLiteral("recentKind"));
    kinds->addItem(tr("All kinds"));
    kinds->addItem(tr("Parts and assemblies"), QStringLiteral("model"));
    kinds->addItem(tr("Presentations"), QStringLiteral("presentation"));
    kinds->addItem(tr("Drawings"), QStringLiteral("drawing"));
    recentRow->addWidget(kinds);
    auto* search = new QLineEdit(homePage_);
    search->setObjectName(QStringLiteral("recentSearch"));
    search->setPlaceholderText(tr("Search recent files"));
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(260);
    recentRow->addWidget(search);
    grid->addLayout(recentRow, 4, 0, 1, 7);
    recentFiles_ = new QListWidget(homePage_);
    recentFiles_->setObjectName(QStringLiteral("recentFiles"));
    recentFiles_->setViewMode(QListView::IconMode);
    recentFiles_->setIconSize(kPicture);
    recentFiles_->setGridSize(kPicture + QSize(24, 56));
    recentFiles_->setResizeMode(QListView::Adjust);
    recentFiles_->setMovement(QListView::Static);
    recentFiles_->setWordWrap(true);
    recentFiles_->setTextElideMode(Qt::ElideMiddle);
    const auto filter = [this, search, kinds]() {
        const QString wanted = kinds->currentData().toString();
        for (int i = 0; i < recentFiles_->count(); ++i) {
            auto* item = recentFiles_->item(i);
            const QFileInfo info(item->data(Qt::UserRole).toString());
            const auto kind = OwnFileOf(info.filePath());
            const bool fits = wanted.isEmpty() || (wanted == QLatin1String("model")          ? package::IsModel(kind)
                                                   : wanted == QLatin1String("presentation") ? kind == package::OwnFile::Presentation
                                                                                             : kind == package::OwnFile::Drawing);
            item->setHidden(!info.fileName().contains(search->text(), Qt::CaseInsensitive) || !fits);
        }
    };
    connect(search, &QLineEdit::textChanged, recentFiles_, filter);
    connect(kinds, &QComboBox::currentIndexChanged, recentFiles_, filter);
    connect(recentFiles_, &QListWidget::itemActivated, this, [this](const QListWidgetItem* item) {
        const QString file = item->data(Qt::UserRole).toString();
        // Opening changes this list, so let it finish with the click first.
        QMetaObject::invokeMethod(this, [this, file]() {
            OpenInTab(file);
        }, Qt::QueuedConnection);
    });
    grid->addWidget(recentFiles_, 5, 0, 1, 7);
    grid->setColumnStretch(6, 1);
    grid->setRowStretch(5, 1);
    homePage_->hide();
}

void DesktopWorkspace::ShowStartPage() {
    if (Options().startAtHome) {
        ShowHome(true);
    }
}

void DesktopWorkspace::ShowHome(bool show) {
    homeTab_->setChecked(show);
    MarkShownTab();
    // The empty document of the start is only there once somebody asks for it.
    SetShownTabVisible(!show || !isReplaceable_ || IsModified() || !documentPath_.isEmpty());
    const auto showTools = [this]() {
        const auto tools = std::find(tabUses_.begin(), tabUses_.end(), TabUse::Tools);
        GoToTab(static_cast<int>(tools - tabUses_.begin()));
    };
    if (homePage_->isHidden() != show) {
        if (show && pdmShown_) {
            showTools(); // The page of the vault lies over the Home page.
        }
        ShowDocumentWindows();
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
                item->setToolTip(QStringLiteral("%1\n%2").arg(QDir::toNativeSeparators(info.absoluteFilePath()),
                                                             QLocale().toString(info.lastModified(), QLocale::ShortFormat)));
                item->setIcon(PictureOf(file));
                item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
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
    // As in Autodesk Inventor, only the tools that need no document are left, and the vault.
    atHome_ = show;
    ShowDocumentWindows();
    homePage_->setGeometry(viewportHost_->rect());
    if (show) {
        tabBeforeHome_ = ribbon_->currentIndex();
        showTools();
    } else if (tabBeforeHome_ >= 0) {
        const int before = std::exchange(tabBeforeHome_, -1);
        GoToTab(ShowsTab(before) ? before : FirstTab()); // Another document may be shown now.
        browserDock_->setVisible(!pdmShown_);
    }
    for (const char* name : {"toolsMeasureButton", "documentSettingsButton"}) {
        if (auto* button = ribbon_->findChild<QToolButton*>(QString::fromLatin1(name))) {
            button->setEnabled(!show);
        }
    }
    ShowUsableTabs();
    ShowPanelColumn();
#ifdef SPARK3D_HAS_PDM
    UpdatePdmButtons();
#endif
}

QString DesktopWorkspace::PicturePath(const QString& file) {
    const QByteArray place = QFileInfo(file).absoluteFilePath().toUtf8();
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/previews");
    return folder + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(place, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".png");
}

QIcon DesktopWorkspace::PictureOf(const QString& file) {
    if (const QPixmap picture(PicturePath(file)); !picture.isNull()) {
        return QIcon(picture);
    }
    // Saved by an older version, or on another computer
    QPixmap empty(kPicture);
    empty.fill(Qt::transparent);
    QPainter painter(&empty);
    const auto kind = OwnFileOf(file);
    const QString icon = kind == package::OwnFile::Presentation ? QStringLiteral("new-presentation")
                         : kind == package::OwnFile::Drawing    ? QStringLiteral("new-drawing")
                         : kind == package::OwnFile::Assembly   ? QStringLiteral("assembly")
                                                                : QStringLiteral("part");
    constexpr int kSide = 64;
    painter.drawPixmap((kPicture.width() - kSide) / 2, (kPicture.height() - kSide) / 2, MakeCadIcon(icon, kSide).pixmap(kSide, kSide));
    return QIcon(empty);
}

void DesktopWorkspace::KeepPicture(const QString& file) {
    QImage picture;
    if (viewport_ && viewport_->isVisible()) {
        picture = viewport_->Picture();
    } else if (drawingPage_ && drawingPage_->isVisible()) {
        picture = drawingPage_->grab().toImage();
    }
    if (picture.isNull()) {
        return; // The one of the last time stays.
    }
    picture = picture.scaled(2 * kPicture, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QRect middle(QPoint((picture.width() - 2 * kPicture.width()) / 2, (picture.height() - 2 * kPicture.height()) / 2), 2 * kPicture);
    const QString path = PicturePath(file);
    if (QDir().mkpath(QFileInfo(path).absolutePath())) {
        picture.copy(middle).save(path); // Only decoration, so a full disk is no reason for a message.
    }
}

void DesktopWorkspace::MoveRecentFile(const QString& from, const QString& to) {
    QFile::rename(PicturePath(from), PicturePath(to));
    auto settings = Settings();
    QStringList files = settings.value(kRecentFiles).toStringList();
    if (const auto at = files.indexOf(QFileInfo(from).absoluteFilePath()); at >= 0) {
        files[at] = QFileInfo(to).absoluteFilePath();
        files.removeDuplicates();
        settings.setValue(kRecentFiles, files);
    }
}

void DesktopWorkspace::AddRecentFile(const QString& file) {
    auto settings = Settings();
    const QString path = QFileInfo(file).absoluteFilePath();
    QStringList files = settings.value(kRecentFiles).toStringList();
    files.removeAll(path);
    files.prepend(path);
    for (const auto& old : files.mid(Options().recentFiles)) {
        QFile::remove(PicturePath(old));
    }
    settings.setValue(kRecentFiles, QStringList(files.mid(0, Options().recentFiles)));
}

} // namespace spark3d::ui::desktop
