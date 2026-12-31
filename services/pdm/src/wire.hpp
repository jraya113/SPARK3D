#pragma once

#include "spark3d/services/pdm/branches.hpp"
#include "spark3d/services/pdm/change_orders.hpp"
#include "spark3d/services/pdm/folder_rights.hpp"
#include "spark3d/services/pdm/items.hpp"
#include "spark3d/services/pdm/mail.hpp"
#include "spark3d/services/pdm/reviews.hpp"
#include "spark3d/services/pdm/vault_settings.hpp"
#include "spark3d/services/pdm/vault_types.hpp"

#include <nlohmann/json.hpp>

/// How the server and the program write things to each other, as JSON.
namespace spark3d::services::pdm {

/// Raised when older programs or servers would misunderstand each other.
inline constexpr int kProtocol = 1;
inline constexpr int kDefaultPort = 47820;

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FolderInfo, id, parent, name, role, archived)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileInfo, id, folder, name, path, version, content, size, state, stage, revision, checkedOutBy,
                                                checkedOutOn, checkedOutAt, changedBy, changedAt, comment, properties, usesModels, deleted)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VersionInfo, number, revision, released, size, author, time, comment)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Link, file, path, version, latest, state, revision, quantity, follow, isFixed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StructureItem, file, path, version, latest, state, revision, type, total, properties)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StructureLink, parent, part, quantity)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Structure, items, links, notCounted)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PartCounts, file, version, parts, standard)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StorageProblem, content, path, version, size, isMissing)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StorageReport, files, bytes, unchecked, lastCheck, unused, unusedBytes, problems)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StorageStep, since, done, all)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Cleaned, files, bytes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Branch, id, name, author, created, closed, state, folder, files)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BranchFile, file, origin, path, change, version, baseVersion, mainVersion, checkedOutBy)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ChangeOrder, id, title, reason, state, author, created, changed, files)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OrderFile, file, path, action, state, version, revision, before, beforeRevision)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OrderImpact, file, path, version, state, revision, part, distance, isTop, effect)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(AuditRecord, id, time, user, action, reason, files, hash)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OrderDetails, order, files, impact, record, isIntact)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Event, time, user, action, detail)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VaultChange, id, file, path, time, user, action, detail)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VaultChanges, last, changes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReleaseFile, name, content, size)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReleaseSet, version, revision, time, author, problem, files)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DueRelease, file, path, version, revision)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NumberScheme, pattern, next)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReleaseKinds, pdf, dxf, step)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReviewRules, secondPerson, notesDone)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(NumberRule, numbers, type, folder)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Stage, name, state, role)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VaultSettings, numbers, releases, reviews, numberRules, stages, browser, maker)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FolderRight, user, role)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ArchivedFolder, folder, path, user, time)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Note, id, file, path, version, author, time, text, marks, doneBy, doneAt)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Task, kind, order, file, name, by, since, text)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Item, number, description, source, unit, supplier, supplierNumber, cost, currency, notes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListChange, parent, part, kind, quantity)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ItemBook, items, changes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MailAccount, isOn, host, port, isDirect, user, password, sender, isBrief)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MailState, isOn, address, account, hasPassword, isSending, problem, lastSent)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FileDetails, file, versions, uses, usedIn, history, releases)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(UserInfo, name, role, active)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CommitItem, file, baseVersion, path, content, uses, isCounted, counts, standardParts, properties, picture)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Commit, items, comment, keepCheckedOut, computer)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OldLink, name, path)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FetchItem, file, path, version, content, size, links)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DesignFile, file, type, uses)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ViewComment, id, name, text, time, mark)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SharedView, id, name, author, time, expires, size, token, comments)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ShapeInfo, file, path, content, size, shape)

} // namespace spark3d::services::pdm
