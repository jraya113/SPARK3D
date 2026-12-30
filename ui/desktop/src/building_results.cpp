// The Building tab: collisions, checks, schedules and stress.
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_type_fields.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

#include <algorithm>
#include <array>
#include <map>
#include <optional>

namespace spark3d::ui::desktop {

using bim::IfcElementType;

namespace {

constexpr int kId = Qt::UserRole;

/// A table that fills a panel
QTreeWidget* AddTable(ParameterDialog& panel, const char* name, const QStringList& columns) {
    auto* table = new QTreeWidget(&panel);
    table->setObjectName(QString::fromLatin1(name));
    table->setHeaderLabels(columns);
    table->setRootIsDecorated(false);
    table->setMinimumSize(columns.size() > 2 ? 560 : 420, 260);
    panel.AddWidget(table);
    panel.FitWidth();
    return table;
}

void FitColumns(QTreeWidget* table) {
    for (int i = 0; i + 1 < table->columnCount(); ++i) {
        table->resizeColumnToContents(i);
    }
}

} // namespace

void BuildingController::ShowCollisions() {
    ParameterDialog panel(tr("Collisions"), ParameterDialog::HostOr(&workspace_));
    auto* table = AddTable(panel, "collisions", {tr("Part"), tr("Runs through"), tr("Depth")});
    auto* fix = panel.AddButton(QStringLiteral("goAround"), tr("Lead It Below"));
    fix->setToolTip(tr("Lowers the duct or the pipe until it is free"));
    std::vector<bim::ClashIssue> found;
    const auto list = [&]() {
        table->clear();
        found = record_.Building()->DetectClashes(true, 0.0);
        for (const auto& each : found) {
            auto* row = new QTreeWidgetItem(table, {QString::fromStdString(each.elementAName), QString::fromStdString(each.elementBName),
                                                    tr("%1 mm").arg(each.penetrationDepthMeters * 1000.0, 0, 'f', 0)});
            row->setData(0, kId, QString::fromStdString(each.disciplineA == bim::IfcDiscipline::MEP ? each.elementAGlobalId : each.elementBGlobalId));
        }
        FitColumns(table);
        panel.SetMessage({});
        panel.SetHint(found.empty() ? tr("Nothing collides.") : QString());
        fix->setEnabled(!found.empty());
    };
    list();
    connect(table, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* row) {
        if (row) {
            Select(row->data(0, kId).toString().toStdString());
        }
    });
    connect(fix, &QPushButton::clicked, &panel, [&]() {
        const int at = std::max(0, table->indexOfTopLevelItem(table->currentItem()));
        if (at >= static_cast<int>(found.size())) {
            return;
        }
        auto building = *record_.Building();
        if (!building.AutoFixClash(found[static_cast<std::size_t>(at)].id)) {
            panel.SetMessage(tr("This one has to be solved by hand: no duct or pipe fits below the other part."));
        } else if (Store(std::move(building), tr("Led the part below."))) {
            Refresh();
            list();
        }
    });
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

void BuildingController::ShowChecks() {
    ParameterDialog panel(tr("Check"), ParameterDialog::HostOr(&workspace_));
    auto* table = AddTable(panel, "checks", {tr("Kind"), tr("What")});
    const auto add = [&](const QString& kind, const std::string& text, const std::string& id) {
        auto* row = new QTreeWidgetItem(table, {kind, QString::fromStdString(text)});
        row->setToolTip(1, QString::fromStdString(text));
        row->setData(0, kId, QString::fromStdString(id));
    };
    for (const auto& issue : bim::BimModelAudit::RunAudit(*record_.Building()).issues) {
        if (issue.severity != bim::AuditSeverity::Info) {
            add(issue.severity == bim::AuditSeverity::Error ? tr("Fault") : tr("Warning"), issue.message, issue.elementGlobalId);
        }
    }
    for (const auto& issue : bim::BimCodeCompliance::CheckAdaCompliance(*record_.Building())) {
        if (!issue.pass) {
            add(tr("Access"), issue.message, issue.globalId);
        }
    }
    for (const auto& issue : bim::BimCodeCompliance::CheckStairCodeIbc(*record_.Building())) {
        if (!issue.pass) {
            add(tr("Stair"), issue.message, issue.globalId);
        }
    }
    FitColumns(table);
    connect(table, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* row) {
        if (row) {
            Select(row->data(0, kId).toString().toStdString());
        }
    });
    panel.SetHint((table->topLevelItemCount() == 0 ? tr("Nothing found.") + QLatin1Char(' ') : QString()) +
                     tr("Access and stairs are compared with a few rules from the United States (ADA and IBC). This does not replace the check of a building permit."));
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

namespace {

QString Number(double value, int decimals = 2) {
    return QString::number(value, 'f', decimals);
}

QString LevelNameOf(const bim::IfcDocument& building, const bim::IfcElement& part) {
    const auto level = building.FindLevel(part.levelGlobalId);
    return level ? QString::fromStdString(level->name) : QString();
}

/// One list of the building: the names of its columns, and its rows
struct Schedule {
    QStringList columns;
    std::vector<QStringList> rows;
};

Schedule PartList(const bim::IfcDocument& building) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    Schedule list{{tr("Part"), tr("Level"), tr("Material"), tr("Number"), tr("Volume")}, {}};
    for (const auto& row : building.BuildSchedule()) {
        list.rows.push_back({tr(bim::KindName(row.type)), QString::fromStdString(row.levelName), QString::fromStdString(row.materialName), QString::number(row.count),
                             tr("%1 m³").arg(Number(row.totalVolumeM3))});
    }
    return list;
}

/// Each layer counts for its own material.
Schedule MaterialList(const bim::IfcDocument& building) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    Schedule list{{tr("Material"), tr("Volume"), tr("Weight"), tr("Carbon footprint")}, {}};
    for (const auto& row : bim::BimConstraints::ComputeMaterialCarbonTakeoff(building)) {
        list.rows.push_back({QString::fromStdString(row.materialName), tr("%1 m³").arg(Number(row.volumeM3)), tr("%1 kg").arg(Number(row.estimatedMassKg, 0)),
                             tr("%1 kg CO₂e").arg(Number(row.embodiedCarbonKgCO2e, 0))});
    }
    return list;
}

