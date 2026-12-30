#include "machining_panel.hpp"

#include "machining_forms.hpp"
#include "ribbon_builder.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QShortcut>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <array>

namespace spark3d::ui::desktop {

using machining::MachineKind;
using Kind = MachiningRow::Kind;

namespace {

constexpr int kKind = Qt::UserRole;
constexpr int kIsFlat = Qt::UserRole + 1;
constexpr int kSetup = Qt::UserRole + 2;
constexpr int kOperation = Qt::UserRole + 3;

} // namespace

MachiningPanel::MachiningPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("machiningPanel"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* bar = new QHBoxLayout;
    const auto add = [&](const char* name, const QString& tip, const char* icon) {
        auto* button = new QToolButton(this);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setAutoRaise(true);
        if (icon) {
            SetThemedIcon(button, QString::fromLatin1(icon), 20);
        }
        bar->addWidget(button);
        return button;
    };
    edit_ = add("camEdit", tr("Edit"), "edit-feature");
    copy_ = add("camCopy", tr("Copy this setup"), "copy-object");
    up_ = add("camUp", tr("Earlier"), nullptr);
    up_->setArrowType(Qt::UpArrow);
    down_ = add("camDown", tr("Later"), nullptr);
    down_->setArrowType(Qt::DownArrow);
    remove_ = add("camDelete", tr("Delete"), "delete");
    bar->addStretch();
    layout->addLayout(bar);
    empty_ = new QLabel(tr("No setups yet. Select a body, then choose Milling Setup or Cut Sheets in the ribbon."), this);
    empty_->setObjectName(QStringLiteral("camEmpty"));
    empty_->setWordWrap(true);
    layout->addWidget(empty_);
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("camTree"));
    tree_->setHeaderHidden(true);
    tree_->setExpandsOnDoubleClick(false);
    layout->addWidget(tree_, 1);

    connect(edit_, &QToolButton::clicked, this, [this]() { emit EditWanted(Current()); });
    connect(copy_, &QToolButton::clicked, this, [this]() { emit CopyWanted(Current()); });
    connect(up_, &QToolButton::clicked, this, [this]() { emit MoveWanted(Current(), -1); });
    connect(down_, &QToolButton::clicked, this, [this]() { emit MoveWanted(Current(), 1); });
    connect(remove_, &QToolButton::clicked, this, [this]() { emit DeleteWanted(Current()); });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](const QTreeWidgetItem* item) { emit EditWanted(RowOf(item)); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, &MachiningPanel::UpdateButtons);
    connect(tree_, &QTreeWidget::itemChanged, this, [this](const QTreeWidgetItem* item) {
        const auto row = RowOf(item);
        if (row.kind != Kind::Operation) {
            return;
        }
        // The model changes, which fills the tree again, so it comes after the click. The item may be gone by then.
        const bool isActive = item->checkState(0) == Qt::Checked;
        QMetaObject::invokeMethod(this, [this, row, isActive]() { emit ActiveChanged(row, isActive); }, Qt::QueuedConnection);
    });
    auto* key = new QShortcut(QKeySequence::Delete, tree_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(key, &QShortcut::activated, this, [this]() {
        if (remove_->isEnabled()) {
            emit DeleteWanted(Current());
        }
    });
    UpdateButtons();
}

MachiningRow MachiningPanel::RowOf(const QTreeWidgetItem* item) {
    if (!item) {
        return {};
    }
    return {static_cast<Kind>(item->data(0, kKind).toInt()), item->data(0, kIsFlat).toBool(), item->data(0, kSetup).toInt(), item->data(0, kOperation).toInt()};
}

QTreeWidgetItem* MachiningPanel::AddRow(QTreeWidgetItem* parent, const QString& text, const MachiningRow& row) {
    auto* item = parent ? new QTreeWidgetItem(parent, {text}) : new QTreeWidgetItem(tree_, {text});
    item->setData(0, kKind, static_cast<int>(row.kind));
    item->setData(0, kIsFlat, row.isFlat);
    item->setData(0, kSetup, row.setup);
    item->setData(0, kOperation, row.operation);
    item->setToolTip(0, text);
    return item;
}

