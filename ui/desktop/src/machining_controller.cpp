// The CAM tab: what the document keeps for machines. Its programs are in machining_programs.cpp.
#include "machining_controller.hpp"

#include "machining_outcome.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/machining/known_machines.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "tool_table_dialog.hpp"

#include <QDockWidget>
#include <QTabWidget>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using machining::MachiningPlan;
using machining::OperationKind;
using Kind = MachiningRow::Kind;

namespace {

/// The last setups of this computer, whose machines and tools the next one starts with
constexpr const char* kLastKey = "cam/last";

MachiningPlan LastUsed() {
    const auto read = machining::PlanFromJson(Settings().value(QLatin1String(kLastKey)).toString().toStdString());
    return read ? read.value : MachiningPlan{};
}

void Remember(const machining::MillSetup* mill, const machining::FlatSetup* flat) {
    auto last = LastUsed();
    if (mill) {
        last.mill = {*mill};
        last.mill[0].bodyId = "none";
        last.mill[0].name.clear();
    }
    if (flat) {
        last.flat = {*flat};
        last.flat[0].items.clear();
        last.flat[0].name.clear();
    }
    Settings().setValue(QLatin1String(kLastKey), QString::fromStdString(machining::ToJson(last)));
}

template <typename T>
bool Swap(std::vector<T>& list, int at, int by) {
    const int to = at + by;
    if (at < 0 || to < 0 || at >= static_cast<int>(list.size()) || to >= static_cast<int>(list.size())) {
        return false;
    }
    std::swap(list[static_cast<std::size_t>(at)], list[static_cast<std::size_t>(to)]);
    return true;
}

} // namespace

