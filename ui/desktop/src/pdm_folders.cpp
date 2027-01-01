#include "pdm_folders.hpp"

#include <QSignalBlocker>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <map>
#include <set>

namespace spark3d::ui::desktop {

using services::pdm::Role;

const services::pdm::FolderInfo* PdmFolders::Find(Id folder) const {
    const auto found = std::ranges::find(folders_, folder, &services::pdm::FolderInfo::id);
    return found == folders_.end() ? nullptr : &*found;
}

void PdmFolders::Set(std::vector<services::pdm::FolderInfo> folders, Role role) {
    folders_ = std::move(folders);
    role_ = role;
}

Role PdmFolders::SetRole(Id folder) const {
    const auto* found = Find(folder);
    return !found || found->role == services::pdm::kAsElsewhere ? role_ : static_cast<Role>(std::max(found->role, 0));
}

Role PdmFolders::RoleIn(Id folder) const {
    return ArchivedWith(folder) != 0 ? Role::Viewer : SetRole(folder);
}

Role PdmFolders::HighestRole() const {
    Role highest = role_;
    for (const auto& folder : folders_) {
        highest = std::max(highest, SetRole(folder.id));
    }
    return highest;
}

PdmFolders::Id PdmFolders::ArchivedWith(Id folder) const {
    const auto* found = Find(folder);
    if (!found || !found->archived) {
        return 0;
    }
    const auto* parent = Find(found->parent);
    return parent && parent->archived ? ArchivedWith(parent->id) : folder;
}

QString PdmFolders::Path(Id folder) const {
    QStringList path;
    for (const auto* found = Find(folder); found; found = Find(found->parent)) {
        path.prepend(QString::fromStdString(found->name));
    }
    return path.join(QLatin1Char('/'));
}

std::vector<std::pair<PdmFolders::Id, QString>> PdmFolders::Choices() const {
    std::vector<std::pair<Id, QString>> choices;
    for (const auto& folder : folders_) {
        if (!folder.archived) {
            choices.emplace_back(folder.id, Path(folder.id));
        }
    }
    std::ranges::sort(choices, [](const auto& a, const auto& b) { return a.second.compare(b.second, Qt::CaseInsensitive) < 0; });
    return choices;
}

std::optional<PdmFolders::Id> PdmFolders::PlaceForNew(const std::vector<QString>& uses, const std::vector<QString>& open,
                                                      const std::optional<QString>& last) const {
    const auto choices = Choices();
    const auto find = [&](const QString& path) -> std::optional<Id> {
        if (path.isEmpty()) {
            return Id{0}; // The top of the vault
        }
        const auto at = std::ranges::find_if(choices, [&](const auto& each) { return each.second.compare(path, Qt::CaseInsensitive) == 0; });
        return at == choices.end() ? std::nullopt : std::optional(at->first);
    };
    for (const auto* files : {&uses, &open}) {
        std::set<QString> folders;
        for (const auto& file : *files) {
            folders.insert(file.contains(QLatin1Char('/')) ? file.section(QLatin1Char('/'), 0, -2) : QString());
        }
        if (folders.size() == 1) {
            if (const auto found = find(*folders.begin())) {
                return found;
            }
        }
    }
    return last ? find(*last) : std::nullopt;
}

void PdmFolders::Fill(QTreeWidget& tree, const QString& vault, const std::vector<std::pair<Id, QString>>& more, const Id* current) const {
    const QSignalBlocker quiet(&tree);
    std::set<Id> closed;
    for (QTreeWidgetItemIterator it(&tree); *it; ++it) {
        if (!(*it)->isExpanded()) {
            closed.insert((*it)->data(0, kIdRole).toLongLong());
        }
    }
    tree.clear();
    std::map<Id, QTreeWidgetItem*> items;
    const auto add = [&](QTreeWidgetItem* parent, const QString& text, Id id) {
        auto* item = parent ? new QTreeWidgetItem(parent, {text}) : new QTreeWidgetItem(&tree, {text});
        item->setData(0, kIdRole, QVariant::fromValue(id));
        items[id] = item;
    };
    // Parents can come after their folders.
    const auto addFolders = [&](bool archived) {
        for (bool again = true; again;) {
            again = false;
            for (const auto& folder : folders_) {
                const Id parent = archived && ArchivedWith(folder.id) == folder.id ? kArchive : folder.parent;
                if (folder.archived == archived && !items.contains(folder.id) && items.contains(parent)) {
                    add(items[parent], parent == kArchive ? Path(folder.id) : QString::fromStdString(folder.name), folder.id);
                    again = true;
                }
            }
        }
    };
    add(nullptr, vault, 0);
    addFolders(false);
    add(nullptr, tr("Checked Out"), kCheckedOut);
    add(nullptr, tr("Deleted Files"), kDeleted);
    if (std::ranges::any_of(folders_, &services::pdm::FolderInfo::archived)) {
        const bool isNew = !tree.property("hasArchive").toBool();
        add(nullptr, tr("Archive"), kArchive);
        items[kArchive]->setFlags(Qt::ItemIsEnabled); // It has no files of its own.
        addFolders(true);
        items[kArchive]->sortChildren(0, Qt::AscendingOrder);
        if (isNew) {
            closed.insert(kArchive);
        }
    }
    tree.setProperty("hasArchive", items.contains(kArchive));
    for (const auto& [line, text] : more) {
        add(nullptr, text, line);
    }
    items[0]->sortChildren(0, Qt::AscendingOrder);
    for (const auto& [id, item] : items) {
        item->setExpanded(!closed.contains(id) || item->childCount() == 0);
    }
    if (current) {
        tree.setCurrentItem(items[*current]);
    }
}

} // namespace spark3d::ui::desktop
