// The Building tab: sizes of ducts and pipes, and circuits
#include "building_controller.hpp"

#include "building_table.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/circuits.hpp"
#include "spark3d/bim/service_sizes.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSpinBox>
#include <QTreeWidget>

#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;

QString Number(double value, int decimals = 1) {
    return QString::number(value, 'f', decimals);
}

QString SizeText(double width, double height) {
    const auto mm = [](double meters) { return QString::number(std::round(meters * 1000.0)); };
    return width == height ? mm(width) : QStringLiteral("%1 x %2").arg(mm(width), mm(height));
}

void AlignNumbers(QTreeWidgetItem* row, int from) {
    for (int i = from; i < row->columnCount(); ++i) {
        row->setTextAlignment(i, Qt::AlignRight | Qt::AlignVCenter);
    }
}

} // namespace

void BuildingController::ListSizes(QTreeWidget* table, const bim::SizePlan& plan) {
    table->clear();
    for (const auto& each : plan.runs) {
        auto* row = new QTreeWidgetItem(table, {QString::fromStdString(each.name), Number(each.flow, 2), SizeText(each.oldWidth, each.oldHeight), SizeText(each.width, each.height), Number(each.speed, 2),
                                                Number(each.friction, 2)});
        row->setData(0, kId, QString::fromStdString(each.id));
        AlignNumbers(row, 1);
    }
    FitColumns(table);
}

void BuildingController::SizeRuns() {
    auto building = *record_.Building();
    if (const auto first = bim::PlanSizes(building, {}); !first) {
        workspace_.Refuse(QString::fromStdString(first.error));
        return;
    }
    ParameterDialog panel(tr("Duct and Pipe Sizes"), ParameterDialog::HostOr(&workspace_));
    panel.SetEvaluator(workspace_.FormulaEvaluator());
    bim::SizeRules rules;
    auto* rows = panel.AddChoice(QStringLiteral("rows"), tr("Sizes:"), {tr("Metric"), tr("American")});
    auto* airSpeed = panel.AddNumber(QStringLiteral("airSpeed"), tr("Air at most:"), QStringLiteral(" m/s"), rules.airSpeed, 0.5, 30.0, 1);
    auto* airFriction = panel.AddNumber(QStringLiteral("airFriction"), tr("Friction of air at most:"), QStringLiteral(" Pa/m"), rules.airFriction, 0.05, 50.0, 2);
    auto* waterSpeed = panel.AddNumber(QStringLiteral("waterSpeed"), tr("Drinking water at most:"), QStringLiteral(" m/s"), rules.waterSpeed, 0.2, 10.0, 1);
    auto* heatFriction = panel.AddNumber(QStringLiteral("heatFriction"), tr("Friction of heating at most:"), QStringLiteral(" Pa/m"), rules.heatFriction, 5.0, 5000.0, 0);
    auto* heatDrop = panel.AddNumber(QStringLiteral("heatDrop"), tr("Heating cools by:"), QStringLiteral(" K"), rules.heatDrop, 1.0, 100.0, 1);
    auto* table = AddTable(panel, "sizes", {tr("Part"), tr("Flow (l/s)"), tr("Now (mm)"), tr("New (mm)"), tr("Speed (m/s)"), tr("Friction (Pa/m)")});
    auto* note = panel.AddNote(QStringLiteral("sizeNotes"));
    bim::Result<bim::SizePlan> plan;
    const auto list = [&]() {
        rules = {airSpeed->value(), airFriction->value(), waterSpeed->value(), heatFriction->value(), heatDrop->value(), rows->currentIndex() == 1};
        plan = bim::PlanSizes(building, rules);
        panel.SetMessage(plan ? QString() : QString::fromStdString(plan.error));
        ListSizes(table, plan.value);
        QStringList text;
        for (const auto& each : plan.value.networks) {
            text << tr("%1: %2 l/s, and %3 Pa are lost on the way to %4.").arg(QString::fromStdString(each.source), Number(each.flow, 2), Number(each.loss, 0), QString::fromStdString(each.farthest));
        }
        for (const auto& each : plan.value.notes) {
            text << QString::fromStdString(each);
        }
        note->setText(text.join(QLatin1Char('\n')));
    };
    connect(rows, &QComboBox::currentIndexChanged, &panel, list);
    for (auto* box : {airSpeed, airFriction, waterSpeed, heatFriction, heatDrop}) {
        connect(box, &QDoubleSpinBox::valueChanged, &panel, list);
    }
    connect(table, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* row) {
        if (row) {
            Select(row->data(0, kId).toString().toStdString());
        }
    });
    panel.SetHint(tr("OK gives the ducts and pipes their new sizes. The losses of devices, filters and valves are not in the sum."));
    list();
    if (panel.Run() && plan) {
        bim::GiveSizes(building, plan.value);
        Store(std::move(building), tr("Changed the sizes of %1 ducts and pipes.").arg(plan.value.runs.size()));
    }
}

