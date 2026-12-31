// The Building tab: the frame of beams and columns, its reinforcement and its joints
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_table.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/structure_check.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QTreeWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;

QString Number(double value, int decimals = 1) {
    const auto text = QString::number(value, 'f', decimals);
    return text.toDouble() == 0.0 ? QString::number(0.0, 'f', decimals) : text; // Never "-0.0"
}

void ListMembers(QTreeWidget* table, const bim::StructureCheck& check) {
    for (const auto& each : check.members) {
        const QString use = each.use ? QStringLiteral("%1 %").arg(Number(*each.use * 100.0, 0)) : each.steelCm2 > 0.0 ? BuildingController::tr("%1 cm² of steel").arg(Number(each.steelCm2)) : QStringLiteral("–");
        auto* row = new QTreeWidgetItem(table, {QString::fromStdString(each.name), QString::fromStdString(each.section), use, QStringLiteral("%1 / %2").arg(Number(each.sagMm), Number(each.mostSagMm)),
                                                Number(std::max(each.pushKn, each.pullKn)), Number(std::max(each.momentKnm, each.sideMomentKnm)), Number(each.shearKn)});
        row->setData(0, kId, QString::fromStdString(each.id));
        for (int i = 2; i < table->columnCount(); ++i) {
            row->setTextAlignment(i, Qt::AlignRight | Qt::AlignVCenter);
        }
        if (!each.IsRight()) {
            row->setForeground(2, Qt::red);
            row->setForeground(3, Qt::red);
        }
    }
}

void ListSupports(QTreeWidget* table, const bim::StructureCheck& check) {
    for (const auto& each : check.supports) {
        auto* row = new QTreeWidgetItem(table, {QStringLiteral("%1, %2 m").arg(Number(each.at.x, 2), Number(each.at.y, 2)), Number(each.downKn), Number(each.upKn), Number(each.sideKn), Number(each.momentKnm)});
        row->setData(0, kId, QString::fromStdString(each.part));
        for (int i = 1; i < table->columnCount(); ++i) {
            row->setTextAlignment(i, Qt::AlignRight | Qt::AlignVCenter);
        }
    }
}

} // namespace

bool BuildingController::AskFrameLoads(bim::StructureLoads& loads) {
    ParameterDialog panel(tr("Frame Check"), ParameterDialog::HostOr(&workspace_));
    panel.SetEvaluator(workspace_.FormulaEvaluator());
    auto* floor = panel.AddNumber(QStringLiteral("floorLoad"), tr("Load on the floors:"), QStringLiteral(" kN/m²"), loads.floorKpa, 0.0, 1000.0, 2);
    auto* wind = panel.AddNumber(QStringLiteral("wind"), tr("Wind on the whole building:"), QStringLiteral(" kN"), loads.windKn, 0.0, 1.0e6, 1);
    auto* way = panel.AddChoice(QStringLiteral("windWay"), tr("Wind blows:"), {tr("Along X"), tr("Along Y")});
    way->setCurrentIndex(loads.windAlongY ? 1 : 0);
    auto* feet = panel.AddChoice(QStringLiteral("feet"), tr("Feet of the columns:"), {tr("Hinged"), tr("Fixed")});
    feet->setCurrentIndex(loads.feetAreFixed ? 1 : 0);
    auto* ends = panel.AddChoice(QStringLiteral("ends"), tr("Ends of the beams:"), {tr("Rigid"), tr("Hinged")});
    ends->setCurrentIndex(loads.beamsAreHinged ? 1 : 0);
    auto* rules = panel.AddChoice(QStringLiteral("rules"), tr("Safety factors:"), {tr("Eurocode: 1.35 and 1.5"), tr("American: 1.2 and 1.6")});
    rules->setCurrentIndex(static_cast<int>(loads.rules));
    panel.SetHint(tr("The weight of beams, columns and floors is added. This is a first estimate and no proof for a building permit."));
    if (!panel.Run()) {
        return false;
    }
    loads = {floor->value(), wind->value(), way->currentIndex() == 1, feet->currentIndex() == 1, ends->currentIndex() == 1, static_cast<bim::LoadRules>(std::max(0, rules->currentIndex()))};
    return true;
}

void BuildingController::CheckFrame() {
    bim::StructureLoads loads;
    if (!AskFrameLoads(loads)) {
        return;
    }
    const auto building = coordination_->Counted(*record_.Building());
    bim::Result<bim::StructureCheck> result;
    if (!RunInBackground(&workspace_, tr("Frame Check"), tr("Calculating the frame…"), QStringLiteral("buildingProgress"),
                         [&](const std::atomic<bool>&) { result = bim::CheckStructure(building, loads); })) {
        return;
    }
    if (!result) {
        workspace_.Refuse(QString::fromStdString(result.error));
        return;
    }
    workspace_.ClearError(); // Of a try before
    emit workspace_.StatusMessage(tr("Calculated the frame."));
    const auto& check = result.value;
    ParameterDialog panel(tr("Frame Check"), ParameterDialog::HostOr(&workspace_));
    auto* members = AddTable(panel, "members", {tr("Part"), tr("Section"), tr("Use"), tr("Sag / limit\n(mm)"), tr("Force\n(kN)"), tr("Bending\n(kNm)"), tr("Shear\n(kN)")});
    ListMembers(members, check);
    auto* supports = AddTable(panel, "supports", {tr("Foot at"), tr("Down (kN)"), tr("Up (kN)"), tr("Sideways (kN)"), tr("Moment (kNm)")});
    supports->setMinimumHeight(140);
    ListSupports(supports, check);
    for (auto* table : {members, supports}) {
        FitColumns(table);
        connect(table, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* row) {
            if (row) {
                Select(row->data(0, kId).toString().toStdString());
            }
        });
    }
    const auto wrong = std::count_if(check.members.begin(), check.members.end(), [](const auto& each) { return !each.IsRight(); });
    QStringList text{wrong == 0 ? tr("No part is over its limit.") : tr("%1 parts are over their limit.").arg(wrong),
                     tr("Weight %1 kN, load on the floors %2 kN, of both %3 kN go into walls.").arg(Number(check.weightKn), Number(check.floorKn), Number(check.onWallsKn))};
    for (const auto& note : check.notes) {
        text << QString::fromStdString(note);
    }
    panel.AddNote(QStringLiteral("frameNotes"))->setText(text.join(QLatin1Char('\n')));
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

void BuildingController::EditReinforcement() {
    auto building = *record_.Building();
    auto ids = PartsToChange();
    if (ids.empty()) {
        return;
    }
    std::erase_if(ids, [&](const auto& id) {
        const auto part = building.FindElement(id);
        return !part || !bim::TakesReinforcement(*part);
    });
    if (ids.empty()) {
        workspace_.Refuse(tr("Select floors, footings, or beams and columns with a rectangular section."));
    } else if (Forms().AskReinforcement(building, ids)) {
        Store(std::move(building), tr("Changed the reinforcement."));
    }
}

void BuildingController::EditJoint() {
    auto building = *record_.Building();
    const auto part = building.FindElement(SelectedPart());
    if (!part || (!bim::TakesJoint(*part, bim::JointPlace::Start) && !bim::TakesJoint(*part, bim::JointPlace::Foot))) {
        workspace_.Refuse(tr("Select a beam or a column first."));
    } else if (Forms().AskJoint(building, part->globalId)) {
        Store(std::move(building), tr("Changed the joint."));
    }
}

} // namespace spark3d::ui::desktop
