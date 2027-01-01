#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "circuit_dialog.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "kicad_controller.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "wiring_dialog.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/electronics/kicad_device.hpp"
#include "spark3d/electronics/plc_device.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QProgressDialog>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

QTreeWidget* AddTree(QTabWidget* pages, const char* name, const QString& title, const QStringList& columns) {
    auto* tree = new QTreeWidget(pages);
    tree->setObjectName(QString::fromLatin1(name));
    tree->setHeaderLabels(columns);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->setAlternatingRowColors(true);
    pages->addTab(tree, title);
    return tree;
}

/// Makes a body of each part of a device.
kernel::Result<std::vector<document::FeatureNode>> BodiesOf(const electronics::DeviceModel& model) {
    using Res = kernel::Result<std::vector<document::FeatureNode>>;
    std::map<std::string, std::string> values;
    for (const auto& component : model.device.components) {
        values[component.reference] = component.value;
    }
    std::vector<document::FeatureNode> out;
    for (const auto& part : model.parts) {
        const auto brep = kernel::KernelAdapter::SerializeBrep(part.shape);
        if (!brep) {
            return Res::Failure(brep.error);
        }
        document::FeatureNode f;
        f.type = document::FeatureType::ImportedBody;
        const std::string& value = values[part.name];
        f.name = value.empty() ? part.name : part.name + " (" + value + ")";
        f.importedBrep = std::make_shared<const std::string>(brep.value);
        out.push_back(std::move(f));
    }
    return Res::Success(std::move(out));
}

} // namespace

void DesktopWorkspace::BuildElectronicsTab() {
    auto* open = MakeLargeButton(this, {QStringLiteral("openKicadBoardButton"), tr("Open\nBoard"), QStringLiteral("circuit-board"),
                                        [this]() { OnOpenKicadBoard(); }, tr("Makes a 3D device from a KiCad board")});
#ifndef SPARK3D_HAS_PRESENTATION
    open->setEnabled(false);
    open->setToolTip(tr("This build cannot read files from other programs."));
#endif
    auto* update = MakeLargeButton(this, {QStringLiteral("updateBoardButton"), tr("Update\nBoard"), QStringLiteral("circuit-board-update"),
                                          [this]() { OnUpdateBoard(); }, tr("Brings in what has changed in KiCad")});
#ifndef SPARK3D_HAS_PRESENTATION
    update->setEnabled(false);
#endif
    auto* plc = MakeLargeButton(this, {QStringLiteral("newPlcButton"), tr("New\nPLC"), QStringLiteral("plc"), [this]() { OnNewPlc(); },
                                       tr("Makes a programmable logic controller with the inputs and outputs you need")});
    auto* device = MakeLargeButton(this, {QStringLiteral("deviceContentsButton"), tr("Device\nContents"), QStringLiteral("device-contents"),
                                          [this]() { OnShowDevice(); }, tr("Lists the connectors, components and connections of the board")});
    auto* simulate = MakeLargeButton(this, {QStringLiteral("simulateCircuitButton"), tr("Simulate\nCircuit"), QStringLiteral("simulate-circuit"),
                                            [this]() { OnSimulateCircuit(); }, tr("Applies voltages to the board and shows what its circuit does")});
    auto* wiring = MakeLargeButton(this, {QStringLiteral("wiringButton"), tr("Wiring"), QStringLiteral("wiring"),
                                          [this]() { OnWiring(); }, tr("Connects the electronic devices of an assembly with wires")});
    auto* kicad = new KicadController(*this);
    ribbon_->addTab(MakeRibbonTab(ribbon_, {kicad->Panel(), {tr("Device"), {open, update, plc, device}}, {tr("Circuit"), {wiring, simulate}}}), tr("Electronics"));
}

void DesktopWorkspace::OnOpenKicadBoard() {
    const auto* kicad = KicadController::Of(*this);
    const QString file = files::OpenFileName(this, tr("Open Board"), kicad->Board(), kicad->BoardFilter());
    if (!file.isEmpty()) {
        OpenInTab(file);
    }
}

