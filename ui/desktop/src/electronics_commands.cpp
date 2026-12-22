#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "circuit_dialog.hpp"
#include "file_path.hpp"
#include "ribbon_builder.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/electronics/kicad_device.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#endif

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

} // namespace

void DesktopWorkspace::BuildElectronicsTab() {
    auto* open = MakeLargeButton(this, {QStringLiteral("openKicadBoardButton"), tr("Open\nBoard"), QStringLiteral("circuit-board"),
                                        [this]() { OnOpenKicadBoard(); }, tr("Makes a 3D device from a KiCad board")});
#ifndef SPARK3D_HAS_PRESENTATION
    open->setEnabled(false);
    open->setToolTip(tr("This build cannot read files from other programs."));
#endif
    auto* device = MakeLargeButton(this, {QStringLiteral("deviceContentsButton"), tr("Device\nContents"), QStringLiteral("device-contents"),
                                          [this]() { OnShowDevice(); }, tr("Lists the connectors, components and connections of the board")});
    auto* simulate = MakeLargeButton(this, {QStringLiteral("simulateCircuitButton"), tr("Simulate\nCircuit"), QStringLiteral("simulate-circuit"),
                                            [this]() { OnSimulateCircuit(); }, tr("Applies voltages to the board and shows what its circuit does")});
    ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Device"), {open, device}}, {tr("Circuit"), {simulate}}}), tr("Electronics"));
}

void DesktopWorkspace::OnOpenKicadBoard() {
    if (!ConfirmDiscard()) {
        return;
    }
    const QString file = QFileDialog::getOpenFileName(this, tr("Open Board"), QString(), tr("KiCad Boards (*.kicad_pcb)"));
    if (!file.isEmpty()) {
        OpenFile(file);
    }
}

kernel::Result<DesktopWorkspace::ImportedParts> DesktopWorkspace::ImportKicadBoard(const QString& file) {
    using Out = kernel::Result<ImportedParts>;
#ifdef SPARK3D_HAS_PRESENTATION
    // KiCad cannot be stopped half way, so there is no Cancel button.
    QProgressDialog progress(tr("KiCad is making the 3D shape of the board…"), QString(), 0, 0, this);
    progress.setObjectName(QStringLiteral("boardProgress"));
    progress.setWindowTitle(tr("Open Board"));
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    struct Work {
        electronics::DeviceModel model;
        std::vector<document::FeatureNode> features;
    };
    auto work = std::async(std::launch::async, [path = ToPath(file)]() {
        using Res = kernel::Result<Work>;
        auto model = electronics::ImportKicadDevice(path);
        if (!model) {
            return Res::Failure(model.error);
        }
        std::map<std::string, std::string> values;
        for (const auto& component : model.value.device.components) {
            values[component.reference] = component.value;
        }
        Work out;
        for (const auto& part : model.value.parts) {
            const auto brep = kernel::KernelAdapter::SerializeBrep(part.shape);
            if (!brep) {
                return Res::Failure(brep.error);
            }
            document::FeatureNode f;
            f.type = document::FeatureType::ImportedBody;
            const std::string& value = values[part.name];
            f.name = value.empty() ? part.name : part.name + " (" + value + ")";
            f.importedBrep = std::make_shared<const std::string>(brep.value);
            out.features.push_back(std::move(f));
        }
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

void DesktopWorkspace::OnSimulateCircuit() {
    if (!device_) {
        Refuse(tr("This document is not an electronic device. Open a KiCad board first."));
        return;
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
    const auto setup = saved ? saved.value : electronics::SuggestSetup(*device_);
    CircuitDialog dialog(*device_, setup, std::move(program), this);
    const auto before = electronics::Serialize(dialog.Setup());
    dialog.exec();
    if (const auto after = electronics::Serialize(dialog.Setup()); after != before) {
        circuitSetup_ = after;
        UpdateDocumentTitle();
    }
}

void DesktopWorkspace::OnShowDevice() {
    if (!device_) {
        Refuse(tr("This document is not an electronic device. Open a KiCad board first."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Device Contents"));
    dialog.setObjectName(QStringLiteral("deviceDialog"));
    dialog.resize(640, 480);
    auto* layout = new QVBoxLayout(&dialog);
    const auto connectors = device_->Connectors();
    const auto nets = device_->Nets();
    const auto length = [](double value) { return QLocale().toString(value, 'f', 1); };
    auto* summary = new QLabel(tr("%1: board %2 × %3 × %4 mm, %5 components, %6 connectors, %7 connections")
                                   .arg(Text(device_->name), length(device_->size.u), length(device_->size.v), length(device_->thickness))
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
