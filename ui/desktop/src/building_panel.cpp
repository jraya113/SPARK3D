#include "building_panel.hpp"

#include "building_forms.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/bim/building_edit.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QShortcut>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <map>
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
    empty_ = new QLabel(tr("No building yet. New Building starts one, and Open Building reads IFC and DXF files."), this);
    empty_->setObjectName(QStringLiteral("buildingEmpty"));
    empty_->setWordWrap(true);
    layout->addWidget(empty_);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("buildingTree"));
    tree_->setHeaderHidden(true);
    tree_->setExpandsOnDoubleClick(false);
    layout->addWidget(tree_, 1);

    connect(edit_, &QToolButton::clicked, this, &BuildingPanel::EditWanted);
    connect(copy_, &QToolButton::clicked, this, &BuildingPanel::CopyWanted);
    connect(remove_, &QToolButton::clicked, this, &BuildingPanel::DeleteWanted);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, &BuildingPanel::EditWanted);
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this]() {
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

void BuildingPanel::Show(const bim::IfcDocument* building, const std::set<std::string>& hiddenLevels) {
    const std::string before = Current();
    std::set<QString> closed;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        if (const auto* item = tree_->topLevelItem(i); !item->isExpanded()) {
            closed.insert(item->data(0, kId).toString());
        }
    }
    const QSignalBlocker quiet(tree_);
    tree_->clear();
    empty_->setVisible(!building);
    tree_->setVisible(building != nullptr);
    if (building) {
        std::map<std::string, QTreeWidgetItem*> levels;
        for (const auto& level : building->Levels()) {
            auto* item = new QTreeWidgetItem(tree_, {QString::fromStdString(level.name)});
            item->setData(0, kId, QString::fromStdString(level.globalId));
            item->setData(0, kIsLevel, true);
            item->setCheckState(0, hiddenLevels.contains(level.globalId) ? Qt::Unchecked : Qt::Checked);
            levels[level.globalId] = item;
        }
        QTreeWidgetItem* others = nullptr;
        for (const auto& part : building->Elements()) {
            auto at = levels.find(part.levelGlobalId);
            if (at == levels.end() && !others) {
                others = new QTreeWidgetItem(tree_, {tr("Without a level")});
            }
            auto* item = new QTreeWidgetItem(at == levels.end() ? others : at->second, {QString::fromStdString(part.name)});
            item->setData(0, kId, QString::fromStdString(part.globalId));
            item->setToolTip(0, BuildingForms::Tr(bim::KindName(part.type)));
        }
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            auto* item = tree_->topLevelItem(i);
            item->setExpanded(!closed.contains(item->data(0, kId).toString()));
        }
    }
    Select(before);
}

void BuildingPanel::Select(const std::string& id) {
    const QSignalBlocker quiet(tree_);
    const QString wanted = QString::fromStdString(id);
    QTreeWidgetItem* found = nullptr;
    for (QTreeWidgetItemIterator it(tree_); !id.empty() && *it && !found; ++it) {
        if ((*it)->data(0, kId).toString() == wanted) {
            found = *it;
        }
    }
    tree_->setCurrentItem(found);
    if (found) {
        tree_->scrollToItem(found);
    }
    UpdateButtons();
}

std::string BuildingPanel::Current() const {
    const auto* item = tree_->currentItem();
    return item ? item->data(0, kId).toString().toStdString() : std::string();
}

void BuildingPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // A dock does not ask how high a text gets when it wraps, so another panel below it would cut the text off.
    const auto edges = layout()->contentsMargins();
    empty_->setMinimumHeight(empty_->heightForWidth(width() - edges.left() - edges.right()));
}

void BuildingPanel::UpdateButtons() {
    const auto* item = tree_->currentItem();
    const bool has = item && !item->data(0, kId).toString().isEmpty();
    edit_->setEnabled(has);
    remove_->setEnabled(has);
    copy_->setEnabled(has && !item->data(0, kIsLevel).toBool());
}

} // namespace spark3d::ui::desktop
