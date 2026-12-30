// The panels of the CAM tab for flat parts: which ones, the sheet, and how to cut it.
#include "machining_forms.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QHeaderView>
#include <QLineEdit>
#include <QSpinBox>
#include <QTableWidget>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

using machining::Controller;
using machining::FlatItem;
using machining::MachineKind;
using machining::ToolShape;

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::Machining", text);
}

/// The chosen bodies with their quantity, and whether they may be turned on the sheet
class ItemTable final : public QTableWidget {
public:
    ItemTable(std::vector<FlatItem> items, std::function<QString(const std::string&)> nameOf, QWidget* parent)
        : QTableWidget(0, 3, parent), items_(std::move(items)), nameOf_(std::move(nameOf)) {
        setObjectName(QStringLiteral("sheetItems"));
        setHorizontalHeaderLabels({Tr("Part"), Tr("Quantity"), Tr("May turn")});
        verticalHeader()->hide();
        setSelectionMode(QAbstractItemView::NoSelection);
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        setMinimumHeight(140);
        Fill();
    }

    /// Keeps what was entered for the bodies that stay.
    void Follow(const std::vector<std::string>& bodies) {
        const auto before = Items();
        items_.clear();
        for (const auto& id : bodies) {
            const auto old = std::find_if(before.begin(), before.end(), [&](const auto& item) { return item.bodyId == id; });
            items_.push_back(old != before.end() ? *old : FlatItem{id, 1, true});
        }
        Fill();
    }

    [[nodiscard]] std::vector<FlatItem> Items() const {
        auto out = items_;
        for (int row = 0; row < rowCount(); ++row) {
            out[static_cast<std::size_t>(row)].quantity = static_cast<QSpinBox*>(cellWidget(row, 1))->value();
            out[static_cast<std::size_t>(row)].canTurn = item(row, 2)->checkState() == Qt::Checked;
        }
        return out;
    }

private:
    void Fill() {
        setRowCount(0);
        setRowCount(static_cast<int>(items_.size()));
        for (int row = 0; row < rowCount(); ++row) {
            const auto& each = items_[static_cast<std::size_t>(row)];
            auto* name = new QTableWidgetItem(nameOf_(each.bodyId));
            name->setToolTip(name->text());
            setItem(row, 0, name);
            auto* count = new QSpinBox(this);
            count->setObjectName(QStringLiteral("quantity%1").arg(row + 1));
            count->setRange(1, 10000);
            count->setValue(each.quantity);
            setCellWidget(row, 1, count);
            auto* turns = new QTableWidgetItem;
            turns->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            turns->setCheckState(each.canTurn ? Qt::Checked : Qt::Unchecked);
            turns->setToolTip(Tr("Clear this for material with a grain"));
            setItem(row, 2, turns);
        }
    }

    std::vector<FlatItem> items_;
    std::function<QString(const std::string&)> nameOf_;
};

} // namespace

