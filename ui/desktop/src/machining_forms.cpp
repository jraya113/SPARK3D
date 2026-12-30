// The panels of the CAM tab for milling: the setup, the machine and the operations.
#include "machining_forms.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/machining/known_machines.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>

#include <algorithm>

namespace spark3d::ui::desktop {

using machining::Controller;
using machining::MachineKind;
using machining::OperationKind;
using machining::PartSide;
using machining::ToolShape;
using machining::ZeroAt;

namespace {

constexpr double kLongest = 1.0e4;
constexpr double kFastest = 1.0e5;

QString Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::Machining", text);
}

const QStringList& ZeroPoints() {
    static const QStringList kAll{QStringLiteral("G54"), QStringLiteral("G55"), QStringLiteral("G56"),
                                  QStringLiteral("G57"), QStringLiteral("G58"), QStringLiteral("G59")};
    return kAll;
}

} // namespace

QString MachiningForms::NameOf(OperationKind kind) {
    switch (kind) {
    case OperationKind::Roughing: return Tr("Roughing");
    case OperationKind::Waterline: return Tr("Waterline");
    case OperationKind::Raster: return Tr("Raster");
    }
    return {};
}

QString MachiningForms::NameOf(Controller controller) {
    switch (controller) {
    case Controller::Grbl: return QStringLiteral("GRBL");
    case Controller::LinuxCnc: return QStringLiteral("LinuxCNC");
    case Controller::Mach3: return QStringLiteral("Mach3");
    case Controller::Other: return Tr("Other");
    }
    return {};
}

QString MachiningForms::NameOf(PartSide side) {
    switch (side) {
    case PartSide::Top: return Tr("Top");
    case PartSide::Bottom: return Tr("Bottom");
    case PartSide::Front: return Tr("Front");
    case PartSide::Back: return Tr("Back");
    case PartSide::Left: return Tr("Left");
    case PartSide::Right: return Tr("Right");
    }
    return {};
}

QString MachiningForms::NameOf(const machining::Tool& tool, document::LengthUnit unit) {
    const QString size = QString::number(tool.diameter / document::MillimetersIn(unit), 'g', 5) + QLatin1Char(' ') + QLatin1String(document::SymbolOf(unit));
    const QString shape = tool.shape == ToolShape::Flat ? Tr("Flat end mill") : tool.shape == ToolShape::Ball ? Tr("Ball end mill") : Tr("Bull nose end mill");
    return QStringLiteral("T%1 %2, %3").arg(tool.number).arg(tool.name.empty() ? shape : QString::fromStdString(tool.name), size);
}

void MachiningForms::Prepare(ParameterDialog& panel) const {
    panel.SetEvaluator(host_.evaluate);
    host_.connectPicks(panel);
}

std::function<double()> MachiningForms::AddFeed(ParameterDialog& panel, const char* name, const QString& label, double value, double least) const {
    const double unit = document::MillimetersIn(panel.Unit());
    const QString suffix = QStringLiteral(" %1/min").arg(QLatin1String(document::SymbolOf(panel.Unit())));
    auto* box = panel.AddNumber(QString::fromLatin1(name), label, suffix, value / unit, least / unit, kFastest / unit, unit > 1.0 ? 2 : 0);
    // A feed that nobody has changed keeps its exact value.
    return [box, unit, value, shown = box->value()]() { return box->value() == shown ? value : box->value() * unit; };
}

