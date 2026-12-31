// The Building tab: the lists of parts, doors, rooms, materials and types. What is typed into them changes the building.
#include "building_controller.hpp"

#include "building_table.hpp"
#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/bim/schedules.hpp"
#include "spark3d/bim_engines/cutting_plan.hpp"
#include "spark3d/document/table_file.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTreeWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr std::array kKinds{bim::ScheduleKind::Parts, bim::ScheduleKind::Openings, bim::ScheduleKind::Rooms, bim::ScheduleKind::Materials, bim::ScheduleKind::Types,
                             bim::ScheduleKind::Steel, bim::ScheduleKind::Bars,     bim::ScheduleKind::Runs,  bim::ScheduleKind::Equipment, bim::ScheduleKind::Circuits};

constexpr double kBlade = 3.0; // Millimeters that each cut takes away

QString UnitText(const std::string& unit) {
    if (unit == "m2") {
        return QStringLiteral("m²");
    }
    return unit == "m3" ? QStringLiteral("m³") : unit == "kg CO2e" ? QStringLiteral("kg CO₂e") : QString::fromStdString(unit);
}

QString HeadingOf(const bim::ScheduleColumn& column) {
    const QString name = column.name == "Cost of 1 m3" ? BuildingForms::Tr("Cost of 1 m³") : BuildingForms::Tr(column.name.c_str());
    return column.unit.empty() ? name : QStringLiteral("%1 (%2)").arg(name, UnitText(column.unit));
}

/// Kinds of parts are words of the program, everything else is the user's own text.
QString TextOf(const bim::ScheduleColumn& column, const bim::ScheduleCell& cell) {
    if (!cell.number) {
        const bool isWord = column.name == "Kind" || column.name == "Part";
        return isWord ? BuildingForms::Tr(cell.text.c_str()) : QString::fromStdString(cell.text);
    }
    if (column.unit == "m3") {
        return BuildingForms::VolumeText(*cell.number);
    }
    const int decimals = column.unit.starts_with("kg") || (column.unit.empty() && *cell.number == std::floor(*cell.number)) ? 0 : column.unit == "m" ? 3 : 2;
    return QString::number(*cell.number, 'f', decimals);
}

/// Only some columns can be typed into.
class ColumnDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    std::vector<bool> editable;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const auto column = static_cast<std::size_t>(index.column());
        return column < editable.size() && editable[column] ? QStyledItemDelegate::createEditor(parent, option, index) : nullptr;
    }
};

std::vector<std::vector<std::string>> RowsOf(const bim::Schedule& list) {
    std::vector<std::vector<std::string>> rows(1);
    for (const auto& column : list.columns) {
        rows.front().push_back(HeadingOf(column).toStdString());
    }
    for (const auto& line : list.lines) {
        auto& row = rows.emplace_back();
        for (std::size_t i = 0; i < line.cells.size(); ++i) {
            row.push_back(TextOf(list.columns[i], line.cells[i]).toStdString());
        }
    }
    return rows;
}

} // namespace

void BuildingController::SaveSchedule(const bim::Schedule& list, const QString& name, ParameterDialog& panel) {
    const QString file = files::SaveFileName(&panel, tr("Save List"), name + QStringLiteral(".xlsx"), tr("Excel Files (*.xlsx);;CSV Files (*.csv)"));
    if (file.isEmpty()) {
        return;
    }
    const auto saved = WritePickedFile(file, [&](const std::filesystem::path& path) { return document::WriteTable(RowsOf(list), path, "Building"); });
    panel.SetMessage(saved ? QString() : QString::fromStdString(saved.error));
    if (saved) {
        panel.SetHint(tr("Saved %1").arg(ShownFile(file)));
    }
}

