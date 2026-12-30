// The Building tab: checks, types and stress. The schedules are in building_schedules.cpp.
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

void BuildingController::ShowChecks() {
    const auto building = coordination_->Counted(*record_.Building());
    ParameterDialog panel(tr("Check"), ParameterDialog::HostOr(&workspace_));
    auto* table = AddTable(panel, "checks", {tr("Kind"), tr("What")});
    const auto add = [&](const QString& kind, const std::string& text, const std::string& id) {
        auto* row = new QTreeWidgetItem(table, {kind, QString::fromStdString(text)});
        row->setToolTip(1, QString::fromStdString(text));
        row->setData(0, kId, QString::fromStdString(id));
    };
    for (const auto& issue : bim::BimModelAudit::RunAudit(building).issues) {
        if (issue.severity != bim::AuditSeverity::Info) {
            add(issue.severity == bim::AuditSeverity::Error ? tr("Fault") : tr("Warning"), issue.message, issue.elementGlobalId);
        }
    }
    for (const auto& issue : bim::BimCodeCompliance::CheckAdaCompliance(building)) {
        if (!issue.pass) {
            add(tr("Access"), issue.message, issue.globalId);
        }
    }
    for (const auto& issue : bim::BimCodeCompliance::CheckStairCodeIbc(building)) {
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
    const auto building = coordination_->Counted(*record_.Building());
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