bool MachiningForms::Ask(machining::MillSetup& setup, const machining::MillSetup* before) {
    ParameterDialog panel(Tr("Milling Setup"), &host_.workspace);
    Prepare(panel);
    panel.SetSection(ParameterDialog::Section::Input);
    PickField wanted;
    wanted.request = Tr("Select a body");
    wanted.kinds = {viewport::SelectionKind::Body};
    auto* body = panel.AddPickField(QStringLiteral("body"), Tr("Body:"), wanted);
    if (!setup.bodyId.empty()) {
        panel.SetItems(body, {{viewport::SelectionKind::Body, setup.bodyId, {}, -1, setup.bodyId}});
    }
    auto* name = panel.AddText(QStringLiteral("setupName"), Tr("Name:"), QString::fromStdString(setup.name));
    QStringList sides;
    for (int i = 0; i <= static_cast<int>(PartSide::Right); ++i) {
        sides << NameOf(static_cast<PartSide>(i));
    }
    auto* side = panel.AddChoice(QStringLiteral("side"), Tr("The tool comes from:"), sides);
    side->setCurrentIndex(static_cast<int>(setup.side));
    auto* goesOn = panel.AddCheck(QStringLiteral("goesOn"), Tr("Go on with the block of the setup before"), setup.goesOn);
    goesOn->setToolTip(Tr("For the other side of a part: the block is turned over around the X axis"));
    panel.SetShown(goesOn, before != nullptr);

    panel.SetSection(ParameterDialog::Section::Behavior);
    auto* margin = panel.AddLength(QStringLiteral("margin"), Tr("Block, more on all four sides:"), setup.margin, 0.0, kLongest);
    auto* above = panel.AddLength(QStringLiteral("marginAbove"), Tr("Block, more above:"), setup.marginAbove, 0.0, kLongest);
    auto* below = panel.AddLength(QStringLiteral("marginBelow"), Tr("Block, more below:"), setup.marginBelow, 0.0, kLongest);
    auto* depth = panel.AddLength(QStringLiteral("depth"), Tr("Depth (0 for the whole part):"), setup.depth, 0.0, kLongest);
    auto* zeroX = panel.AddChoice(QStringLiteral("zeroX"), Tr("Zero point along X:"), {Tr("Left"), Tr("Middle"), Tr("Right")});
    auto* zeroY = panel.AddChoice(QStringLiteral("zeroY"), Tr("Zero point along Y:"), {Tr("Front"), Tr("Middle"), Tr("Back")});
    auto* zeroZ = panel.AddChoice(QStringLiteral("zeroZ"), Tr("Zero height:"), {Tr("Top of the block"), Tr("Bottom of the block")});
    auto* zeroPoint = panel.AddChoice(QStringLiteral("zeroPoint"), Tr("Zero point in the machine:"), ZeroPoints());
    zeroX->setCurrentIndex(static_cast<int>(setup.zeroX));
    zeroY->setCurrentIndex(static_cast<int>(setup.zeroY));
    zeroZ->setCurrentIndex(setup.zeroOnTop ? 0 : 1);
    zeroPoint->setCurrentIndex(setup.zeroPoint - 54);
    const auto showBlock = [&]() {
        for (QWidget* box : {static_cast<QWidget*>(margin), static_cast<QWidget*>(above), static_cast<QWidget*>(below)}) {
            panel.SetShown(box, !before || !goesOn->isChecked());
        }
    };
    QObject::connect(goesOn, &QCheckBox::toggled, &panel, showBlock);
    showBlock();
    panel.SetCheck([&]() {
        // Opposite sides stand beside each other in the list.
        if (before && goesOn->isChecked() && (body->BodyId() != before->bodyId || (side->currentIndex() ^ 1) != static_cast<int>(before->side))) {
            return Tr("To go on with its block, mill the same body from the side opposite to %1.").arg(NameOf(before->side));
        }
        return QString();
    });
    const bool accepted = panel.Run();
    host_.endPicks();
    if (!accepted) {
        return false;
    }
    setup.bodyId = body->BodyId();
    setup.name = name->text().trimmed().toStdString();
    setup.side = static_cast<PartSide>(side->currentIndex());
    setup.goesOn = before && goesOn->isChecked();
    setup.margin = margin->value();
    setup.marginAbove = above->value();
    setup.marginBelow = below->value();
    setup.depth = depth->value();
    setup.zeroX = static_cast<ZeroAt>(zeroX->currentIndex());
    setup.zeroY = static_cast<ZeroAt>(zeroY->currentIndex());
    setup.zeroOnTop = zeroZ->currentIndex() == 0;
    setup.zeroPoint = 54 + zeroPoint->currentIndex();
    return true;
}