Schedule TypeList(const bim::IfcDocument& building) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    Schedule list{{tr("Kind"), tr("Type"), tr("Number"), tr("Volume"), tr("Cost")}, {}};
    const bim::PartAmounts amounts(building);
    std::map<std::string, std::pair<int, double>> found;
    for (const auto& part : building.Elements()) {
        auto& [count, volume] = found[part.familyTypeId];
        ++count;
        volume += amounts.VolumeOf(part);
    }
    for (const auto& type : building.FamilyTypes()) {
        const auto [count, volume] = found[type.typeId];
        list.rows.push_back({tr(bim::KindName(type.category)), NameOf(type), QString::number(count), tr("%1 m³").arg(Number(volume)),
                             type.unitCostPerM3 > 0.0 ? Number(volume * type.unitCostPerM3) : QString()});
    }
    return list;
}

Schedule OpeningList(const bim::IfcDocument& building) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    Schedule list{{tr("Name"), tr("Level"), tr("Kind"), tr("Width"), tr("Height")}, {}};
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Door || part.type == IfcElementType::Window) {
            list.rows.push_back({QString::fromStdString(part.name), LevelNameOf(building, part), tr(bim::KindName(part.type)),
                                 tr("%1 m").arg(Number(bim::PlanSizeOf(part).length)), tr("%1 m").arg(Number(part.bounds.SizeZ()))});
        }
    }
    return list;
}

Schedule RoomList(const bim::IfcDocument& building) {
    const auto tr = [](const char* text) { return BuildingForms::Tr(text); };
    Schedule list{{tr("Name"), tr("Level"), tr("Area"), tr("Height"), tr("Volume")}, {}};
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Space) {
            list.rows.push_back({QString::fromStdString(part.name), LevelNameOf(building, part), tr("%1 m²").arg(Number(bim::FootprintArea(part))),
                                 tr("%1 m").arg(Number(part.bounds.SizeZ())), tr("%1 m³").arg(Number(bim::SolidVolume(part)))});
        }
    }
    return list;
}

} // namespace

void BuildingController::ShowSchedules() {
    ParameterDialog panel(tr("Schedules"), ParameterDialog::HostOr(&workspace_));
    auto* which = panel.AddChoice(QStringLiteral("schedule"), tr("List:"),
                                  {tr("Parts by material"), tr("Doors and windows"), tr("Rooms"), tr("Materials with their layers"), tr("Types")});
    auto* table = AddTable(panel, "schedule", {tr("Part"), tr("Level"), tr("Material"), tr("Number"), tr("Volume")});
    const auto list = [&]() {
        constexpr std::array kLists{&PartList, &OpeningList, &RoomList, &MaterialList, &TypeList};
        const auto shown = kLists.at(static_cast<std::size_t>(std::max(0, which->currentIndex())))(*record_.Building());
        table->clear();
        table->setColumnCount(static_cast<int>(shown.columns.size()));
        table->setHeaderLabels(shown.columns);
        for (const auto& row : shown.rows) {
            new QTreeWidgetItem(table, row);
        }
        FitColumns(table);
    };
    connect(which, &QComboBox::currentIndexChanged, &panel, list);
    list();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

void BuildingController::EditTypes() {
    auto building = *record_.Building();
    const auto part = building.FindElement(SelectedPart());
    if (Forms().AskTypes(building, part ? part->familyTypeId : std::string()) && Store(std::move(building), tr("Changed the types."))) {
        Refresh();
    }
}

void BuildingController::CalculateStress() {
    const auto solver = bim_engines::MakeFeaBridge();
    if (!solver) {
        workspace_.Refuse(tr("Stress in buildings can only be calculated on a computer."));
        return;
    }
    double side = 50.0;
    double floor = 5.0;
    {
        ParameterDialog panel(tr("Stress"), ParameterDialog::HostOr(&workspace_));
        panel.SetEvaluator(workspace_.FormulaEvaluator());
        auto* load = panel.AddNumber(QStringLiteral("floorLoad"), tr("Load on the floors:"), QStringLiteral(" kN/m²"), floor, 0.0, 1000.0, 2);
        auto* push = panel.AddNumber(QStringLiteral("sideLoad"), tr("Push from the side, such as wind:"), QStringLiteral(" kN"), side, 0.0, 1.0e6, 1);
        panel.SetHint(tr("Floors, columns, beams and footings are calculated as one block with their own weight. The result is a first estimate and no proof for a building permit."));
        if (!panel.Run()) {
            return;
        }
        floor = load->value();
        side = push->value();
    }
    bim::Result<bim::FeaSolveSummary> result;
    const auto building = *record_.Building();
    if (!RunInBackground(&workspace_, tr("Stress"), tr("Calculating the structure…"), QStringLiteral("buildingProgress"),
                         [&](const std::atomic<bool>&) { result = solver->RunStatic3DAnalysis(building, side, floor); })) {
        return;
    }
    if (!result) {
        workspace_.Refuse(QString::fromStdString(result.error));
        return;
    }
    ParameterDialog panel(tr("Stress"), ParameterDialog::HostOr(&workspace_));
    panel.AddNote(QStringLiteral("stressReport"))->setText(QString::fromStdString(result.value.reportText));
    panel.FitWidth();
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