void BuildingController::ShowSchedules() {
    ParameterDialog panel(tr("Schedules"), ParameterDialog::HostOr(&workspace_));
    auto* which = panel.AddChoice(QStringLiteral("schedule"), tr("List:"),
                                  {tr("Parts by material"), tr("Doors and windows"), tr("Rooms"), tr("Materials with their layers"), tr("Types"),
                                   tr("Steel parts"), tr("Reinforcement"), tr("Ducts and pipes"), tr("Equipment"), tr("Circuits"), tr("Cutting plan for steel and bars")});
    auto* stock = panel.AddLength(QStringLiteral("stockLength"), tr("Length of the bars to buy:"), 12000.0, 100.0, 100000.0);
    auto* table = AddTable(panel, "schedule", {tr("Part"), tr("Level"), tr("Material"), tr("Number"), tr("Volume"), tr("Weight")});
    auto* delegate = new ColumnDelegate(table);
    table->setItemDelegate(delegate);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    auto* save = panel.AddButton(QStringLiteral("saveSchedule"), tr("Save for Excel..."));
    bim::Schedule shown;
    const auto kind = [&]() { return kKinds[std::min(kKinds.size() - 1, static_cast<std::size_t>(std::max(0, which->currentIndex())))]; };
    const auto list = [&]() {
        const QSignalBlocker quiet(table);
        const bool isCutting = which->currentIndex() == static_cast<int>(kKinds.size());
        panel.SetShown(stock, isCutting);
        std::vector<std::string> tooLong;
        if (isCutting) {
            auto plan = bim_engines::CuttingPlanOf(coordination_->Counted(*record_.Building()), stock->value() / 1000.0, kBlade);
            shown = std::move(plan.bars);
            tooLong = std::move(plan.tooLong);
        } else {
            shown = bim::ScheduleOf(coordination_->Counted(*record_.Building()), kind());
        }
        table->clear();
        table->setColumnCount(static_cast<int>(shown.columns.size()));
        QStringList headings;
        delegate->editable.clear();
        for (const auto& column : shown.columns) {
            headings << HeadingOf(column);
            delegate->editable.push_back(column.field != bim::ScheduleColumn::Field::None);
        }
        table->setHeaderLabels(headings);
        for (const auto& line : shown.lines) {
            auto* row = new QTreeWidgetItem(table);
            row->setFlags(row->flags() | Qt::ItemIsEditable);
            for (std::size_t i = 0; i < line.cells.size(); ++i) {
                row->setText(static_cast<int>(i), TextOf(shown.columns[i], line.cells[i]));
                if (line.cells[i].number) {
                    row->setTextAlignment(static_cast<int>(i), Qt::AlignRight | Qt::AlignVCenter);
                }
            }
        }
        FitColumns(table);
        QStringList names;
        for (const auto& each : tooLong) {
            names << QString::fromStdString(each);
        }
        panel.SetMessage(names.isEmpty() ? QString() : tr("Longer than the bars to buy: %1").arg(names.join(QStringLiteral("; "))));
        const bool canChange = std::find(delegate->editable.begin(), delegate->editable.end(), true) != delegate->editable.end();
        panel.SetHint(canChange ? tr("Double-click a name, a mark, a material or a size to change it in the building.") : QString());
    };
    connect(which, &QComboBox::currentIndexChanged, &panel, list);
    connect(stock, &QDoubleSpinBox::valueChanged, &panel, list);
    connect(table, &QTreeWidget::itemChanged, &panel, [&](QTreeWidgetItem* row, int column) {
        const auto& line = shown.lines.at(static_cast<std::size_t>(table->indexOfTopLevelItem(row)));
        const auto& kindOfColumn = shown.columns.at(static_cast<std::size_t>(column));
        const QString typed = row->text(column).trimmed();
        if (typed == TextOf(kindOfColumn, line.cells.at(static_cast<std::size_t>(column)))) {
            return;
        }
        auto building = *record_.Building();
        const auto done = bim::ChangeSchedule(building, kind(), line.ids, kindOfColumn.field, typed.toStdString());
        const bool isStored = done && Store(std::move(building), tr("Changed %1.").arg(HeadingOf(kindOfColumn)));
        if (isStored) {
            Refresh();
        }
        // The table is made anew after the editor has closed.
        QMetaObject::invokeMethod(&panel, [&, error = done ? QString() : QString::fromStdString(done.error)]() {
            list();
            panel.SetMessage(error);
        }, Qt::QueuedConnection);
    });
    connect(table, &QTreeWidget::currentItemChanged, this, [&](const QTreeWidgetItem* row) {
        const int at = row ? table->currentIndex().row() : -1;
        if (at >= 0 && kind() != bim::ScheduleKind::Types) {
            SelectAll(shown.lines.at(static_cast<std::size_t>(at)).ids);
        }
    });
    connect(save, &QPushButton::clicked, &panel, [&]() { SaveSchedule(shown, which->currentText(), panel); });
    list();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