QComboBox* MachiningForms::AddKnownMachines(ParameterDialog& panel, const machining::Machine& machine) const {
    auto* list = panel.AddChoice(QStringLiteral("knownMachine"), Tr("Popular machine:"), {});
    list->addItem(Tr("Not in this list"), -1);
    const auto& all = machining::KnownMachines();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].kind == machine.kind) {
            list->addItem(QString::fromStdString(all[i].name), static_cast<int>(i));
            if (all[i].name == machine.name) {
                list->setCurrentIndex(list->count() - 1);
            }
        }
    }
    list->setToolTip(Tr("Fills in what the maker publishes. Compare it with your own machine"));
    panel.SetShown(list, list->count() > 1);
    return list;
}

bool MachiningForms::Ask(machining::Machine& machine) {
    ParameterDialog panel(Tr("Machine"), &host_.workspace);
    Prepare(panel);
    auto* known = AddKnownMachines(panel, machine);
    auto* name = panel.AddText(QStringLiteral("machineName"), Tr("Name:"), QString::fromStdString(machine.name));
    QStringList controllers;
    for (int i = 0; i <= static_cast<int>(Controller::Other); ++i) {
        controllers << NameOf(static_cast<Controller>(i));
    }
    auto* controller = panel.AddChoice(QStringLiteral("controller"), Tr("Controller:"), controllers);
    controller->setCurrentIndex(static_cast<int>(machine.controller));
    auto* x = panel.AddLength(QStringLiteral("travelX"), Tr("Travel along X (0 is not known):"), machine.travel.x, 0.0, kFastest);
    auto* y = panel.AddLength(QStringLiteral("travelY"), Tr("Travel along Y:"), machine.travel.y, 0.0, kFastest);
    auto* z = panel.AddLength(QStringLiteral("travelZ"), Tr("Travel along Z:"), machine.travel.z, 0.0, kFastest);
    const auto fastest = AddFeed(panel, "fastest", Tr("Fastest feed (0 is not known):"), machine.fastest, 0.0);
    const auto rapid = AddFeed(panel, "rapid", Tr("Speed of rapid moves:"), machine.rapid);
    const bool isMill = machine.kind == MachineKind::Mill;
    const bool isLaser = machine.kind == MachineKind::Laser;
    auto* slowest = panel.AddNumber(QStringLiteral("slowestSpindle"), Tr("Slowest spindle speed:"), Tr(" rpm"), machine.slowestSpindle, 0.0, 1.0e6, 0);
    auto* spindle = panel.AddNumber(QStringLiteral("fastestSpindle"), Tr("Fastest spindle speed (0 is not known):"), Tr(" rpm"), machine.fastestSpindle, 0.0, 1.0e6, 0);
    auto* changes = panel.AddCheck(QStringLiteral("changesTools"), Tr("Changes tools within a program (M6)"), machine.changesTools);
    changes->setToolTip(Tr("Without it, each tool gets a program of its own"));
    auto* power = panel.AddNumber(QStringLiteral("fullPower"), Tr("Number after S for full power:"), {}, machine.fullPower, 1.0, 1.0e6, 0);
    auto* pause = panel.AddCheck(QStringLiteral("pauseInMilliseconds"), Tr("Counts pauses (G4 P) in milliseconds"), machine.pauseInMilliseconds);
    for (QWidget* box : {static_cast<QWidget*>(slowest), static_cast<QWidget*>(spindle), static_cast<QWidget*>(changes)}) {
        panel.SetShown(box, isMill);
    }
    panel.SetShown(power, isLaser);
    QObject::connect(controller, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        changes->setChecked(machining::UsualMachine(machine.kind, static_cast<Controller>(index)).changesTools);
    });
    // The feeds are shown in the unit of the document.
    const auto fill = [&](const machining::Machine& chosen) {
        const double unit = document::MillimetersIn(panel.Unit());
        name->setText(QString::fromStdString(chosen.name));
        controller->setCurrentIndex(static_cast<int>(chosen.controller));
        x->setValue(chosen.travel.x);
        y->setValue(chosen.travel.y);
        z->setValue(chosen.travel.z);
        panel.findChild<ValueBox*>(QStringLiteral("fastest"))->setValue(chosen.fastest / unit);
        panel.findChild<ValueBox*>(QStringLiteral("rapid"))->setValue(chosen.rapid / unit);
        slowest->setValue(chosen.slowestSpindle);
        spindle->setValue(chosen.fastestSpindle);
        changes->setChecked(chosen.changesTools);
        power->setValue(chosen.fullPower);
        pause->setChecked(chosen.pauseInMilliseconds);
    };
    QObject::connect(known, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        if (const int at = known->itemData(index).toInt(); at >= 0) {
            fill(machining::KnownMachines()[static_cast<std::size_t>(at)]);
        }
    });
    panel.SetCheck([&]() {
        return isMill && spindle->value() > 0.0 && spindle->value() < slowest->value() ? Tr("The fastest spindle speed is below the slowest one.") : QString();
    });
    if (!panel.Run()) {
        return false;
    }
    machine.name = name->text().trimmed().toStdString();
    machine.controller = static_cast<Controller>(controller->currentIndex());
    machine.travel = {x->value(), y->value(), z->value()};
    machine.fastest = fastest();
    machine.rapid = rapid();
    machine.slowestSpindle = slowest->value();
    machine.fastestSpindle = spindle->value();
    machine.changesTools = isMill && changes->isChecked();
    machine.fullPower = power->value();
    machine.pauseInMilliseconds = pause->isChecked();
    return true;
}