void DesktopWorkspace::OnNewPlc() {
    ParameterDialog panel(tr("New PLC"), this);
    constexpr int kMost = 64;
    const electronics::PlcTerminals usual;
    const auto* inputs = panel.AddCount(QStringLiteral("plcInputs"), tr("Inputs:"), usual.inputs, 0, kMost);
    const auto* outputs = panel.AddCount(QStringLiteral("plcOutputs"), tr("Outputs:"), usual.outputs, 0, kMost);
    const auto* analogInputs = panel.AddCount(QStringLiteral("plcAnalogInputs"), tr("Analog inputs:"), usual.analogInputs, 0, kMost);
    const auto* analogOutputs = panel.AddCount(QStringLiteral("plcAnalogOutputs"), tr("Analog outputs:"), usual.analogOutputs, 0, kMost);
    if (!panel.Run()) {
        return;
    }
    const auto made = electronics::MakePlc({inputs->value(), outputs->value(), analogInputs->value(), analogOutputs->value()});
    auto bodies = made ? BodiesOf(made.value) : kernel::Result<std::vector<document::FeatureNode>>::Failure(made.error);
    if (!bodies) {
        Refuse(Text(bodies.error) + QLatin1Char('.'));
        return;
    }
    auto state = document::DocumentOf(std::move(bodies.value));
    document::SetUnit(state, Unit()); // As other new documents have it
    const bool isOpen = InNewTab([&]() {
        ClearDocument(tr("PLC%1"));
        const auto loaded = session_.LoadState(state);
        if (!loaded.ok) {
            Refuse(Text(loaded.error));
            return false;
        }
        device_ = made.value.device;
        return true;
    });
    if (!isOpen) {
        return;
    }
    emit DocumentMutated();
    GoHome(false);
    emit StatusMessage(tr("Made a PLC. Write or choose its program in Simulate Circuit, or save it and place it in an assembly."));
}

kernel::Result<DesktopWorkspace::ImportedParts> DesktopWorkspace::ImportKicadBoard(const QString& file, [[maybe_unused]] bool update) {
    using Out = kernel::Result<ImportedParts>;
#ifdef SPARK3D_HAS_PRESENTATION
    // KiCad cannot be stopped half way, so there is no Cancel button.
    QProgressDialog progress(tr("KiCad is making the 3D shape of the board…"), QString(), 0, 0, this);
    progress.setObjectName(QStringLiteral("boardProgress"));
    progress.setWindowTitle(update ? tr("Update Board") : tr("Open Board"));
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    struct Work {
        electronics::DeviceModel model;
        std::vector<document::FeatureNode> features;
    };
    const auto before = update ? device_ : std::nullopt;
    const auto middle = electronics::ParseBoardRecord(boardRecord_).source.middle;
    auto work = std::async(std::launch::async, [path = ToPath(file), before, middle]() {
        using Res = kernel::Result<Work>;
        auto model = before ? electronics::ImportKicadDevice(path, {}, *before, middle) : electronics::ImportKicadDevice(path);
        if (!model) {
            return Res::Failure(model.error);
        }
        auto bodies = BodiesOf(model.value);
        if (!bodies) {
            return Res::Failure(bodies.error);
        }
        Work out;
        out.features = std::move(bodies.value);
        out.model = std::move(model.value);
        return Res::Success(std::move(out));
    });
    QEventLoop loop;
    QTimer poll;
    connect(&poll, &QTimer::timeout, &loop, [&work, &loop]() {
        if (work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            loop.quit();
        }
    });
    poll.start(20);
    progress.show();
    loop.exec();
    auto done = work.get();
    if (!done) {
        return Out::Failure(done.error);
    }

    ImportedParts out;
    out.features = std::move(done.value.features);
    out.device = std::move(done.value.model.device);
    out.board.file = document::ComponentFileName(ToPath(file));
    out.board.middle = done.value.model.middle;
    for (const auto& part : done.value.model.parts) {
        out.references.push_back(part.name);
    }
    if (const auto& missing = done.value.model.withoutShape; !missing.empty()) {
        constexpr std::size_t kNamed = 10;
        QStringList names;
        for (std::size_t i = 0; i < std::min(missing.size(), kNamed); ++i) {
            names << Text(missing[i]);
        }
        if (missing.size() > kNamed) {
            names << QStringLiteral("…");
        }
        out.note = tr("%n component(s) have no 3D model in KiCad and are not shown: %1.", nullptr, static_cast<int>(missing.size()))
                       .arg(names.join(QStringLiteral(", ")));
    }
    return Out::Success(std::move(out));
#else
    static_cast<void>(file);
    return Out::Failure("This build cannot read KiCad boards");
#endif
}

