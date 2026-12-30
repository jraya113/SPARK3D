// The Building tab: collisions, checks and stress. The schedules are in building_schedules.cpp.
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_table.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

#include <algorithm>
#include <optional>

namespace spark3d::ui::desktop {

using bim::IfcElementType;

namespace {

constexpr int kId = Qt::UserRole;

} // namespace

void BuildingController::ShowCollisions() {
    ParameterDialog panel(tr("Collisions"), ParameterDialog::HostOr(&workspace_));
    auto* table = AddTable(panel, "collisions", {tr("Part"), tr("Runs through"), tr("Depth")});
    auto* fix = panel.AddButton(QStringLiteral("goAround"), tr("Lead It Below"));
    fix->setToolTip(tr("Lowers the duct or the pipe until it is free"));
    auto* issue = panel.AddButton(QStringLiteral("collisionIssue"), tr("Make Issue"));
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
        issue->setEnabled(!found.empty());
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
    connect(issue, &QPushButton::clicked, &panel, [&]() {
        const int at = std::max(0, table->indexOfTopLevelItem(table->currentItem()));
        if (at >= static_cast<int>(found.size())) {
            return;
        }
        const auto& clash = found[static_cast<std::size_t>(at)];
        const QString title = tr("%1 runs through %2").arg(QString::fromStdString(clash.elementAName), QString::fromStdString(clash.elementBName));
        if (AddIssue(title, "Clash", tr("%1 mm deep").arg(clash.penetrationDepthMeters * 1000.0, 0, 'f', 0), {clash.elementAGlobalId, clash.elementBGlobalId})) {
            panel.SetHint(tr("Made an issue. Issues shows them all."));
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