bool MachiningForms::Ask(machining::Operation& operation, const std::vector<machining::Tool>& tools) {
    ParameterDialog panel(NameOf(operation.kind), &host_.workspace);
    Prepare(panel);
    QStringList names;
    for (const auto& tool : tools) {
        names << NameOf(tool, panel.Unit());
    }
    auto* tool = panel.AddChoice(QStringLiteral("tool"), Tr("Tool:"), names);
    const auto used = std::find_if(tools.begin(), tools.end(), [&](const auto& each) { return each.number == operation.tool; });
    tool->setCurrentIndex(used == tools.end() ? 0 : static_cast<int>(used - tools.begin()));
    auto* stepover = panel.AddLength(QStringLiteral("stepover"), Tr("Between lines side by side:"), operation.stepover, 0.001, 1000.0);
    auto* stepdown = panel.AddLength(QStringLiteral("stepdown"), Tr("Down for each level:"), operation.stepdown, 0.001, 1000.0);
    auto* allowance = panel.AddLength(QStringLiteral("allowance"), Tr("Material to leave on the part:"), operation.allowance, 0.0, 100.0);
    auto* angle = panel.AddAngle(QStringLiteral("angle"), Tr("Direction of the lines:"), operation.angle, -180.0, 180.0);
    auto* steep = panel.AddAngle(QStringLiteral("steepFrom"), Tr("Only walls steeper than:"), operation.steepFrom, 1.0, 89.0);
    panel.SetShown(stepover, operation.kind != OperationKind::Waterline);
    panel.SetShown(stepdown, operation.kind != OperationKind::Raster);
    panel.SetShown(angle, operation.kind == OperationKind::Raster);
    panel.SetShown(steep, operation.kind == OperationKind::Waterline);
    const auto feed = AddFeed(panel, "feed", Tr("Feed:"), operation.feed);
    const auto plunge = AddFeed(panel, "plunge", Tr("Feed straight down:"), operation.plunge);
    auto* spindle = panel.AddNumber(QStringLiteral("spindle"), Tr("Spindle speed:"), Tr(" rpm"), operation.spindle, 1.0, 1.0e6, 0);
    const auto taken = [&]() {
        auto out = operation;
        out.tool = tools[static_cast<std::size_t>(tool->currentIndex())].number;
        out.stepover = stepover->value();
        out.stepdown = stepdown->value();
        out.allowance = allowance->value();
        out.angle = angle->value();
        out.steepFrom = steep->value();
        out.feed = feed();
        out.plunge = plunge();
        out.spindle = spindle->value();
        return out;
    };
    panel.SetCheck([&]() { return QString::fromStdString(machining::ProblemOf(taken(), tools[static_cast<std::size_t>(tool->currentIndex())])); });
    if (!panel.Run()) {
        return false;
    }
    operation = taken();
    return true;
}

} // namespace spark3d::ui::desktop
