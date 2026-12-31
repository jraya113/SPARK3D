#include "building_panel.hpp"

#include "building_forms.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_details.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QShortcut>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;
constexpr int kIsLevel = Qt::UserRole + 1;

} // namespace

BuildingPanel::BuildingPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("buildingPanel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* bar = new QHBoxLayout;
    const auto add = [&](const char* name, const QString& tip, const char* icon) {
        auto* button = new QToolButton(this);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setAutoRaise(true);
        SetThemedIcon(button, QString::fromLatin1(icon), 20);
        bar->addWidget(button);
        return button;
    };
    edit_ = add("buildingEdit", tr("Edit"), "edit-feature");
    copy_ = add("buildingCopy", tr("Copy"), "copy-object");
    remove_ = add("buildingDelete", tr("Delete"), "delete");
    bar->addStretch();
    layout->addLayout(bar);
    empty_ = new QLabel(tr("No building yet. New Building starts one, and Open Building reads IFC files and floor plans."), this);
    empty_->setObjectName(QStringLiteral("buildingEmpty"));
    empty_->setWordWrap(true);
    layout->addWidget(empty_);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("buildingTree"));
    tree_->setHeaderHidden(true);
    tree_->setExpandsOnDoubleClick(false);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(tree_, 1);

    connect(edit_, &QToolButton::clicked, this, &BuildingPanel::EditWanted);
    connect(copy_, &QToolButton::clicked, this, &BuildingPanel::CopyWanted);
    connect(remove_, &QToolButton::clicked, this, &BuildingPanel::DeleteWanted);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, &BuildingPanel::EditWanted);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this]() {
        UpdateButtons();
        emit Selected(Current());
    });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](const QTreeWidgetItem* item) {
        if (item->data(0, kIsLevel).toBool()) {
            emit LevelShown(item->data(0, kId).toString().toStdString(), item->checkState(0) == Qt::Checked);
        }
    });
    auto* remove = new QShortcut(QKeySequence::Delete, tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(remove, &QShortcut::activated, this, &BuildingPanel::DeleteWanted);
    Show(nullptr, {});
}

void BuildingPanel::ShowLevels(const bim::IfcDocument& building) {
    std::set<QString> closed;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        if (const auto* item = tree_->topLevelItem(i); !item->isExpanded()) {
            closed.insert(item->data(0, kId).toString());
        }
    }
    tree_->clear();
    parts_.clear();
    details_.clear();
    levels_ = building.Levels();
    for (const auto& level : levels_) {
        auto* item = new QTreeWidgetItem(tree_, {QString::fromStdString(level.name)});
        item->setData(0, kId, QString::fromStdString(level.globalId));
        item->setData(0, kIsLevel, true);
        item->setExpanded(!closed.contains(item->data(0, kId).toString()));
    }
    auto* others = new QTreeWidgetItem(tree_, {tr("Without a level")});
    others->setExpanded(!closed.contains(QString()));
}

std::vector<BuildingPanel::Detail> BuildingPanel::DetailsOf(const bim::IfcDocument& building) {
    std::unordered_map<std::string_view, const bim::IfcElement*> hosts;
    for (const auto& part : building.Elements()) {
        if (!bim::IsDetail(part)) {
            hosts[part.globalId] = &part;
        }
    }
    std::vector<Detail> out;
    for (const auto& part : building.Elements()) {
        if (const auto host = bim::IsDetail(part) ? hosts.find(part.hostGlobalId) : hosts.end(); host != hosts.end()) {
            out.push_back({part.hostGlobalId, part.globalId, part.name, host->second->levelGlobalId});
        }
    }
    return out;
}

void BuildingPanel::DropDetails() {
    for (const auto& each : details_) {
        if (const auto known = parts_.find(each.id); known != parts_.end()) {
            delete known->second.item;
            parts_.erase(known);
        }
    }
    details_.clear();
}

void BuildingPanel::ShowDetails(std::vector<Detail> details) {
    details_ = std::move(details);
    for (const auto& each : details_) {
        const auto host = parts_.find(each.host);
        auto* above = host == parts_.end() ? nullptr : host->second.item;
        auto& known = parts_[each.id];
        if (above && !known.item) {
            known = {new QTreeWidgetItem(above, {QString::fromStdString(each.name)}), 0, each.name};
            known.item->setData(0, kId, QString::fromStdString(each.id));
        }
    }
}

