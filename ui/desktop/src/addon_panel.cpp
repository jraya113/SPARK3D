#include "addon_panel.hpp"

#include "plugin_panel.hpp"
#include "spark3d/services/plugins/plugin.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using services::plugins::FieldKind;

constexpr int kDecimals = 3;
constexpr int kLeastWidth = 260;
constexpr qsizetype kMostItems = 200;
constexpr qsizetype kMostColumns = 100;
constexpr qsizetype kMostCells = 200'000;

std::runtime_error Wrong(const QString& reason) {
    return std::runtime_error(reason.toStdString());
}

QTableWidgetItem* Cell(const QJsonValue& value) {
    auto* cell = new QTableWidgetItem(value.isDouble() ? QString::number(value.toDouble(), 'g', 10) : value.toString());
    if (value.isDouble()) {
        cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return cell;
}

/// The same place in the new table, as far as it has one
void KeepPlace(const QTableWidget& old, QTableWidget& fresh) {
    if (old.columnCount() == 0 || fresh.columnCount() == 0) {
        return;
    }
    if (const int row = old.currentRow(); row >= 0 && row < fresh.rowCount()) {
        fresh.setCurrentCell(row, 0);
    }
    fresh.verticalScrollBar()->setValue(old.verticalScrollBar()->value());
}

} // namespace

AddonPanel::AddonPanel(FormulaReader evaluator, document::LengthUnit unit, QWidget* parent)
    : QWidget(parent),
      evaluator_(std::move(evaluator)),
      unit_(unit) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    setMinimumWidth(kLeastWidth); // The panel gets its place before its items.
    auto* scroll = new QScrollArea(this); // So that many items do not make the whole window higher
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    page_ = new QWidget;
    scroll->setWidget(page_);
    layout->addWidget(scroll);
    grid_ = new QGridLayout(page_);
    grid_->setColumnStretch(1, 1);
}

QString AddonPanel::Show(const QJsonArray& items) {
    if (items.size() > kMostItems) {
        return tr("A panel can have %1 items at most").arg(kMostItems);
    }
    std::vector<Row> fresh;
    std::vector<bool> stays(rows_.size(), false);
    const auto discard = [](const Row& row) { // Later, because a button may be what led here
        for (auto* widget : {row.label, row.widget}) {
            if (widget) {
                widget->hide();
                widget->deleteLater();
            }
        }
    };
    std::vector<std::size_t> made;
    try {
        for (const auto& each : items) {
            const auto item = each.toObject();
            std::size_t old = 0;
            while (old < rows_.size() && (stays[old] || rows_[old].item != item)) {
                ++old;
            }
            if (old < rows_.size()) {
                stays[old] = true;
                fresh.push_back(rows_[old]);
            } else {
                fresh.push_back(Made(item));
                made.push_back(fresh.size() - 1);
            }
            const auto& name = fresh.back().name;
            if (!name.isEmpty() && std::any_of(fresh.begin(), fresh.end() - 1, [&](const Row& row) { return row.name == name; })) {
                throw Wrong(tr("A panel has two items called %1").arg(name));
            }
        }
    } catch (const std::runtime_error& problem) {
        for (const std::size_t each : made) {
            discard(fresh[each]);
        }
        return QString::fromStdString(problem.what());
    }
    const auto old = std::exchange(rows_, std::move(fresh));
    Place();
    for (std::size_t i = 0; i < old.size(); ++i) {
        if (stays[i]) {
            continue;
        }
        if (const auto* table = qobject_cast<QTableWidget*>(old[i].widget)) {
            const auto same = std::find_if(rows_.begin(), rows_.end(), [&](const Row& row) { return row.name == old[i].name; });
            if (auto* newer = same == rows_.end() ? nullptr : qobject_cast<QTableWidget*>(same->widget)) {
                KeepPlace(*table, *newer);
            }
        }
        discard(old[i]);
    }
    return {};
}

void AddonPanel::Place() {
    while (auto* item = grid_->takeAt(0)) {
        delete item; // Not the widget in it
    }
    for (int row = 0; row < grid_->rowCount(); ++row) {
        grid_->setRowStretch(row, 0);
    }
    bool hasTable = false;
    int at = 0;
    for (const auto& row : rows_) {
        if (row.label) {
            grid_->addWidget(row.label, at, 0);
            grid_->addWidget(row.widget, at, 1);
        } else {
            grid_->addWidget(row.widget, at, 0, 1, 2);
        }
        const bool isTable = qobject_cast<QTableWidget*>(row.widget) != nullptr;
        grid_->setRowStretch(at, isTable ? 1 : 0);
        hasTable |= isTable;
        ++at;
    }
    grid_->setRowStretch(at, hasTable ? 0 : 1); // Otherwise the items would spread over the whole height.
}