MachiningController::MachiningController(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {
    setObjectName(QStringLiteral("machiningController"));
    BuildTab();
    BuildPanel();
    connect(workspace_.ribbon_, &QTabWidget::currentChanged, this, &MachiningController::ShowPanel);
    connect(&workspace_, &DesktopWorkspace::DocumentMutated, this, &MachiningController::Refresh);
}

MachiningController::~MachiningController() = default;

MachiningController* MachiningController::Of(const DesktopWorkspace& workspace) {
    return workspace.findChild<MachiningController*>(QStringLiteral("machiningController"), Qt::FindDirectChildrenOnly);
}

void MachiningController::BuildTab() {
    const auto large = [this](const char* name, const QString& text, const char* command, const QString& tip) -> QWidget* {
        return MakeLargeButton(&workspace_, workspace_.CommandItem(name, text, command, tip));
    };
    index_ = workspace_.ribbon_->addTab(
        MakeRibbonTab(workspace_.ribbon_,
                      {{tr("Setup"),
                        {large("millSetupButton", tr("Milling\nSetup"), "cam.mill", tr("Mills a body from one side with a router or a 3-axis mill")),
                         large("cutSheetsButton", tr("Cut\nSheets"), "cam.sheets", tr("Lays flat parts on sheets and cuts them with a laser, plasma or a router"))}},
                       {tr("Machine"),
                        {large("camMachineButton", tr("Machine"), "cam.machine", tr("The controller, the travel and the speeds of the machine")),
                         large("toolTableButton", tr("Tool\nTable"), "cam.tools", tr("The end mills of a milling setup"))}},
                       {tr("Operations"),
                        {large("roughingButton", tr("Roughing"), "cam.roughing", tr("Removes most of the material, level by level")),
                         large("waterlineButton", tr("Waterline"), "cam.waterline", tr("Goes around the part at each height, for steep walls")),
                         large("rasterButton", tr("Raster"), "cam.raster", tr("Goes over the part in lines side by side, for flat and slightly curved faces")),
                         large("cuttingButton", tr("Cutting\nValues"), "cam.cutting", tr("How the laser, the torch or the router cuts a sheet"))}},
                       {tr("Program"),
                        {large("camSimulateButton", tr("Simulate"), "cam.simulate", tr("Reads the finished program back, cuts a virtual block with it and lists faults")),
                         large("saveProgramButton", tr("Save\nProgram"), "cam.save", tr("Checks the program and saves it as G-code for the machine"))},
                        true}}),
        DesktopWorkspace::tr("CAM"));
}

void MachiningController::BuildPanel() {
    dock_ = new QDockWidget(DesktopWorkspace::tr("CAM"), &workspace_);
    dock_->setObjectName(QStringLiteral("machiningDock"));
    dock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    panel_ = new MachiningPanel(dock_);
    dock_->setWidget(panel_);
    workspace_.addDockWidget(Qt::RightDockWidgetArea, dock_);
    dock_->hide();
    // Each of these can open a panel, so an open one closes first, as for the buttons of the ribbon.
    const auto later = [this](auto method) {
        return [this, method](const MachiningRow& row, auto... more) {
            ParameterDialog::RunCommand(this, [this, method, row, more...]() { (this->*method)(row, more...); });
        };
    };
    connect(panel_, &MachiningPanel::EditWanted, this, later(&MachiningController::Edit));
    connect(panel_, &MachiningPanel::DeleteWanted, this, later(&MachiningController::Delete));
    connect(panel_, &MachiningPanel::CopyWanted, this, later(&MachiningController::Copy));
    connect(panel_, &MachiningPanel::MoveWanted, this, later(&MachiningController::Move));
    connect(panel_, &MachiningPanel::ActiveChanged, this, later(&MachiningController::SetActive));
}

void MachiningController::ShowPanel() {
    const bool isOpen = workspace_.ribbon_->currentIndex() == index_;
    dock_->setVisible(isOpen);
    if (isOpen) {
        Refresh();
    }
}

void MachiningController::Refresh() {
    if (workspace_.ribbon_->currentIndex() == index_) {
        panel_->Show(Plan(), workspace_.Unit(), [this](const std::string& body) { return workspace_.NameOfPart(body); });
    }
}

bool MachiningController::HasSetups() const {
    return !workspace_.session_.Record(machining::kMachiningRecord).empty();
}

MachiningPlan MachiningController::Plan() const {
    const auto read = machining::PlanFromJson(workspace_.session_.Record(machining::kMachiningRecord));
    return read ? read.value : MachiningPlan{};
}

bool MachiningController::Store(const MachiningPlan& plan, const QString& message) {
    return workspace_.Report(workspace_.session_.SetRecord(machining::kMachiningRecord, machining::ToJson(plan)), message);
}

MachiningForms MachiningController::Forms() {
    std::vector<std::string> selected;
    for (const auto& item : workspace_.selectedItems_) {
        if (!item.bodyId.empty() && std::find(selected.begin(), selected.end(), item.bodyId) == selected.end()) {
            selected.push_back(item.bodyId);
        }
    }
    return MachiningForms({workspace_, workspace_.FormulaEvaluator(), [this](const std::string& body) { return workspace_.NameOfPart(body); },
                           [this](const std::string& body) { return ThicknessOf(workspace_.session_, body); },
                           [this](ParameterDialog& panel) {
                               connect(&panel, &ParameterDialog::FieldActivated, &workspace_, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
                           },
                           [this]() { workspace_.ResetPicking(); }, std::move(selected)});
}

void MachiningController::Run(const std::string& id) {
    workspace_.FinishTools();
    if (const auto read = machining::PlanFromJson(workspace_.session_.Record(machining::kMachiningRecord)); !read) {
        workspace_.Refuse(QString::fromStdString(read.error));
        return;
    }
    if (workspace_.ribbon_->currentIndex() != index_) {
        workspace_.GoToTab(index_);
    }
    if (id == "cam.mill") {
        AddMill();
    } else if (id == "cam.sheets") {
        AddFlat();
    } else if (id == "cam.machine") {
        EditMachine();
    } else if (id == "cam.tools") {
        EditTools();
    } else if (id == "cam.roughing") {
        AddOperation(OperationKind::Roughing);
    } else if (id == "cam.waterline") {
        AddOperation(OperationKind::Waterline);
    } else if (id == "cam.raster") {
        AddOperation(OperationKind::Raster);
    } else if (id == "cam.cutting") {
        EditCutting();
    } else if (id == "cam.simulate") {
        Simulate();
    } else if (const auto outcome = Compute()) {
        Save(*outcome);
    }
}

void MachiningController::AddMill() {
    const auto bodies = workspace_.session_.ListBodies();
    if (bodies.empty()) {
        workspace_.Refuse(tr("There is no body to mill yet."));
        return;
    }
    auto forms = Forms();
    auto plan = Plan();
    const auto& chosen = forms.Selected();
    auto setup = machining::StarterSetup(!chosen.empty() ? chosen.front() : bodies.size() == 1 ? bodies.front().id : std::string());
    if (const auto last = LastUsed(); !last.mill.empty()) {
        const auto body = setup.bodyId;
        const auto operations = setup.operations;
        const auto& before = last.mill.front();
        setup = before;
        setup.bodyId = body;
        setup.goesOn = false;
        setup.side = machining::PartSide::Top;
        setup.depth = 0.0;
        if (setup.operations.empty() && setup.tools.size() > 1) {
            setup.operations = operations;
        }
    }
    if (forms.Ask(setup, plan.mill.empty() ? nullptr : &plan.mill.back())) {
        Remember(&setup, nullptr);
        plan.mill.push_back(std::move(setup));
        if (Store(plan, tr("Added a milling setup. Simulate shows what it cuts."))) {
            panel_->Select({Kind::Setup, false, static_cast<int>(plan.mill.size()) - 1, -1});
        }
    }
}

void MachiningController::AddFlat() {
    if (workspace_.session_.ListBodies().empty()) {
        workspace_.Refuse(tr("There is no body to cut out yet."));
        return;
    }
    auto forms = Forms();
    auto plan = Plan();
    machining::FlatSetup setup;
    if (const auto last = LastUsed(); !last.flat.empty()) {
        setup = last.flat.front();
    }
    setup.items.clear();
    for (const auto& body : forms.Selected()) {
        setup.items.push_back({body, 1, true});
    }
    if (forms.Ask(setup, true)) {
        Remember(nullptr, &setup);
        plan.flat.push_back(std::move(setup));
        if (Store(plan, tr("Added a setup for sheets. Simulate shows how the parts lie on them."))) {
            panel_->Select({Kind::Setup, true, static_cast<int>(plan.flat.size()) - 1, -1});
        }
    }
}

MachiningRow MachiningController::ChosenSetup() {
    Refresh();
    auto row = panel_->Current();
    if (row.kind == Kind::None) {
        workspace_.Refuse(tr("Add a setup first, with Milling Setup or Cut Sheets."));
        return {};
    }
    return {Kind::Setup, row.isFlat, row.setup, -1};
}

int MachiningController::ChosenMill(const MachiningPlan& plan) {
    Refresh();
    const auto row = panel_->Current();
    if (row.kind != Kind::None && !row.isFlat) {
        return row.setup;
    }
    if (plan.mill.empty()) {
        workspace_.Refuse(tr("Add a milling setup first."));
    } else {
        workspace_.Refuse(tr("Select a milling setup in the CAM panel first."));
    }
    return -1;
}

void MachiningController::AddOperation(OperationKind kind) {
    auto plan = Plan();
    const int index = ChosenMill(plan);
    if (index < 0) {
        return;
    }
    auto& setup = plan.mill[static_cast<std::size_t>(index)];
    if (setup.tools.empty()) {
        workspace_.Refuse(tr("Add a tool in the Tool Table first."));
        return;
    }
    // Like the last one of its kind, or else with usual values
    machining::Operation operation;
    operation.kind = kind;
    for (const auto& list : {machining::StarterSetup({}).operations, setup.operations}) {
        for (const auto& each : list) {
            if (each.kind == kind) {
                operation = each;
            }
        }
    }
    operation.active = true;
    machining::MillSetup fitted;
    fitted.machine = setup.machine;
    fitted.operations = {operation};
    machining::SlowDownToMachine(fitted);
    operation = fitted.operations.front();
    if (Forms().Ask(operation, setup.tools)) {
        setup.operations.push_back(operation);
        Remember(&setup, nullptr);
        if (Store(plan, tr("Added %1 to the setup.").arg(MachiningForms::NameOf(kind)))) {
            panel_->Select({Kind::Operation, false, index, static_cast<int>(setup.operations.size()) - 1});
        }
    }
}

void MachiningController::EditTools() {
    auto plan = Plan();
    const int index = ChosenMill(plan);
    if (index < 0) {
        return;
    }
    auto& setup = plan.mill[static_cast<std::size_t>(index)];
    ToolTableDialog dialog(setup.tools, workspace_.Unit(), ParameterDialog::HostOr(&workspace_));
    if (dialog.exec() == QDialog::Accepted) {
        setup.tools = dialog.Tools();
        Remember(&setup, nullptr);
        Store(plan, tr("Changed the tools of the setup."));
    }
}

void MachiningController::EditMachine() {
    const auto row = ChosenSetup();
    if (row.setup < 0) {
        return;
    }
    auto plan = Plan();
    const auto at = static_cast<std::size_t>(row.setup);
    if (Forms().Ask(row.isFlat ? plan.flat[at].machine : plan.mill[at].machine)) {
        const int slower = row.isFlat ? machining::SlowDownToMachine(plan.flat[at]) : machining::SlowDownToMachine(plan.mill[at]);
        Remember(row.isFlat ? nullptr : &plan.mill[at], row.isFlat ? &plan.flat[at] : nullptr);
        Store(plan, slower > 0 ? tr("Changed the machine of the setup, and lowered the speeds that it cannot reach.")
                               : tr("Changed the machine of the setup."));
    }
}

void MachiningController::EditCutting() {
    const auto row = ChosenSetup();
    if (row.setup < 0) {
        return;
    }
    if (!row.isFlat) {
        workspace_.Refuse(tr("Cutting values are for sheets. Double-click an operation to change how it mills."));
        return;
    }
    auto plan = Plan();
    auto& setup = plan.flat[static_cast<std::size_t>(row.setup)];
    const double gap = setup.sheet.gap;
    if (Forms().AskCutting(setup)) {
        Remember(nullptr, &setup);
        Store(plan, setup.sheet.gap > gap ? tr("Changed how the sheet is cut, and widened the gap between the parts to fit the cut.")
                                          : tr("Changed how the sheet is cut."));
    }
}

void MachiningController::Edit(const MachiningRow& row) {
    auto plan = Plan();
    const auto at = static_cast<std::size_t>(std::max(0, row.setup));
    if (row.setup < 0 || at >= (row.isFlat ? plan.flat.size() : plan.mill.size())) {
        return;
    }
    switch (row.kind) {
    case Kind::None: return;
    case Kind::Machine: EditMachine(); return;
    case Kind::Tools: EditTools(); return;
    case Kind::Cutting: EditCutting(); return;
    case Kind::Operation: {
        auto& setup = plan.mill[at];
        if (setup.tools.empty()) {
            workspace_.Refuse(tr("Add a tool in the Tool Table first."));
        } else if (Forms().Ask(setup.operations.at(static_cast<std::size_t>(row.operation)), setup.tools)) {
            Remember(&setup, nullptr);
            Store(plan, tr("Changed the operation."));
        }
        return;
    }
    case Kind::Setup:
        if (row.isFlat ? Forms().Ask(plan.flat[at], false) : Forms().Ask(plan.mill[at], at > 0 ? &plan.mill[at - 1] : nullptr)) {
            Store(plan, tr("Changed the setup."));
        }
        return;
    }
}

void MachiningController::Delete(const MachiningRow& row) {
    auto plan = Plan();
    if (row.kind == Kind::Operation) {
        auto& operations = plan.mill.at(static_cast<std::size_t>(row.setup)).operations;
        operations.erase(operations.begin() + row.operation);
        Store(plan, tr("Deleted the operation."));
    } else if (row.kind == Kind::Setup) {
        if (row.isFlat) {
            plan.flat.erase(plan.flat.begin() + row.setup);
        } else {
            plan.mill.erase(plan.mill.begin() + row.setup);
        }
        Store(plan, tr("Deleted the setup."));
    }
}

void MachiningController::Copy(const MachiningRow& row) {
    auto plan = Plan();
    const auto at = static_cast<std::size_t>(std::max(0, row.setup));
    if (row.kind == Kind::None) {
        return;
    }
    const auto named = [](const std::string& name) { return name.empty() ? name : tr("%1 copy").arg(QString::fromStdString(name)).toStdString(); };
    if (row.isFlat) {
        auto copy = plan.flat.at(at);
        copy.name = named(copy.name);
        plan.flat.push_back(std::move(copy));
    } else {
        auto copy = plan.mill.at(at);
        copy.name = named(copy.name);
        copy.goesOn = false;
        plan.mill.push_back(std::move(copy));
    }
    Store(plan, tr("Copied the setup."));
}

void MachiningController::Move(const MachiningRow& row, int by) {
    auto plan = Plan();
    auto moved = row;
    bool isDone = false;
    if (row.kind == Kind::Operation) {
        isDone = Swap(plan.mill.at(static_cast<std::size_t>(row.setup)).operations, row.operation, by);
        moved.operation += by;
    } else if (row.kind == Kind::Setup) {
        isDone = row.isFlat ? Swap(plan.flat, row.setup, by) : Swap(plan.mill, row.setup, by);
        moved.setup += by;
    }
    if (isDone && Store(plan, tr("Changed the order."))) {
        panel_->Select(moved);
    }
}

void MachiningController::SetActive(const MachiningRow& row, bool isActive) {
    auto plan = Plan();
    if (row.setup < 0 || static_cast<std::size_t>(row.setup) >= plan.mill.size()) {
        return;
    }
    auto& operations = plan.mill[static_cast<std::size_t>(row.setup)].operations;
    if (const auto at = static_cast<std::size_t>(row.operation); at < operations.size() && operations[at].active != isActive) {
        operations[at].active = isActive;
        Store(plan, isActive ? tr("The program has this operation again.") : tr("The program leaves this operation out."));
    }
}

} // namespace spark3d::ui::desktop