void BuildingPanel::Show(const bim::IfcDocument* building, const std::set<std::string>& hiddenLevels) {
    const auto before = Current();
    const QSignalBlocker quiet(tree_);
    empty_->setVisible(!building);
    tree_->setVisible(building != nullptr);
    if (!building) {
        tree_->clear();
        parts_.clear();
        details_.clear();
        levels_.clear();
        Select({});
        return;
    }
    if (building->Levels() != levels_ || tree_->topLevelItemCount() == 0) {
        ShowLevels(*building);
    }
    std::unordered_map<std::string_view, int> rows;
    for (std::size_t i = 0; i < levels_.size(); ++i) {
        rows[levels_[i].globalId] = static_cast<int>(i);
        tree_->topLevelItem(static_cast<int>(i))->setCheckState(0, hiddenLevels.contains(levels_[i].globalId) ? Qt::Unchecked : Qt::Checked);
    }
    const auto details = DetailsOf(*building);
    if (details != details_) {
        DropDetails(); // Before their hosts go, which would take them along.
    }
    std::unordered_set<std::string_view> below;
    for (const auto& each : details) {
        below.insert(each.id);
    }
    // Only the parts that changed get another row. A large building has thousands of them.
    std::unordered_set<std::string_view> there;
    for (const auto& part : building->Elements()) {
        there.insert(part.globalId);
    }
    for (auto at = parts_.begin(); at != parts_.end();) {
        if (there.contains(at->first)) {
            ++at;
        } else {
            delete at->second.item;
            at = parts_.erase(at);
        }
    }
    std::vector<int> next(levels_.size() + 1, 0);
    for (const auto& part : building->Elements()) {
        if (below.contains(part.globalId)) {
            continue;
        }
        const auto level = rows.find(part.levelGlobalId);
        const int row = level == rows.end() ? static_cast<int>(levels_.size()) : level->second;
        const int place = next[static_cast<std::size_t>(row)]++;
        auto& known = parts_[part.globalId];
        if (known.item && known.row != row) {
            delete known.item;
            known = {};
        }
        if (!known.item) {
            known = {new QTreeWidgetItem({QString::fromStdString(part.name)}), row, part.name};
            known.item->setData(0, kId, QString::fromStdString(part.globalId));
            known.item->setToolTip(0, BuildingForms::Tr(bim::KindName(part.type)));
            tree_->topLevelItem(row)->insertChild(place, known.item);
        } else if (known.name != part.name) {
            known.name = part.name;
            known.item->setText(0, QString::fromStdString(part.name));
        }
    }
    if (details_.empty()) {
        ShowDetails(details); // Else they are still right.
    }
    tree_->topLevelItem(static_cast<int>(levels_.size()))->setHidden(next.back() == 0);
    Select(before);
}

QTreeWidgetItem* BuildingPanel::ItemOf(const std::string& id) const {
    if (const auto part = parts_.find(id); part != parts_.end()) {
        return part->second.item;
    }
    const auto level = std::find_if(levels_.begin(), levels_.end(), [&](const auto& each) { return each.globalId == id; });
    return level == levels_.end() ? nullptr : tree_->topLevelItem(static_cast<int>(level - levels_.begin()));
}

void BuildingPanel::Select(const std::vector<std::string>& ids) {
    const QSignalBlocker quiet(tree_);
    tree_->clearSelection();
    tree_->setCurrentItem(ids.empty() ? nullptr : ItemOf(ids.back()), 0, QItemSelectionModel::NoUpdate);
    for (const auto& id : ids) {
        if (auto* item = ItemOf(id)) {
            item->setSelected(true);
        }
    }
    if (auto* last = tree_->currentItem()) {
        tree_->scrollToItem(last);
    }
    UpdateButtons();
}

std::vector<std::string> BuildingPanel::Current() const {
    std::vector<std::string> ids;
    for (const auto* item : tree_->selectedItems()) {
        if (const auto id = item->data(0, kId).toString(); !id.isEmpty()) {
            ids.push_back(id.toStdString());
        }
    }
    return ids;
}

void BuildingPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // A dock does not ask how high a text gets when it wraps, so another panel below it would cut the text off.
    const auto edges = layout()->contentsMargins();
    empty_->setMinimumHeight(empty_->heightForWidth(width() - edges.left() - edges.right()));
}

void BuildingPanel::UpdateButtons() {
    const auto items = tree_->selectedItems();
    const auto isPart = [](const QTreeWidgetItem* item) { return !item->data(0, kId).toString().isEmpty() && !item->data(0, kIsLevel).toBool(); };
    const bool hasParts = std::any_of(items.begin(), items.end(), isPart);
    const bool has = hasParts || std::any_of(items.begin(), items.end(), [](const auto* item) { return item->data(0, kIsLevel).toBool(); });
    edit_->setEnabled(has);
    remove_->setEnabled(has);
    copy_->setEnabled(hasParts);
}

} // namespace spark3d::ui::desktop