bool MachiningForms::Ask(machining::FlatSetup& setup, bool isNew) {
    ParameterDialog panel(Tr("Cut Sheets"), &host_.workspace);
    panel.FitWidth();
    Prepare(panel);
    panel.SetSection(ParameterDialog::Section::Input);
    PickField wanted;
    wanted.request = Tr("Select flat bodies");
    wanted.kinds = {viewport::SelectionKind::Body};
    wanted.many = wanted.manyBodies = true;
    auto* parts = panel.AddPickField(QStringLiteral("parts"), Tr("Parts:"), wanted);
    std::vector<viewport::SelectionInfo> picked;
    for (const auto& item : setup.items) {
        picked.push_back({viewport::SelectionKind::Body, item.bodyId, {}, -1, item.bodyId});
    }
    panel.SetItems(parts, picked);
    auto* table = new ItemTable(setup.items, host_.nameOf, &panel);
    panel.AddWidget(table);
    auto* name = panel.AddText(QStringLiteral("setupName"), Tr("Name:"), QString::fromStdString(setup.name));

    panel.SetSection(ParameterDialog::Section::Behavior);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), Tr("Cut with:"), {Tr("Router"), Tr("Laser"), Tr("Plasma")});
    kind->setCurrentIndex(static_cast<int>(setup.machine.kind));
    auto* width = panel.AddLength(QStringLiteral("sheetWidth"), Tr("Sheet along X:"), setup.sheet.width, 1.0, 1.0e5);
    auto* depth = panel.AddLength(QStringLiteral("sheetDepth"), Tr("Sheet along Y:"), setup.sheet.depth, 1.0, 1.0e5);
    auto* thickness = panel.AddLength(QStringLiteral("thickness"), Tr("Thickness:"), setup.sheet.thickness, 0.01, 1000.0);
    auto* margin = panel.AddLength(QStringLiteral("margin"), Tr("Free at the edge:"), setup.sheet.margin, 0.0, 1.0e4);
    auto* gap = panel.AddLength(QStringLiteral("gap"), Tr("Between the parts:"), setup.sheet.gap, 0.0, 1.0e4);
    auto* most = panel.AddCount(QStringLiteral("mostSheets"), Tr("Sheets at most:"), setup.sheet.most, 1, 500);

    // How the sheet is cut with the chosen kind of machine
    const auto processNow = [&]() {
        auto process = setup.process;
        if (const auto chosen = static_cast<MachineKind>(kind->currentIndex()); chosen != setup.machine.kind) {
            process.kerf = chosen == MachineKind::Plasma ? 1.5 : 0.2;
        }
        return process;
    };
    const auto widen = [&]() {
        if (const double fits = machining::GapFor(gap->value(), processNow(), static_cast<MachineKind>(kind->currentIndex())); fits > gap->value()) {
            gap->setValue(fits);
        }
    };
    widen();
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, widen);
    panel.SetCheck([&]() {
        const double width = processNow().Width(static_cast<MachineKind>(kind->currentIndex()));
        return gap->value() < width ? Tr("The gap between the parts must be at least as wide as the cut.") : QString();
    });

    std::vector<std::string> bodies;
    const auto follow = [&](bool first) {
        const auto now = parts->Ids(viewport::SelectionKind::Body);
        if (now == bodies) {
            return;
        }
        const bool isFirst = bodies.empty() && !now.empty();
        bodies = now;
        if (!first) {
            table->Follow(bodies);
        }
        if (isNew && isFirst) {
            if (const auto found = host_.thicknessOf(bodies.front()); found && *found > 0.0) {
                thickness->setValue(*found);
            }
        }
    };
    follow(true);
    QObject::connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() { follow(false); });
    const bool accepted = panel.Run();
    host_.endPicks();
    if (!accepted) {
        return false;
    }
    follow(false);
    setup.items = table->Items();
    setup.name = name->text().trimmed().toStdString();
    if (const auto chosen = static_cast<MachineKind>(kind->currentIndex()); chosen != setup.machine.kind) {
        setup.process = processNow();
        setup.machine = machining::UsualMachine(chosen, setup.machine.controller);
    }
    setup.sheet = {width->value(), depth->value(), thickness->value(), margin->value(), gap->value(), most->value()};
    return true;
}

void MachiningForms::AddRouter(ParameterDialog& panel, machining::FlatProcess& process, std::vector<std::function<void()>>& take) const {
    auto* number = panel.AddCount(QStringLiteral("toolNumber"), Tr("Tool number:"), process.tool.number, 1, 999);
    auto* diameter = panel.AddLength(QStringLiteral("diameter"), Tr("Tool diameter:"), process.tool.diameter, 0.01, 200.0);
    auto* cutLength = panel.AddLength(QStringLiteral("cutLength"), Tr("Length of the cutting edges:"), process.tool.cutLength, 0.1, 500.0);
    auto* stepdown = panel.AddLength(QStringLiteral("stepdown"), Tr("Down for each level:"), process.stepdown, 0.01, 200.0);
    auto* below = panel.AddLength(QStringLiteral("below"), Tr("Deeper than the sheet:"), process.below, 0.0, 20.0);
    const auto plunge = AddFeed(panel, "plunge", Tr("Feed straight down:"), process.plunge);
    auto* spindle = panel.AddNumber(QStringLiteral("spindle"), Tr("Spindle speed:"), Tr(" rpm"), process.spindle, 1.0, 1.0e6, 0);
    auto* tabs = panel.AddCount(QStringLiteral("tabs"), Tr("Tabs that hold each part:"), process.tabs, 0, 100);
    auto* tabWidth = panel.AddLength(QStringLiteral("tabWidth"), Tr("Width of a tab:"), process.tabWidth, 0.1, 100.0);
    auto* tabHeight = panel.AddLength(QStringLiteral("tabHeight"), Tr("Height of a tab:"), process.tabHeight, 0.01, 100.0);
    take.push_back([=, &process]() {
        auto& tool = process.tool;
        tool.number = number->value();
        tool.shape = ToolShape::Flat;
        tool.diameter = diameter->value();
        tool.cutLength = cutLength->value();
        tool.reach = std::max(tool.reach, tool.cutLength);
        tool.holder = std::max(tool.holder, tool.diameter);
        process.stepdown = stepdown->value();
        process.below = below->value();
        process.plunge = plunge();
        process.spindle = spindle->value();
        process.tabs = tabs->value();
        process.tabWidth = tabWidth->value();
        process.tabHeight = tabHeight->value();
    });
}

