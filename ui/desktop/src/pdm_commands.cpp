#include "pdm_commands.hpp"

#include "spark3d/ui/help/help_popup.hpp"

#include <QCoreApplication>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("PdmCommands", text);
}

/// Without those that this program does not have.
std::vector<QWidget*> Only(std::vector<QWidget*> items) {
    std::erase(items, nullptr);
    return items;
}

QToolButton* FindButton(const std::vector<RibbonGroup>& groups, const QString& name) {
    for (const auto& group : groups) {
        for (auto* item : group.items) {
            auto* button = item->objectName() == name ? qobject_cast<QToolButton*>(item) : item->findChild<QToolButton*>(name);
            if (button) {
                return button;
            }
        }
    }
    return nullptr;
}

} // namespace

PdmRibbon MakePdmRibbon(QWidget* parent, const std::function<void(PdmCommand)>& run, bool hasDocument, const std::vector<RibbonItem>& openWith) {
    using C = PdmCommand;
    std::vector<std::pair<QString, C>> commands;
    const auto item = [&](const char* name, const QString& text, const char* icon, C command, const QString& tip) {
        commands.emplace_back(QString::fromLatin1(name), command);
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon), [run, command]() { run(command); }, tip};
    };
    const auto large = [&](const char* name, const QString& text, const char* icon, C command, const QString& tip) {
        return MakeLargeButton(parent, item(name, text, icon, command, tip));
    };
    auto* connectButton = large("pdmConnectButton", Tr("Connect"), "pdm-connect", C::Connect, Tr("Opens a vault in Google Drive, on this computer or on a server"));
    auto* server = MakeSmallButtons(parent, {item("pdmUsersButton", Tr("Users"), "pdm-users", C::Users, Tr("Sets who may use the vault, and what they may do")),
                                           item("pdmServerInfoButton", Tr("Server Info"), "pdm-server-info", C::ServerInfo,
                                                Tr("Shows the server, and backs up or stops the one on this computer")),
                                           item("pdmStorageButton", Tr("Storage"), "pdm-storage", C::Storage,
                                                Tr("Checks the files in the vault for damage, repairs them and deletes unused ones"))});
    auto* settings = MakeSmallButtons(parent, {item("pdmVaultSettingsButton", Tr("Vault Settings"), "pdm-vault-settings", C::VaultSettings,
                                                  Tr("Sets how parts get their numbers, which files a release makes, and who may approve")),
                                             item("pdmFolderRightsButton", Tr("Folder Rights"), "pdm-folder-rights", C::FolderRights,
                                                  Tr("Sets who may see, change or release the files of one folder")),
                                             item("pdmArchiveButton", Tr("Archive"), "pdm-archive", C::Archive,
                                                  Tr("Puts the folder of a finished project away, or brings it back"))});
    auto* document = !hasDocument ? nullptr
                                  : large("pdmAddDocumentButton", Tr("Add This\nDocument"), "pdm-add-document", C::AddDocument,
                                          Tr("Puts the open document and its parts into the vault"));
    auto* add = MakeSmallButtons(parent, {item("pdmAddFilesButton", Tr("Add Files"), "pdm-add-files", C::AddFiles, Tr("Puts files from this computer into the vault")),
                                        item("pdmNewFolderButton", Tr("New Folder"), "pdm-new-folder", C::NewFolder, Tr("Makes a folder in the vault"))});
    auto* checkOut = large("pdmCheckOutButton", Tr("Check\nOut"), "pdm-check-out", C::CheckOut, Tr("Reserves files for you, so that you can change them"));
    auto* checkIn = large("pdmCheckInButton", Tr("Check\nIn"), "pdm-check-in", C::CheckIn, Tr("Stores your changes as a new version"));
    auto* work = MakeSmallButtons(parent, {item("pdmUndoCheckOutButton", Tr("Undo Check-Out"), "pdm-undo-check-out", C::UndoCheckOut,
                                              Tr("Gives files back without a new version")),
                                         item("pdmGetLatestButton", Tr("Get Latest"), "pdm-get-latest", C::GetLatest,
                                              Tr("Brings the newest version and all its parts to this computer")),
                                         item("pdmGetVersionButton", Tr("Get Version"), "pdm-get-version", C::GetVersion,
                                              Tr("Brings an older version to this computer, with its parts as they were"))});
    auto* branches = large("pdmBranchesButton", Tr("Branches"), "pdm-branches", C::Branches,
                           Tr("Tries out a change beside the main version, and then takes it over or drops it"));
    auto* open = large("pdmOpenButton", Tr("Open"), "pdm-open", C::Open, hasDocument ? Tr("Opens the file in the 3D view") : Tr("Opens the file in the program that it belongs to"));
    auto* place = !hasDocument ? nullptr
                               : large("pdmPlaceButton", Tr("Place in\nAssembly"), "pdm-place", C::Place, Tr("Places the part into the open assembly"));
    auto* release = large("pdmReleaseButton", Tr("Release"), "pdm-release", C::Release, Tr("Approves files for production and locks them"));
    auto* revision = large("pdmNewRevisionButton", Tr("New\nRevision"), "pdm-new-revision", C::NewRevision,
                           Tr("Opens released files for changes under the next letter"));
    auto* orders = large("pdmOrdersButton", Tr("Change\nOrders"), "pdm-orders", C::Orders,
                         Tr("Reviews, approves and releases several files as one change, and shows which assemblies it affects"));
    auto* production = large("pdmProductionButton", Tr("Production\nFiles"), "pdm-production", C::ProductionFiles,
                             Tr("Shows the PDF, DXF and STEP files that were made when a file was released"));
    auto* states = MakeSmallButtons(parent, {item("pdmToReviewButton", Tr("Send to Review"), "pdm-to-review", C::ToReview, Tr("Asks for files to be checked and released")),
                                           item("pdmToWorkButton", Tr("Back to Work"), "pdm-to-work", C::ToInWork, Tr("Lets files be changed again")),
                                           item("pdmObsoleteButton", Tr("Make Obsolete"), "pdm-obsolete", C::Obsolete, Tr("Marks files that should no longer be used"))});
    auto* reviews = MakeSmallButtons(parent, {item("pdmCommentsButton", Tr("Comments"), "pdm-comments", C::Comments,
                                                 Tr("Shows what others wrote about a file, and lets you write and draw on a picture of it")),
                                            item("pdmWaitingButton", Tr("Waiting for You"), "pdm-waiting", C::Waiting,
                                                 Tr("Lists the approvals, releases and comments that wait for you")),
                                            item("pdmOwnStateButton", Tr("Own State"), "pdm-own-state", C::OwnState,
                                                 Tr("Gives files a state that your vault has besides the usual ones"))});
    auto* structure = MakeSmallButtons(parent, {item("pdmPartsListButton", Tr("Parts List"), "pdm-parts-list", C::PartsList,
                                                   Tr("Lists all parts of an assembly at all levels, with how many it needs")),
                                              item("pdmWhereUsedButton", Tr("Where Used"), "pdm-where-used", C::WhereUsed,
                                                   Tr("Lists every assembly that a file ends up in, at all levels")),
                                              item("pdmPartVersionsButton", Tr("Part Versions"), "pdm-part-versions", C::PartVersions,
                                                   Tr("Sets which version of each part an assembly takes"))});
    auto* workshop = MakeSmallButtons(parent, {item("pdmManufacturingButton", Tr("Manufacturing List"), "pdm-manufacturing", C::ManufacturingList,
                                                  Tr("Lists what the workshop makes and buys for an assembly, with suppliers and costs")),
                                             item("pdmItemsButton", Tr("Items"), "pdm-items", C::Items,
                                                  Tr("Shows who sells each part number, what it costs, and whether you make or buy it")),
                                             item("pdmWhatChangedButton", Tr("What Changed"), "pdm-what-changed", C::WhatChanged,
                                                  Tr("Shows in color what is different between two versions of a part or an assembly"))});
    auto* find = MakeSmallButtons(parent, {item("pdmFindButton", Tr("Find"), "pdm-find", C::Find,
                                              Tr("Looks for files in the whole vault by type, state, person and properties, and saves searches")),
                                         item("pdmSameShapeButton", Tr("Same Shape"), "pdm-same-shape", C::SameShape,
                                              Tr("Finds parts of the same shape, or all parts that are in the vault more than once")),
                                         item("pdmEditPropertiesButton", Tr("Edit Properties"), "pdm-edit-properties", C::EditProperties,
                                              Tr("Changes the properties of many files at once"))});
    auto* names = MakeSmallButtons(parent, {item("pdmRenameButton", Tr("Rename"), "pdm-rename", C::Rename, Tr("Renames a file or folder of the vault")),
                                          item("pdmMoveButton", Tr("Move"), "pdm-move", C::Move, Tr("Moves a file to another folder of the vault")),
                                          item("pdmRefreshButton", Tr("Refresh"), "pdm-refresh", C::Refresh, Tr("Reads the vault again"))});
    auto* copy = large("pdmCopyDesignButton", Tr("Copy\nDesign"), "pdm-copy-design", C::CopyDesign,
                       Tr("Makes a new design from an assembly, with its parts and drawings"));
    auto* removal = MakeSmallButtons(parent, {item("pdmDeleteButton", Tr("Delete"), "pdm-delete", C::Delete, Tr("Deletes files or an empty folder from the vault")),
                                            item("pdmRestoreButton", Tr("Restore"), "pdm-restore", C::Restore, Tr("Brings a deleted file back")),
                                            item("pdmRollBackButton", Tr("Roll Back"), "pdm-roll-back", C::RollBack,
                                                 Tr("Makes an older version the newest one again"))});
    auto* share = !hasDocument ? nullptr
                               : large("pdmShareViewButton", Tr("Share\nView"), "pdm-share-view", C::ShareView,
                                       Tr("Makes a link that shows the open model in a web browser, where others can write comments"));
    auto* views = large("pdmSharedViewsButton", Tr("Shared\nViews"), "pdm-shared-views", C::SharedViews,
                        Tr("Lists the shared views with their links and comments, and ends sharing"));
    auto* mail = large("pdmMailButton", Tr("E-Mail\nNotices"), "pdm-mail", C::Mail, Tr("Sends you an e-mail when something in the vault waits for you"));
    auto* programs = openWith.empty() ? nullptr : MakeSmallButtons(parent, openWith);
    PdmRibbon ribbon{{{Tr("Vault"), {connectButton, server}, true},
                      {Tr("Add"), Only({document, add})},
                      {Tr("Work"), {checkOut, checkIn, work, branches}, true},
                      {Tr("Use"), Only({open, programs, place, structure, workshop})},
                      {Tr("Release"), {release, revision, states, orders, reviews, production}},
                      {Tr("Share"), Only({share, views, mail})},
                      {Tr("Find"), {find}},
                      {Tr("Manage"), {copy, names, removal, settings}}},
                     {}};
    for (const auto& [name, command] : commands) {
        auto* button = FindButton(ribbon.groups, name);
        if (command == C::ShareView || command == C::SharedViews || command == C::Mail) { // Shown while it is gray
            button->setProperty(help::kHelpNote, Tr("This needs a vault on a server. A vault in Google Drive has no address that a browser could open."));
        }
        ribbon.buttons.emplace_back(button, command);
    }
    return ribbon;
}

} // namespace spark3d::ui::desktop
