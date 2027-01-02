#include "pdm_touch_window.hpp"

#include "ribbon_builder.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"
#include "theme.hpp"

#include <QAbstractItemView>
#include <QDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kIcon = 32;
constexpr int kFinger = 64; // Pixels that a finger hits without looking
constexpr int kRow = 44;

bool IsForFingers(const QWidget& dialog) {
    for (const auto* over = dialog.parentWidget(); over; over = over->parentWidget()) {
        if (qobject_cast<const PdmTouchWindow*>(over)) {
            return true;
        }
    }
    return false;
}

void ShowHeadings(QHeaderView& header) {
    for (int i = 0; i < header.count(); ++i) {
        if (header.sectionResizeMode(i) == QHeaderView::Interactive && !header.isSectionHidden(i)) {
            header.resizeSection(i, std::max(header.sectionSize(i), header.sectionSizeHint(i)));
        }
    }
}

void FitForFingers(QAbstractItemView& list) {
    ui::touch::UseByFinger(list);
    if (list.selectionMode() == QAbstractItemView::ExtendedSelection) {
        list.setSelectionMode(QAbstractItemView::MultiSelection); // A finger has no Ctrl key.
    }
}

} // namespace

void FitLists(QDialog& dialog) {
    const bool touch = IsForFingers(dialog);
    for (auto* table : dialog.findChildren<QTableWidget*>()) {
        ShowHeadings(*table->horizontalHeader());
        if (touch) {
            FitForFingers(*table);
            auto* rows = table->verticalHeader();
            rows->setMinimumSectionSize(kRow); // Also for rows that are fitted to their text later
            rows->setDefaultSectionSize(kRow);
            for (int i = 0; i < table->rowCount(); ++i) {
                table->setRowHeight(i, std::max(table->rowHeight(i), kRow));
            }
        }
    }
    for (auto* tree : dialog.findChildren<QTreeWidget*>()) {
        ShowHeadings(*tree->header());
        if (touch) {
            FitForFingers(*tree);
            tree->setStyleSheet(QStringLiteral("QTreeView::item { min-height: %1px; }").arg(kRow));
        }
    }
}

QToolButton* PdmTouchWindow::Make(const char* name, const QString& text, const char* icon, QHBoxLayout* bar) {
    auto* button = MakeLargeButton(this, text, QString::fromLatin1(icon));
    SetThemedIcon(button, QString::fromLatin1(icon), kIcon);
    button->setObjectName(QString::fromLatin1(name));
    button->setMinimumSize(kFinger, kFinger);
    bar->addWidget(button);
    return button;
}

void PdmTouchWindow::AddMenu(bool hasDocument, QHBoxLayout* bar) {
    using C = PdmCommand;
    auto* more = Make("pdmTouchMore", tr("More"), "pdm-server-info", bar);
    more->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(more);
    menu->setStyleSheet(QStringLiteral("QMenu::item { padding: 10px 28px 10px 12px; }"));
    // The names are those of the buttons in Desktop mode, whose help the entries show.
    const auto item = [&](const char* name, const QString& text, PdmCommand run) {
        auto* action = menu->addAction(text);
        action->setObjectName(QString::fromLatin1(name));
        connect(action, &QAction::triggered, this, [this, run]() {
            Say({}, false);
            page_.Do(run);
        });
        actions_.emplace_back(action, run);
    };
    item("pdmFindButton", tr("Find"), C::Find);
    item("pdmSameShapeButton", tr("Same Shape"), C::SameShape);
    item("pdmEditPropertiesButton", tr("Edit Properties"), C::EditProperties);
    menu->addSeparator();
    item("pdmNewFolderButton", tr("New Folder"), C::NewFolder);
#ifndef Q_OS_ANDROID // Its files have no folders that an assembly could find its parts in.
    item("pdmAddFilesButton", tr("Add Files"), C::AddFiles);
#endif
    if (hasDocument) {
        item("pdmPlaceButton", tr("Place in Assembly"), C::Place);
    }
    item("pdmGetVersionButton", tr("Get Version"), C::GetVersion);
    item("pdmRollBackButton", tr("Roll Back"), C::RollBack);
    menu->addSeparator();
    item("pdmPartsListButton", tr("Parts List"), C::PartsList);
    item("pdmManufacturingButton", tr("Manufacturing List"), C::ManufacturingList);
    item("pdmItemsButton", tr("Items"), C::Items);
    item("pdmWhereUsedButton", tr("Where Used"), C::WhereUsed);
    item("pdmPartVersionsButton", tr("Part Versions"), C::PartVersions);
    item("pdmWhatChangedButton", tr("What Changed"), C::WhatChanged);
    menu->addSeparator();
    item("pdmToReviewButton", tr("Send to Review"), C::ToReview);
    item("pdmToWorkButton", tr("Back to Work"), C::ToInWork);
    item("pdmReleaseButton", tr("Release"), C::Release);
    item("pdmNewRevisionButton", tr("New Revision"), C::NewRevision);
    item("pdmObsoleteButton", tr("Make Obsolete"), C::Obsolete);
    item("pdmOwnStateButton", tr("Own State"), C::OwnState);
    item("pdmOrdersButton", tr("Change Orders"), C::Orders);
    item("pdmCommentsButton", tr("Comments"), C::Comments);
    item("pdmWaitingButton", tr("Waiting for You"), C::Waiting);
    item("pdmProductionButton", tr("Production Files"), C::ProductionFiles);
    item("pdmBranchesButton", tr("Branches"), C::Branches);
    menu->addSeparator();
    item("pdmCopyDesignButton", tr("Copy Design"), C::CopyDesign);
    item("pdmRenameButton", tr("Rename"), C::Rename);
    item("pdmMoveButton", tr("Move"), C::Move);
    item("pdmDeleteButton", tr("Delete"), C::Delete);
    item("pdmRestoreButton", tr("Restore"), C::Restore);
    menu->addSeparator();
    if (hasDocument) {
        item("pdmShareViewButton", tr("Share View"), C::ShareView);
    }
    item("pdmSharedViewsButton", tr("Shared Views"), C::SharedViews);
    item("pdmMailButton", tr("E-Mail Notices"), C::Mail);
    item("pdmUsersButton", tr("Users"), C::Users);
    item("pdmServerInfoButton", tr("Server Info"), C::ServerInfo);
    item("pdmStorageButton", tr("Storage"), C::Storage);
    item("pdmVaultSettingsButton", tr("Vault Settings"), C::VaultSettings);
    item("pdmFolderRightsButton", tr("Folder Rights"), C::FolderRights);
    item("pdmArchiveButton", tr("Archive"), C::Archive);
    item("pdmRefreshButton", tr("Refresh"), C::Refresh);
    more->setMenu(menu);
    more_ = menu;
}

