#include "pdm_file_menu.hpp"

#include "pdm_page.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <QCoreApplication>
#include <QMenu>

#include <array>

namespace spark3d::ui::desktop {

namespace {

struct Entry {
    const char* name;
    const char* text; // Nothing: a line between groups
    const char* icon;
    PdmCommand command;
};

constexpr std::array kEntries{
    Entry{"pdmMenuOpen", QT_TRANSLATE_NOOP("PdmFileMenu", "Open"), "pdm-open", PdmCommand::Open},
    Entry{"pdmMenuGetLatest", QT_TRANSLATE_NOOP("PdmFileMenu", "Get Latest"), "pdm-get-latest", PdmCommand::GetLatest},
    Entry{"", nullptr, "", PdmCommand::Refresh},
    Entry{"pdmMenuCheckOut", QT_TRANSLATE_NOOP("PdmFileMenu", "Check Out"), "pdm-check-out", PdmCommand::CheckOut},
    Entry{"pdmMenuCheckIn", QT_TRANSLATE_NOOP("PdmFileMenu", "Check In"), "pdm-check-in", PdmCommand::CheckIn},
    Entry{"pdmMenuUndoCheckOut", QT_TRANSLATE_NOOP("PdmFileMenu", "Undo Check-Out"), "pdm-undo-check-out", PdmCommand::UndoCheckOut},
    Entry{"", nullptr, "", PdmCommand::Refresh},
    Entry{"pdmMenuToReview", QT_TRANSLATE_NOOP("PdmFileMenu", "Send to Review"), "pdm-to-review", PdmCommand::ToReview},
    Entry{"pdmMenuRelease", QT_TRANSLATE_NOOP("PdmFileMenu", "Release"), "pdm-release", PdmCommand::Release},
    Entry{"pdmMenuNewRevision", QT_TRANSLATE_NOOP("PdmFileMenu", "New Revision"), "pdm-new-revision", PdmCommand::NewRevision},
    Entry{"", nullptr, "", PdmCommand::Refresh},
    Entry{"pdmMenuComments", QT_TRANSLATE_NOOP("PdmFileMenu", "Comments"), "pdm-comments", PdmCommand::Comments},
    Entry{"pdmMenuWhereUsed", QT_TRANSLATE_NOOP("PdmFileMenu", "Where Used"), "pdm-where-used", PdmCommand::WhereUsed},
    Entry{"pdmMenuWhatChanged", QT_TRANSLATE_NOOP("PdmFileMenu", "What Changed"), "pdm-what-changed", PdmCommand::WhatChanged},
    Entry{"", nullptr, "", PdmCommand::Refresh},
    Entry{"pdmMenuRename", QT_TRANSLATE_NOOP("PdmFileMenu", "Rename"), "pdm-rename", PdmCommand::Rename},
    Entry{"pdmMenuMove", QT_TRANSLATE_NOOP("PdmFileMenu", "Move"), "pdm-move", PdmCommand::Move},
    Entry{"pdmMenuDelete", QT_TRANSLATE_NOOP("PdmFileMenu", "Delete"), "pdm-delete", PdmCommand::Delete},
    Entry{"pdmMenuRestore", QT_TRANSLATE_NOOP("PdmFileMenu", "Restore"), "pdm-restore", PdmCommand::Restore},
};

} // namespace

void ShowPdmFileMenu(PdmPage& page, QWidget& list, const QPoint& at) {
    auto* menu = new QMenu(&list);
    menu->setObjectName(QStringLiteral("pdmFileMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (const auto& entry : kEntries) {
        if (!entry.text) {
            menu->addSeparator(); // Qt leaves out those at the ends and beside each other.
        } else if (page.Can(entry.command)) {
            auto* action = menu->addAction(icons::MakeIcon(QString::fromLatin1(entry.icon), icons::DesktopIconTheme()),
                                           QCoreApplication::translate("PdmFileMenu", entry.text));
            action->setObjectName(QString::fromLatin1(entry.name));
            // Once the menu has closed, because a command can ask something.
            QObject::connect(action, &QAction::triggered, &page, [&page, command = entry.command]() { page.Do(command); }, Qt::QueuedConnection);
        }
    }
    menu->popup(list.mapToGlobal(at));
}

} // namespace spark3d::ui::desktop
