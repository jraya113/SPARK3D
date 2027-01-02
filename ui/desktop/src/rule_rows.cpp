#include "rule_rows.hpp"

#include "spark3d/mbd/rule_table.hpp"
#include "value_box.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QHeaderView>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>

namespace spark3d::ui::desktop {

using mbd::AnnotationRule;
using mbd::RuleTarget;
using mbd::RuleWrites;

namespace {

enum Column { TargetColumn,
              FromColumn,
              ToColumn,
              WritesColumn,
              ValueColumn,
              ColumnCount };

/// In the order of RuleTarget
QStringList TargetNames() {
    QStringList out;
    for (int i = 0; i <= static_cast<int>(RuleTarget::FlatFaces); ++i) {
        out << QString::fromStdString(mbd::NameOf(static_cast<RuleTarget>(i)));
    }
    return out;
}

QStringList UsualValues(RuleWrites writes) {
    switch (writes) {
    case RuleWrites::Size:
    case RuleWrites::HoleCallout: return {QString(), QStringLiteral("H7"), QStringLiteral("H13"), QStringLiteral("+0.2/0"), QStringLiteral("±0.1"), QStringLiteral("exact")};
    case RuleWrites::Position: return {QString::fromLatin1(mbd::kByScrew), QStringLiteral("0.1"), QStringLiteral("0.2"), QStringLiteral("0.3(M)")};
    case RuleWrites::Texture: return {QStringLiteral("Ra 0.8"), QStringLiteral("Ra 1.6"), QStringLiteral("Ra 3.2"), QStringLiteral("Ra 6.3")};
    default: return {QStringLiteral("0.05"), QStringLiteral("0.1"), QStringLiteral("0.2"), QStringLiteral("0.4")};
    }
}

QDoubleSpinBox* MakeRange(double value, const QString& none, const QString& name, QWidget* parent) {
    auto* box = new ValueBox({}, parent);
    box->setObjectName(name);
    box->setDecimals(4);
    box->setRange(0.0, 100000.0);
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
    box->setSpecialValueText(none);
    box->setValue(value);
    return box;
}

} // namespace

RuleRows::RuleRows(QWidget* parent) : QTableWidget(0, ColumnCount, parent) {
    setHorizontalHeaderLabels({tr("For"), tr("More than"), tr("Up to"), tr("Write"), tr("Value")});
    horizontalHeaderItem(FromColumn)->setToolTip(tr("The diameter of holes and round faces, the longest side of flat faces, and the distance of outer sizes"));
    horizontalHeaderItem(ValueColumn)->setToolTip(tr("Sizes: H7, +0.2/0, ±0.1, exact, or nothing for the general tolerance. Tolerances: 0.1, 0.1(M), or \"by screw\" for a position"));
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    for (const auto column : {FromColumn, ToColumn}) {
        horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
        setColumnWidth(column, 90);
    }
}

void RuleRows::Show(const std::vector<AnnotationRule>& rules, bool canChange) {
    setRowCount(0);
    for (const auto& rule : rules) {
        AddRow(rowCount(), rule);
    }
    for (int row = 0; row < rowCount(); ++row) {
        for (int column = 0; column < ColumnCount; ++column) {
            cellWidget(row, column)->setEnabled(canChange);
        }
    }
}

std::vector<AnnotationRule> RuleRows::Rules() const {
    std::vector<AnnotationRule> out;
    for (int row = 0; row < rowCount(); ++row) {
        out.push_back(RuleAt(row));
    }
    return out;
}

void RuleRows::AddRow(int row, const AnnotationRule& rule) {
    insertRow(row);
    auto* target = new QComboBox(this);
    target->setObjectName(QStringLiteral("target"));
    target->addItems(TargetNames());
    target->setCurrentIndex(static_cast<int>(rule.target));
    setCellWidget(row, TargetColumn, target);
    setCellWidget(row, FromColumn, MakeRange(rule.from, tr("any"), QStringLiteral("from"), this));
    setCellWidget(row, ToColumn, MakeRange(rule.to, tr("any"), QStringLiteral("to"), this));
    auto* writes = new QComboBox(this);
    writes->setObjectName(QStringLiteral("writes"));
    setCellWidget(row, WritesColumn, writes);
    auto* value = new QComboBox(this);
    value->setObjectName(QStringLiteral("value"));
    value->setEditable(true);
    value->setInsertPolicy(QComboBox::NoInsert);
    value->lineEdit()->setPlaceholderText(tr("general tolerance"));
    setCellWidget(row, ValueColumn, value);
    for (int column = 0; column < ColumnCount; ++column) {
        cellWidget(row, column)->installEventFilter(this);
    }
    FillWrites(row, rule.writes);
    FillValues(row, QString::fromStdString(rule.value));
    connect(target, &QComboBox::currentIndexChanged, this, [this, target]() {
        const int at = RowOf(target);
        const auto before = RuleAt(at);
        FillWrites(at, before.writes);
        if (RuleAt(at).writes != before.writes) {
            FillValues(at, UsualValues(RuleAt(at).writes).first());
        }
    });
    connect(writes, &QComboBox::currentIndexChanged, this, [this, writes]() { FillValues(RowOf(writes), UsualValues(RuleAt(RowOf(writes)).writes).first()); });
}

/// What the target of the row can have
void RuleRows::FillWrites(int row, RuleWrites chosen) {
    auto* box = static_cast<QComboBox*>(cellWidget(row, WritesColumn));
    const auto target = static_cast<RuleTarget>(static_cast<QComboBox*>(cellWidget(row, TargetColumn))->currentIndex());
    const QSignalBlocker quiet(box);
    box->clear();
    for (const auto writes : {RuleWrites::Size, RuleWrites::HoleCallout, RuleWrites::Position, RuleWrites::Form, RuleWrites::Direction, RuleWrites::Runout, RuleWrites::Texture}) {
        if (mbd::CanWrite(target, writes)) {
            box->addItem(QString::fromStdString(mbd::NameOf(target, writes)), static_cast<int>(writes));
        }
    }
    box->setCurrentIndex(std::max(0, box->findData(static_cast<int>(chosen))));
}

void RuleRows::FillValues(int row, const QString& value) {
    auto* box = static_cast<QComboBox*>(cellWidget(row, ValueColumn));
    box->clear();
    box->addItems(UsualValues(RuleAt(row).writes));
    box->setEditText(value);
}

AnnotationRule RuleRows::RuleAt(int row) const {
    AnnotationRule out;
    out.target = static_cast<RuleTarget>(static_cast<QComboBox*>(cellWidget(row, TargetColumn))->currentIndex());
    out.from = static_cast<QDoubleSpinBox*>(cellWidget(row, FromColumn))->value();
    out.to = static_cast<QDoubleSpinBox*>(cellWidget(row, ToColumn))->value();
    out.writes = static_cast<RuleWrites>(static_cast<QComboBox*>(cellWidget(row, WritesColumn))->currentData().toInt());
    out.value = static_cast<QComboBox*>(cellWidget(row, ValueColumn))->currentText().trimmed().toStdString();
    return out;
}

void RuleRows::Add() {
    const int row = currentRow() < 0 ? rowCount() : currentRow() + 1;
    AddRow(row, {});
    selectRow(row);
    scrollTo(model()->index(row, 0));
}

void RuleRows::Remove() {
    if (currentRow() >= 0) {
        removeRow(currentRow());
    }
}

void RuleRows::Move(int by) {
    const int row = currentRow();
    const int to = row + by;
    if (row < 0 || to < 0 || to >= rowCount()) {
        return;
    }
    const auto rule = RuleAt(row);
    removeRow(row);
    AddRow(to, rule);
    selectRow(to);
}

bool RuleRows::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Wheel) {
        event->ignore(); // Goes on to the table
        return true;
    }
    return QTableWidget::eventFilter(watched, event);
}

int RuleRows::RowOf(const QWidget* inside) const {
    for (int row = 0; row < rowCount(); ++row) {
        if (cellWidget(row, TargetColumn) == inside || cellWidget(row, WritesColumn) == inside) {
            return row;
        }
    }
    return 0;
}

} // namespace spark3d::ui::desktop