void MachiningForms::AddBeam(ParameterDialog& panel, machining::FlatSetup& setup, std::vector<std::function<void()>>& take) const {
    auto& process = setup.process;
    const bool isLaser = setup.machine.kind == MachineKind::Laser;
    auto* kerf = panel.AddLength(QStringLiteral("kerf"), Tr("Width of the cut:"), process.kerf, 0.001, 20.0);
    auto* leadIn = panel.AddLength(QStringLiteral("leadIn"), Tr("Lead-in:"), process.leadIn, 0.0, 100.0);
    leadIn->setToolTip(Tr("How far from the outline the beam makes its first hole"));
    auto* leadOut = panel.AddLength(QStringLiteral("leadOut"), Tr("Lead-out:"), process.leadOut, 0.0, 100.0);
    auto* pierce = panel.AddNumber(QStringLiteral("pierceTime"), Tr("Time to pierce:"), Tr(" s"), process.pierceTime, 0.0, 60.0, 2);
    take.push_back([=, &process]() {
        process.kerf = kerf->value();
        process.leadIn = leadIn->value();
        process.leadOut = leadOut->value();
        process.pierceTime = pierce->value();
    });
    if (isLaser) {
        const double full = setup.machine.fullPower > 0.0 ? setup.machine.fullPower : 1000.0;
        auto* power = panel.AddNumber(QStringLiteral("power"), Tr("Power:"), Tr(" %"), 100.0 * process.power / full, 0.1, 100.0, 1);
        auto* passes = panel.AddCount(QStringLiteral("passes"), Tr("Passes:"), process.passes, 1, 100);
        auto* even = panel.AddCheck(QStringLiteral("evenPower"), Tr("Weaker where the machine slows down (M4)"), process.evenPower);
        panel.SetShown(even, setup.machine.controller == Controller::Grbl);
        take.push_back([=, &process]() {
            process.power = power->value() / 100.0 * full;
            process.passes = passes->value();
            process.evenPower = even->isChecked();
        });
        return;
    }
    auto* pierceHeight = panel.AddLength(QStringLiteral("pierceHeight"), Tr("Height to pierce at:"), process.pierceHeight, 0.01, 5.0);
    auto* cutHeight = panel.AddLength(QStringLiteral("cutHeight"), Tr("Height to cut at:"), process.cutHeight, 0.01, 5.0);
    take.push_back([=, &process]() {
        process.pierceHeight = pierceHeight->value();
        process.cutHeight = cutHeight->value();
    });
}

bool MachiningForms::AskCutting(machining::FlatSetup& setup) {
    ParameterDialog panel(Tr("Cutting Values"), &host_.workspace);
    Prepare(panel);
    auto changed = setup;
    std::vector<std::function<void()>> take;
    const auto feed = AddFeed(panel, "feed", Tr("Feed:"), changed.process.feed);
    take.push_back([&changed, feed]() { changed.process.feed = feed(); });
    if (changed.machine.kind == MachineKind::Mill) {
        AddRouter(panel, changed.process, take);
    } else {
        AddBeam(panel, changed, take);
    }
    panel.SetCheck([&]() {
        for (const auto& each : take) {
            each();
        }
        changed.sheet.gap = machining::GapFor(setup.sheet.gap, changed.process, changed.machine.kind);
        return QString::fromStdString(machining::ProblemOf(changed.process, changed.machine, changed.sheet));
    });
    if (!panel.Run()) {
        return false;
    }
    setup = changed;
    return true;
}

} // namespace spark3d::ui::desktop