PdmTouchWindow::PdmTouchWindow(PdmPage& page, QWidget* over, bool hasDocument) : QWidget(over, Qt::Window), page_(page) {
    setObjectName(QStringLiteral("pdmTouchWindow"));
    setWindowTitle(tr("Spark Vault"));
    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(0, 0, 0, 0);
    column_->setSpacing(0);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(8, 6, 8, 6);
    bar->setSpacing(4);
    const auto command = [&](const char* name, const QString& text, const char* icon, PdmCommand run) {
        auto* button = Make(name, text, icon, bar);
        connect(button, &QToolButton::clicked, this, [this, run]() {
            Say({}, false);
            page_.Do(run);
        });
        buttons_.emplace_back(button, run);
    };
    using C = PdmCommand;
    command("pdmTouchConnect", tr("Connect"), "pdm-connect", C::Connect);
    command("pdmTouchOpen", tr("Open"), "pdm-open", C::Open);
    command("pdmTouchCheckOut", tr("Check Out"), "pdm-check-out", C::CheckOut);
    command("pdmTouchCheckIn", tr("Check In"), "pdm-check-in", C::CheckIn);
    command("pdmTouchUndo", tr("Undo Check-Out"), "pdm-undo-check-out", C::UndoCheckOut);
    command("pdmTouchLatest", tr("Get Latest"), "pdm-get-latest", C::GetLatest);
    if (hasDocument) {
        command("pdmTouchAdd", tr("Add This"), "pdm-add-document", C::AddDocument);
    }

    AddMenu(hasDocument, bar);

    bar->addStretch(1);
    if (hasDocument) {
        auto* close = Make("pdmTouchClose", tr("Back to Model"), "home-view", bar);
        connect(close, &QToolButton::clicked, this, &QWidget::hide);
    }
    column_->addLayout(bar);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("pdmTouchMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    message_->setMargin(8);
    message_->hide();
    column_->addWidget(message_);

    // This is a window of its own, so the pop-ups of the main window do not reach it.
    help::HelpPopup::Install(this)->ShowOnHold();

    connect(&page_, &PdmPage::StateChanged, this, &PdmTouchWindow::UpdateCommands);
    connect(&page_, &PdmPage::Message, this, [this](const QString& text) { Say(text, false); });
    connect(&page_, &PdmPage::Refused, this, [this](const QString& reason) { Say(reason, true); });
    UpdateCommands();
}

void PdmTouchWindow::Open() {
    if (page_.parentWidget() != this) {
        column_->insertWidget(column_->indexOf(message_), &page_, 1); // Above the message, so that no row of the list moves under the finger
        page_.UseByTouch(kRow);
        page_.show();
    }
    page_.ReloadSoon();
#if defined(Q_OS_ANDROID)
    showMaximized(); // The back button closes it.
#else
    if (!isVisible() && parentWidget()) {
        const auto* over = parentWidget()->window();
        setGeometry(over->geometry());
    }
    show();
#endif
    raise();
    activateWindow();
}

void PdmTouchWindow::GiveBack(QWidget* owner) {
    hide();
    if (page_.parentWidget() == this) {
        column_->removeWidget(&page_);
        page_.setParent(owner);
        page_.UseByTouch(0);
        page_.hide();
    }
}

void PdmTouchWindow::Say(const QString& text, bool problem) {
    message_->setText(text);
    message_->setVisible(!text.isEmpty());
    QString style;
    if (problem) {
        style = QStringLiteral("color: %1").arg(CurrentTheme().error.name());
    }
    message_->setStyleSheet(style);
}

void PdmTouchWindow::UpdateCommands() {
    for (const auto& [button, command] : buttons_) {
        button->setEnabled(page_.Can(command));
    }
    for (const auto& [action, command] : actions_) {
        action->setEnabled(page_.Can(command));
    }
}

} // namespace spark3d::ui::desktop