std::vector<electronics::PlacedDevice> DesktopWorkspace::PlacedDevices() const {
    std::vector<electronics::PlacedDevice> out;
    for (const auto& f : session_.ListFeatures()) {
        if (f.type != document::FeatureType::Component || !document::IsActive(f) || !f.component) {
            continue;
        }
        const auto& properties = f.component->properties;
        const auto text = properties.find("device");
        if (text == properties.end()) {
            continue;
        }
        auto device = electronics::ParseDevice(text->second);
        if (!device) {
            continue;
        }
        electronics::PlacedDevice placed{f.id, f.name, std::move(device.value), std::nullopt};
        for (int copy = 2; std::ranges::find(out, placed.name, &electronics::PlacedDevice::name) != out.end(); ++copy) {
            placed.name = f.name + " #" + std::to_string(copy);
        }
        if (const auto setup = properties.find("circuit"); setup != properties.end()) {
            if (auto saved = electronics::ParseCircuitSetup(setup->second)) {
                placed.setup = std::move(saved.value);
            }
        }
        out.push_back(std::move(placed));
    }
    return out;
}

kernel::Result<std::vector<electronics::Wire>> DesktopWorkspace::CurrentWires() const {
    using Res = kernel::Result<std::vector<electronics::Wire>>;
    if (wiring_.empty()) {
        return Res::Success({});
    }
    auto wires = electronics::ParseWires(wiring_);
    if (!wires) {
        return wires;
    }
    const auto cables = document::HarnessWires(session_);
    int number = 0;
    for (auto& wire : wires.value) {
        ++number;
        if (wire.harness.empty()) {
            continue;
        }
        const auto cable = std::ranges::find_if(cables, [&wire](const auto& c) { return c.harness == wire.harness && c.wire == wire.harnessWire; });
        if (cable == cables.end()) {
            return Res::Failure("The harness of wire " + std::to_string(number) + " is not there any more. Click Wiring to change it");
        }
        wire.area = cable->area;
        wire.meters = cable->length / 1000.0;
    }
    return wires;
}