void MachiningPanel::AddMill(const machining::MillSetup& setup, int index, document::LengthUnit unit, const std::function<QString(const std::string&)>& nameOf) {
    const QString name = setup.name.empty() ? tr("Milling %1").arg(index + 1) : QString::fromStdString(setup.name);
    auto* top = AddRow(nullptr, tr("%1: %2, %3").arg(name, nameOf(setup.bodyId), MachiningForms::NameOf(setup.side)), {Kind::Setup, false, index, -1});
    const QString machine = setup.machine.name.empty() ? MachiningForms::NameOf(setup.machine.controller) : QString::fromStdString(setup.machine.name);
    AddRow(top, tr("Machine: %1").arg(machine), {Kind::Machine, false, index, -1});
    AddRow(top, tr("Tools: %1").arg(setup.tools.size()), {Kind::Tools, false, index, -1});
    for (std::size_t i = 0; i < setup.operations.size(); ++i) {
        const auto& operation = setup.operations[i];
        QString tool = tr("tool %1 is missing").arg(operation.tool);
        for (const auto& each : setup.tools) {
            if (each.number == operation.tool) {
                tool = MachiningForms::NameOf(each, unit);
            }
        }
        auto* row = AddRow(top, QStringLiteral("%1, %2").arg(MachiningForms::NameOf(operation.kind), tool), {Kind::Operation, false, index, static_cast<int>(i)});
        row->setCheckState(0, operation.active ? Qt::Checked : Qt::Unchecked);
    }
}

void MachiningPanel::AddFlat(const machining::FlatSetup& setup, int index, document::LengthUnit unit) {
    const QString name = setup.name.empty() ? tr("Sheets %1").arg(index + 1) : QString::fromStdString(setup.name);
    qint64 count = 0; // A damaged file can have any numbers
    for (const auto& item : setup.items) {
        count += item.quantity;
    }
    auto* top = AddRow(nullptr, tr("%1: parts: %2").arg(name).arg(count), {Kind::Setup, true, index, -1});
    const std::array kinds{tr("Router"), tr("Laser"), tr("Plasma")};
    const QString machine = setup.machine.name.empty() ? MachiningForms::NameOf(setup.machine.controller) : QString::fromStdString(setup.machine.name);
    AddRow(top, tr("%1: %2").arg(kinds[static_cast<std::size_t>(setup.machine.kind)], machine), {Kind::Machine, true, index, -1});
    const double width = setup.process.Width(setup.machine.kind) / document::MillimetersIn(unit);
    AddRow(top, tr("Cutting: %1 %2 wide").arg(QString::number(width, 'g', 4), QLatin1String(document::SymbolOf(unit))), {Kind::Cutting, true, index, -1});
}

void MachiningPanel::Show(const machining::MachiningPlan& plan, document::LengthUnit unit, const std::function<QString(const std::string&)>& nameOf) {
    const auto before = RowOf(tree_->currentItem());
    const QSignalBlocker quiet(tree_);
    tree_->clear();
    for (std::size_t i = 0; i < plan.mill.size(); ++i) {
        AddMill(plan.mill[i], static_cast<int>(i), unit, nameOf);
    }
    for (std::size_t i = 0; i < plan.flat.size(); ++i) {
        AddFlat(plan.flat[i], static_cast<int>(i), unit);
    }
    tree_->expandAll();
    empty_->setVisible(plan.IsEmpty());
    tree_->setVisible(!plan.IsEmpty());
    Select(before);
    UpdateButtons();
}

MachiningRow MachiningPanel::Current() const {
    if (tree_->currentItem()) {
        return RowOf(tree_->currentItem());
    }
    return tree_->topLevelItemCount() > 0 ? RowOf(tree_->topLevelItem(tree_->topLevelItemCount() - 1)) : MachiningRow{};
}

void MachiningPanel::Select(const MachiningRow& row) {
    for (QTreeWidgetItemIterator at(tree_); *at; ++at) {
        if (RowOf(*at) == row) {
            tree_->setCurrentItem(*at);
            return;
        }
    }
}

void MachiningPanel::UpdateButtons() {
    const auto row = Current();
    const auto* item = tree_->currentItem();
    const bool canMove = item && (row.kind == Kind::Setup || row.kind == Kind::Operation);
    const auto isLike = [&](const QTreeWidgetItem* other) {
        const auto next = RowOf(other);
        return next.kind == row.kind && next.isFlat == row.isFlat;
    };
    edit_->setEnabled(row.kind != Kind::None);
    copy_->setEnabled(row.kind != Kind::None);
    remove_->setEnabled(row.kind == Kind::Setup || row.kind == Kind::Operation);
    const QTreeWidgetItem* above = nullptr;
    const QTreeWidgetItem* below = nullptr;
    if (canMove) {
        const auto* list = item->parent() ? item->parent() : tree_->invisibleRootItem();
        const int at = list->indexOfChild(tree_->currentItem());
        above = list->child(at - 1);
        below = list->child(at + 1);
    }
    up_->setEnabled(above && isLike(above));
    down_->setEnabled(below && isLike(below));
}

} // namespace spark3d::ui::desktop