AddonPanel::Row AddonPanel::Made(const QJsonObject& item) {
    const QString kind = item["kind"].toString();
    Row row;
    if (kind == QLatin1String("note")) {
        auto* note = new QLabel(item["text"].toString(), page_);
        note->setTextFormat(Qt::PlainText);
        note->setWordWrap(true);
        note->setTextInteractionFlags(Qt::TextSelectableByMouse);
        row.widget = note;
    } else if (kind == QLatin1String("button")) {
        row.name = item["name"].toString();
        if (row.name.isEmpty()) {
            throw Wrong(tr("A button has no \"name\""));
        }
        auto* button = new QPushButton(item["label"].toString(row.name).replace(QLatin1Char('&'), QLatin1String("&&")), page_);
        connect(button, &QPushButton::clicked, this, [this, name = row.name]() { emit Pressed(name, Values()); });
        row.widget = button;
    } else {
        row = kind == QLatin1String("table") ? MadeTable(item) : MadeField(item);
    }
    row.item = item;
    if (!row.name.isEmpty()) {
        row.widget->setObjectName(QStringLiteral("panel_") + row.name);
    }
    return row;
}

AddonPanel::Row AddonPanel::MadeTable(const QJsonObject& item) {
    Row row;
    row.name = item["name"].toString();
    const auto columns = item["columns"].toArray();
    const auto lines = item["rows"].toArray();
    if (row.name.isEmpty() || columns.isEmpty()) {
        throw Wrong(tr("A table needs a \"name\" and \"columns\""));
    }
    if (columns.size() > kMostColumns || columns.size() * lines.size() > kMostCells) {
        throw Wrong(tr("The table %1 is too large. It can have %2 columns and %3 cells").arg(row.name).arg(kMostColumns).arg(kMostCells));
    }
    auto* table = new QTableWidget(static_cast<int>(lines.size()), static_cast<int>(columns.size()), page_);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    for (int column = 0; column < table->columnCount(); ++column) {
        table->setHorizontalHeaderItem(column, new QTableWidgetItem(columns[column].toString()));
    }
    for (int line = 0; line < table->rowCount(); ++line) {
        const auto cells = lines[line].toArray();
        for (int column = 0; column < table->columnCount(); ++column) {
            table->setItem(line, column, Cell(cells.at(column)));
        }
    }
    table->resizeColumnsToContents();
    row.widget = table;
    row.value = [table]() { return table->currentRow() < 0 ? QJsonValue() : QJsonValue(table->currentRow()); };
    return row;
}

AddonPanel::Row AddonPanel::MadeField(const QJsonObject& item) {
    const auto read = services::plugins::ReadFields(QJsonDocument(QJsonArray{item}).toJson(QJsonDocument::Compact).toStdString());
    if (!read) {
        throw std::runtime_error(read.error);
    }
    const auto& field = read.value.front();
    Row row;
    row.name = QString::fromStdString(field.name);
    const QString label = PlainText(field.label);
    if (field.kind == FieldKind::Pick) {
        throw Wrong(tr("A panel cannot have a field of the kind \"pick\". Use document.selection, or ui.ask"));
    }
    if (field.kind == FieldKind::YesNo) {
        auto* check = new QCheckBox(QString(label).replace(QLatin1Char('&'), QLatin1String("&&")), page_);
        check->setChecked(field.value != 0.0);
        row.widget = check;
        row.value = [check]() { return QJsonValue(check->isChecked()); };
        return row;
    }
    if (field.kind == FieldKind::Choice) {
        auto* choice = new QComboBox(page_);
        for (const auto& each : field.choices) {
            choice->addItem(QString::fromStdString(each));
        }
        choice->setCurrentIndex(static_cast<int>(field.value));
        row.widget = choice;
        row.value = [choice]() { return QJsonValue(choice->currentText()); };
    } else if (field.kind == FieldKind::Text) {
        auto* text = new QLineEdit(QString::fromStdString(field.text), page_);
        row.widget = text;
        row.value = [text]() { return QJsonValue(text->text()); };
    } else {
        auto* box = new ValueBox(evaluator_, page_);
        box->setDecimals(field.kind == FieldKind::Count ? 0 : kDecimals);
        if (field.kind == FieldKind::Length) {
            box->ShowAsLength(unit_);
        }
        box->setRange(field.min, field.max);
        box->setValue(field.value);
        if (field.kind == FieldKind::Angle) {
            box->setSuffix(QStringLiteral(" deg"));
        }
        row.widget = box;
        row.value = [box]() { return QJsonValue(box->value()); };
    }
    row.label = new QLabel(label + QLatin1Char(':'), page_);
    return row;
}

QJsonObject AddonPanel::Values() const {
    QJsonObject out;
    for (const auto& row : rows_) {
        if (row.value) {
            out[row.name] = row.value();
        }
    }
    return out;
}

void AddonPanel::SetUnit(document::LengthUnit unit) {
    if (std::exchange(unit_, unit) == unit) {
        return;
    }
    for (const auto& row : rows_) {
        if (auto* box = qobject_cast<ValueBox*>(row.widget); box && box->IsLength()) {
            box->ShowAsLength(unit);
            box->setDecimals(unit == document::LengthUnit::Inch ? box->decimals() : kDecimals);
        }
    }
}

} // namespace spark3d::ui::desktop
