#include "pdm_folders.hpp"

#include <QSignalBlocker>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <map>
#include <set>

namespace spark3d::ui::desktop {

const services::pdm::FolderInfo* PdmFolders::Find(Id folder) const {
    const auto found = std::ranges::find(folders_, folder, &services::pdm::FolderInfo::id);
    return found == folders_.end() ? nullptr : &*found;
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
        choices.emplace_back(folder.id, Path(folder.id));
    }
    std::ranges::sort(choices, [](const auto& a, const auto& b) { return a.second.compare(b.second, Qt::CaseInsensitive) < 0; });
    return choices;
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
    add(nullptr, vault, 0);
    // Parents can come after their folders.
    for (bool again = true; again;) {
        again = false;
        for (const auto& folder : folders_) {
            if (!items.contains(folder.id) && items.contains(folder.parent)) {
                add(items[folder.parent], QString::fromStdString(folder.name), folder.id);
                again = true;
            }
        }
    }
    add(nullptr, tr("Checked Out"), kCheckedOut);
    add(nullptr, tr("Deleted Files"), kDeleted);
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