void BuildingController::MakeCircuits() {
    auto building = *record_.Building();
    if (const auto first = bim::MakeCircuits(building, {}); !first) {
        workspace_.Refuse(QString::fromStdString(first.error));
        return;
    }
    ParameterDialog panel(tr("Circuits"), ParameterDialog::HostOr(&workspace_));
    auto* rules = panel.AddChoice(QStringLiteral("rules"), tr("Mains:"), {tr("230 / 400 V, cables in mm²"), tr("120 / 240 V, AWG cables")});
    auto* lights = panel.AddCount(QStringLiteral("lights"), tr("Lights on one circuit at most:"), 12, 1, 100);
    auto* sockets = panel.AddCount(QStringLiteral("sockets"), tr("Sockets on one circuit at most:"), 8, 1, 100);
    auto* table = AddTable(panel, "circuits", {tr("Circuit"), tr("Board"), tr("Cable"), tr("Devices"), tr("Load (W)"), tr("Current (A)"), tr("Breaker (A)"), tr("Length (m)"), tr("Voltage drop (%)")});
    std::vector<bim::Circuit> circuits;
    const auto list = [&]() {
        building = *record_.Building();
        const auto made = bim::MakeCircuits(building, {rules->currentIndex() == 1, lights->value(), sockets->value()});
        panel.SetMessage(made ? QString() : QString::fromStdString(made.error));
        circuits = bim::CircuitsOf(building);
        table->clear();
        for (const auto& each : circuits) {
            auto* row = new QTreeWidgetItem(table, {QString::fromStdString(each.name), QString::fromStdString(each.board), QString::fromStdString(each.cable), QString::number(each.devices.size()),
                                                    Number(each.load, 0), Number(each.current), Number(each.breaker, 0), Number(each.length), Number(each.drop)});
            AlignNumbers(row, 3);
            if (!each.IsRight()) {
                row->setForeground(5, Qt::red);
                row->setForeground(8, Qt::red);
            }
        }
        FitColumns(table);
    };
    connect(rules, &QComboBox::currentIndexChanged, &panel, list);
    connect(lights, &QSpinBox::valueChanged, &panel, list);
    connect(sockets, &QSpinBox::valueChanged, &panel, list);
    connect(table, &QTreeWidget::currentItemChanged, this, [&](const QTreeWidgetItem* row) {
        const int at = row ? table->currentIndex().row() : -1;
        if (at >= 0) {
            SelectAll(circuits.at(static_cast<std::size_t>(at)).devices);
        }
    });
    panel.SetHint(tr("A first plan. An electrician has to check it, also for the way the cables are laid and for the rules of your country."));
    list();
    if (panel.Run()) {
        Store(std::move(building), tr("Made %1 circuits.").arg(circuits.size()));
    }
}

} // namespace spark3d::ui::desktop