void DesktopWorkspace::OnWiring() {
    if (device_) {
        Refuse(tr("This document is a device itself. Place it in an assembly to connect it with others."));
        return;
    }
    const auto devices = PlacedDevices();
    if (devices.empty()) {
        Refuse(tr("There is no electronic device in this assembly. Save a device that was made with Open Board or New PLC, and place it with Place Component."));
        return;
    }
    std::map<std::string, kernel::Plane3> places;
    for (const auto& f : session_.ListFeatures()) {
        places[f.id] = f.plane;
    }
    std::vector<electronics::Wire> wires;
    if (!wiring_.empty()) {
        if (auto saved = electronics::ParseWires(wiring_)) {
            wires = std::move(saved.value);
        } else {
            Refuse(QString::fromStdString(saved.error));
        }
    }
    WiringDialog dialog(devices, places, document::HarnessWires(session_), std::move(wires), Unit(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const auto after = dialog.Wires();
    if (const std::string text = after.empty() ? std::string() : electronics::Serialize(after); text != wiring_) {
        wiring_ = text;
        UpdateDocumentTitle();
    }
}

void DesktopWorkspace::OnSimulateCircuit() {
    std::optional<electronics::WiredSystem> system;
    if (!device_) {
        const auto devices = PlacedDevices();
        if (devices.empty()) {
            Refuse(tr("This document is not an electronic device and has none in it. Open a KiCad board or make a PLC first."));
            return;
        }
        const auto wires = CurrentWires();
        auto connected = wires ? electronics::ConnectDevices(devices, wires.value) : kernel::Result<electronics::WiredSystem>::Failure(wires.error);
        if (!connected) {
            Refuse(QString::fromStdString(connected.error) + QLatin1Char('.'));
            return;
        }
        system = std::move(connected.value);
    }
    auto program = circuitProgram_;
    if (program.empty()) {
#ifdef Q_OS_WIN
        constexpr const char* kProgram = "/spark3d-circuit.exe";
#else
        constexpr const char* kProgram = "/spark3d-circuit";
#endif
        program = ToPath(QCoreApplication::applicationDirPath() + QString::fromLatin1(kProgram));
    }
    const auto saved = electronics::ParseCircuitSetup(circuitSetup_);
    const auto& device = system ? system->device : *device_;
    electronics::CircuitSetup setup;
    if (system) {
        setup = saved ? electronics::UseSavedSetup(*system, saved.value) : system->setup;
    } else {
        setup = electronics::SuggestSetup(device);
        if (saved) { // The board may have changed since then.
            setup = electronics::UseSavedSetup({.device = device, .setup = setup, .notes = {}}, saved.value);
        }
    }
    CircuitDialog dialog(device, setup, std::move(program), this, system ? system->notes : std::vector<std::string>());
    const auto text = [&]() {
        return electronics::Serialize(system ? electronics::SetupToSave(*system, dialog.Setup()) : dialog.Setup());
    };
    const auto before = text();
#ifdef SPARK3D_HAS_SIMULATION
    const auto bodies = session_.ListBodies();
    if (!system && std::ranges::any_of(bodies, [](const auto& body) { return body.name.starts_with("Board"); })) {
        dialog.OfferBoardHeat();
    }
#endif
    dialog.exec();
    if (const auto after = text(); after != before) {
        circuitSetup_ = after;
        UpdateDocumentTitle();
    }
#ifdef SPARK3D_HAS_SIMULATION
    if (dialog.WantedHeat()) {
        ParameterDialog::RunCommand(this, [this, heat = *dialog.WantedHeat()]() {
            if (device_) {
                simulation_->AddBoardHeat(*device_, heat);
            }
        });
    }
#endif
}

void DesktopWorkspace::OnShowDevice() {
    if (!device_) {
        Refuse(tr("This document is not an electronic device. Open a KiCad board or make a PLC first."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Device Contents"));
    dialog.setObjectName(QStringLiteral("deviceDialog"));
    dialog.resize(640, 480);
    auto* layout = new QVBoxLayout(&dialog);
    const auto connectors = device_->Connectors();
    const auto nets = device_->Nets();
    auto* summary = new QLabel(tr("%1: board %2, %3 components, %4 connectors, %5 connections")
                                   .arg(Text(device_->name), viewport::SizeText({device_->size.u, device_->size.v, device_->thickness}, Unit(), 1))
                                   .arg(device_->components.size())
                                   .arg(connectors.size())
                                   .arg(nets.size()),
                               &dialog);
    summary->setObjectName(QStringLiteral("deviceSummary"));
    summary->setWordWrap(true);
    layout->addWidget(summary);

    auto* pages = new QTabWidget(&dialog);
    auto* connectorTree = AddTree(pages, "deviceConnectors", tr("Connectors"), {tr("Connector or pin"), tr("Name"), tr("Connection")});
    for (const auto* connector : connectors) {
        auto* row = new QTreeWidgetItem(connectorTree, {Text(connector->reference), Text(connector->value)});
        for (const auto& pin : connector->pins) {
            new QTreeWidgetItem(row, {Text(pin.number), Text(pin.name), Text(pin.net)});
        }
        row->setExpanded(connectors.size() <= 5);
    }
    auto* componentTree = AddTree(pages, "deviceComponents", tr("Components"), {tr("Component"), tr("Value"), tr("Package"), tr("Side")});
    for (const auto& component : device_->components) {
        new QTreeWidgetItem(componentTree, {Text(component.reference), Text(component.value), Text(component.package),
                                            component.onBottom ? tr("Bottom") : tr("Top")});
    }
    componentTree->sortItems(0, Qt::AscendingOrder);
    auto* netTree = AddTree(pages, "deviceNets", tr("Connections"), {tr("Connection"), tr("Pins")});
    std::map<std::string, QStringList> pinsOfNet;
    for (const auto& component : device_->components) {
        for (const auto& pin : component.pins) {
            pinsOfNet[pin.net] << Text(component.reference) + QLatin1Char('.') + Text(pin.number);
        }
    }
    for (const auto& net : nets) {
        new QTreeWidgetItem(netTree, {Text(net), pinsOfNet[net].join(QStringLiteral(", "))});
    }
    layout->addWidget(pages);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

} // namespace spark3d::ui::desktop
