#include "circuit_dialog.hpp"

#include "circuit_graph.hpp"
#include "circuit_screen.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "plc_editor.hpp"
#include "settings.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

constexpr auto kRenodeFolder = "electronics/renodeFolder"; // In the settings
constexpr auto kNodeFolder = "electronics/nodeFolder";

constexpr auto kPythonFolder = "electronics/pythonFolder";
constexpr auto kAllowedPrograms = "electronics/allowedPrograms";

/// A separate program that runs the programs of some chips.
struct SimulatorNames {
    const char* program;
    const char* row; // Names of the widgets
    const char* button;
    const char* folder; // In the settings
    std::filesystem::path (*find)(const std::filesystem::path&);
    bool (*isIn)(const std::filesystem::path&);
};

const SimulatorNames& NamesOf(electronics::ChipSimulator simulator) {
    static const SimulatorNames renode{"Renode", "renodeRow", "chooseRenode", kRenodeFolder, electronics::FindRenode, electronics::HasRenode};
    static const SimulatorNames node{"Node.js", "nodeRow", "chooseNode", kNodeFolder, electronics::FindNode, electronics::HasNode};
    static const SimulatorNames python{"Python", "pythonRow", "choosePython", kPythonFolder, electronics::FindPython, electronics::HasPython};
    return simulator == electronics::ChipSimulator::Renode ? renode : simulator == electronics::ChipSimulator::Node ? node : python;
}

std::filesystem::path SimulatorFolder(const char* key) {
    return Settings().value(QLatin1String(key)).toString().toStdU16String();
}

/// A number with a prefix that fits its size, such as "12.5 mA".
QString WithUnit(double value, const QString& unit) {
    struct Prefix {
        double factor;
        const char* name;
    };
    static constexpr Prefix kPrefixes[] = {{1.0, ""}, {1e-3, "m"}, {1e-6, "µ"}};
    for (const auto& [factor, name] : kPrefixes) {
        if (std::abs(value) >= factor) {
            return QLocale().toString(value / factor, 'g', 4) + QLatin1Char(' ') + QString::fromUtf8(name) + unit;
        }
    }
    return QStringLiteral("0 ") + unit;
}

} // namespace

CircuitDialog::CircuitDialog(
    const electronics::Device& device, const electronics::CircuitSetup& setup, std::filesystem::path program, QWidget* parent,
    std::vector<std::string> warnings)
    : QDialog(parent), device_(device), program_(std::move(program)), warnings_(std::move(warnings)) {
    setObjectName(QStringLiteral("circuitDialog"));
    setWindowTitle(tr("Simulate Circuit"));
    resize(1040, 640);
    for (const auto& net : device_.Nets()) {
        if (!net.starts_with("unconnected-") && net.find("/unconnected-") == std::string::npos) {
            nets_ << Text(net);
        }
    }

    auto* left = new QWidget(this);
    auto* form = new QFormLayout(left);
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
    form->setContentsMargins(0, 0, 0, 0);
    ground_ = MakeNetList(Text(setup.ground));
    ground_->setObjectName(QStringLiteral("circuitGround"));
    form->addRow(tr("Ground (0 V):"), ground_);

    supplies_ = new QTableWidget(0, 2, left);
    supplies_->setObjectName(QStringLiteral("circuitSupplies"));
    supplies_->setHorizontalHeaderLabels({tr("Connection"), tr("Voltage")});
    supplies_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    supplies_->verticalHeader()->hide();
    supplies_->setSelectionBehavior(QAbstractItemView::SelectRows);
    form->addRow(tr("Voltages applied from outside:"), supplies_);
    auto* add = new QPushButton(tr("Add"), left);
    add->setObjectName(QStringLiteral("addSupply"));
    auto* remove = new QPushButton(tr("Remove"), left);
    remove->setObjectName(QStringLiteral("removeSupply"));
    auto* edit = new QHBoxLayout;
    edit->addWidget(add);
    edit->addWidget(remove);
    edit->addStretch();
    form->addRow(edit);
    connect(add, &QPushButton::clicked, this, [this]() { AddSupply(QString(), 5.0); });
    connect(remove, &QPushButton::clicked, this, [this]() { supplies_->removeRow(supplies_->currentRow() < 0 ? supplies_->rowCount() - 1 : supplies_->currentRow()); });

    AddPrograms(form, setup);
    AddOperations(form, setup);

    milliseconds_ = new QDoubleSpinBox(left);
    milliseconds_->setObjectName(QStringLiteral("circuitTime"));
    milliseconds_->setRange(0.001, 1e6);
    milliseconds_->setDecimals(3);
    milliseconds_->setSuffix(tr(" ms"));
    milliseconds_->setValue(setup.seconds * 1000.0);
    form->addRow(tr("Time to simulate:"), milliseconds_);
    start_ = new QPushButton(tr("Simulate"), left);
    start_->setObjectName(QStringLiteral("startCircuit"));
    start_->setDefault(true);
    form->addRow(start_);
    message_ = new QLabel(left);
    message_->setObjectName(QStringLiteral("circuitMessage"));
    message_->setWordWrap(true);
    if (!warnings_.empty()) {
        QStringList lines;
        for (const auto& warning : warnings_) {
            lines << Text(warning);
        }
        message_->setText(lines.join(QLatin1Char('\n')));
    }
    form->addRow(message_);
    connect(start_, &QPushButton::clicked, this, &CircuitDialog::Start);

    pages_ = new QTabWidget(this);
    auto* voltages = new QSplitter(pages_);
    netList_ = new QListWidget(voltages);
    netList_->setObjectName(QStringLiteral("circuitNets"));
    graph_ = new CircuitGraph(voltages);
    graph_->setObjectName(QStringLiteral("circuitGraph"));
    voltages->setStretchFactor(1, 1);
    voltages->setSizes({190, 560});
    connect(netList_, &QListWidget::itemChanged, this, &CircuitDialog::ShowGraph);
    pages_->addTab(voltages, tr("Voltages"));
    parts_ = new QTreeWidget(pages_);
    parts_->setObjectName(QStringLiteral("circuitParts"));
    parts_->setRootIsDecorated(false);
    parts_->setAlternatingRowColors(true);
    parts_->setHeaderLabels({tr("Component"), tr("Model"), tr("What it does"), tr("Highest voltage"), tr("Highest current"), tr("Average current"), tr("Average power"), tr("Limit")});
    parts_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    pages_->addTab(parts_, tr("Components"));
    notes_ = new QTextBrowser(pages_);
    notes_->setObjectName(QStringLiteral("circuitNotes"));
    pages_->addTab(notes_, tr("What is simulated"));
    if (programs_) {
        serial_ = new QPlainTextEdit(pages_);
        serial_->setObjectName(QStringLiteral("circuitSerial"));
        serial_->setReadOnly(true);
        serial_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        serial_->setPlaceholderText(tr("Text that a program sends over its serial port appears here."));
        pages_->addTab(serial_, tr("Serial output"));
    }
    screenPage_ = MakeScreens();

    auto* halves = new QHBoxLayout;
    left->setFixedWidth(programs_ || operations_ ? 380 : 270); // Room for the names of the files and the times
    halves->addWidget(left);
    halves->addWidget(pages_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(halves, 1);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons_, &QDialogButtonBox::rejected, this, &CircuitDialog::reject);
    layout->addWidget(buttons_);

    for (const auto& supply : setup.supplies) {
        AddSupply(Text(supply.net), supply.volts);
    }
    if (const auto circuit = electronics::BuildCircuit(device_, Setup())) {
        ShowNotes(circuit.value);
    }
    poll_ = new QTimer(this);
    poll_->setInterval(20);
    connect(poll_, &QTimer::timeout, this, &CircuitDialog::Finish);
}

CircuitDialog::~CircuitDialog() = default;

void CircuitDialog::OfferBoardHeat() {
    heat_ = buttons_->addButton(tr("Board Heat…"), QDialogButtonBox::ActionRole);
    heat_->setObjectName(QStringLiteral("boardHeat"));
    heat_->setAutoDefault(false);
    heat_->setEnabled(false); // Until there is a result
    heat_->setToolTip(tr("Makes a study of how warm the board gets from the power of its components"));
    connect(heat_, &QPushButton::clicked, this, [this]() {
        wantedHeat_ = electronics::HeatOf(device_, result_);
        reject();
    });
}

QComboBox* CircuitDialog::MakeNetList(const QString& chosen) {
    auto* list = new QComboBox(this);
    list->addItems(nets_);
    list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    list->setMinimumContentsLength(8);
    list->setCurrentIndex(static_cast<int>(nets_.indexOf(chosen))); // -1 leaves it empty
    return list;
}

void CircuitDialog::AddPrograms(QFormLayout* form, const electronics::CircuitSetup& setup) {
    chips_ = electronics::FindProgrammable(device_);
    if (chips_.empty()) {
        return;
    }
    programs_ = new QTableWidget(static_cast<int>(chips_.size()), 3, form->parentWidget());
    programs_->setObjectName(QStringLiteral("circuitPrograms"));
    programs_->setHorizontalHeaderLabels({tr("Chip"), tr("Program"), tr("Clock")});
    programs_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    programs_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    programs_->verticalHeader()->hide();
    programs_->setSelectionMode(QAbstractItemView::NoSelection);
    programs_->setMaximumHeight(130);
    for (int row = 0; row < programs_->rowCount(); ++row) {
        const auto& chip = chips_[static_cast<std::size_t>(row)];
        const auto saved = std::ranges::find(setup.firmware, chip.reference, &electronics::Firmware::reference);
        firmware_.push_back(saved != setup.firmware.end() ? *saved : electronics::Firmware{chip.reference, {}, {}, chip.hertz});
        auto* name = new QTableWidgetItem(Text(chip.reference));
        name->setFlags(Qt::ItemIsEnabled);
        name->setToolTip(Text(chip.chip));
        programs_->setItem(row, 0, name);
        auto* choose = new QPushButton(programs_);
        choose->setObjectName(QStringLiteral("chooseProgram"));
        choose->setAutoDefault(false);
        programs_->setCellWidget(row, 1, choose);
        connect(choose, &QPushButton::clicked, this, [this, reference = Text(chip.reference), isPlc = electronics::IsLogicController(chip.chip), isPi = electronics::SimulatorOf(chip.chip) == electronics::ChipSimulator::Python]() {
            const auto file = files::OpenFileName(this, tr("Choose the Program of %1").arg(reference), QString(),
                                                  isPi ? tr("Python Programs (*.py)") : isPlc ? tr("PLC Programs (*.st *.iecst *.txt)")
                                                                                              : tr("Programs (*.hex *.ihx *.elf *.axf *.out *.uf2 *.bin)"));
            if (!file.isEmpty()) {
                LoadProgram(reference, file);
            }
        });
        auto* clock = new QDoubleSpinBox(programs_);
        clock->setRange(0.01, std::max(40.0, electronics::MostHertz(chip.chip) / 1e6));
        clock->setDecimals(3);
        clock->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
        clock->setSuffix(tr(" MHz"));
        clock->setValue(firmware_.back().hertz / 1e6);
        if (electronics::SetsOwnClock(chip.chip)) {
            clock->setEnabled(false);
            clock->setToolTip(tr("The program of this chip sets its clock itself."));
        }
        if (electronics::SimulatorOf(chip.chip) == electronics::ChipSimulator::Python) {
            clock->setSpecialValueText(QStringLiteral("–"));
            clock->setMinimum(clock->value());
            clock->setToolTip(tr("How fast the computer is, is not simulated. A program only takes the time that it waits."));
        }
        if (electronics::IsLogicController(chip.chip)) { // It has tasks instead of a clock.
            clock->setSpecialValueText(tr("Tasks"));
            clock->setMinimum(clock->value());
            clock->setToolTip(tr("The program says how often each of its tasks runs."));
        }
        programs_->setCellWidget(row, 2, clock);
    }
    form->addRow(tr("Programs of microcontrollers, computers and PLCs:"), programs_);
    for (std::size_t i = 0; i < chips_.size(); ++i) {
        if (electronics::IsLogicController(chips_[i].chip)) {
            auto* edit = new QPushButton(tr("Edit Program of %1…").arg(Text(chips_[i].reference)), form->parentWidget());
            edit->setObjectName(QStringLiteral("editPlcProgram"));
            edit->setToolTip(tr("Write a program in Structured Text here, from an example or your own."));
            connect(edit, &QPushButton::clicked, this, [this, i]() { EditProgram(i); });
            form->addRow(edit);
        }
    }
    ShowPrograms();
    using Simulator = electronics::ChipSimulator;
    AddSimulator(form, Simulator::Renode,
                 tr("ARM and RISC-V chips need Renode, a free program. "
                    "<a href=\"https://github.com/renode/renode/releases/tag/v1.17.1\">Download Renode</a>, unpack it and choose its folder."));
    AddSimulator(form, Simulator::Node,
                 tr("The chip of a Raspberry Pi Pico needs Node.js, a free program. "
                    "<a href=\"https://nodejs.org/en/download\">Download Node.js</a> and install it, or unpack it and choose its folder."));
    AddSimulator(form, Simulator::Python,
                 tr("The programs of a Raspberry Pi need Python, which is free. "
                    "<a href=\"https://www.python.org/downloads/\">Download Python</a> and install it, or choose its folder. "
                    "Programs that use GPIO Zero also need that: enter <b>%1 -m pip install gpiozero</b> in a terminal.")
#ifdef Q_OS_WIN
                     .arg(QStringLiteral("py")));
#else
                     .arg(QStringLiteral("python3")));
#endif
    ShowSimulators();
    AddPermission(form);
}

void CircuitDialog::AddSimulator(QFormLayout* form, electronics::ChipSimulator simulator, const QString& explanation) {
    const auto& names = NamesOf(simulator);
    if (std::ranges::none_of(chips_, [simulator](const auto& chip) { return electronics::SimulatorOf(chip.chip) == simulator; })) {
        return;
    }
    auto* shown = new QWidget(form->parentWidget());
    simulatorRows_[simulator] = shown;
    shown->setObjectName(QLatin1String(names.row));
    auto* row = new QHBoxLayout(shown);
    row->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(explanation, shown);
    text->setTextFormat(Qt::RichText); // For the links
    text->setWordWrap(true);
    text->setOpenExternalLinks(true);
    row->addWidget(text, 1);
    auto* choose = new QPushButton(tr("Choose Folder…"), shown);
    choose->setObjectName(QLatin1String(names.button));
    choose->setAutoDefault(false);
    row->addWidget(choose);
    connect(choose, &QPushButton::clicked, this, [this, simulator]() {
        const auto folder = files::ExistingDirectory(this, tr("Choose the Folder of %1").arg(QLatin1String(NamesOf(simulator).program)));
        if (!folder.isEmpty()) {
            UseSimulator(simulator, folder);
        }
    });
    form->addRow(shown);
}

void CircuitDialog::ShowSimulators() {
    for (const auto& [simulator, row] : simulatorRows_) {
        const auto& names = NamesOf(simulator);
        row->setVisible(names.find(SimulatorFolder(names.folder)).empty());
    }
}

bool CircuitDialog::UseSimulator(electronics::ChipSimulator simulator, const QString& folder) {
    const auto& names = NamesOf(simulator);
    if (!simulatorRows_.contains(simulator) || !names.isIn(folder.toStdU16String())) {
        message_->setText(tr("%1 is not in this folder.").arg(QLatin1String(names.program)));
        return false;
    }
    Settings().setValue(QLatin1String(names.folder), folder);
    message_->clear();
    ShowSimulators();
    return true;
}

bool CircuitDialog::UseRenode(const QString& folder) {
    return UseSimulator(electronics::ChipSimulator::Renode, folder);
}

bool CircuitDialog::UseNode(const QString& folder) {
    return UseSimulator(electronics::ChipSimulator::Node, folder);
}

bool CircuitDialog::UsePython(const QString& folder) {
    return UseSimulator(electronics::ChipSimulator::Python, folder);
}

void CircuitDialog::AddPermission(QFormLayout* form) {
    if (!simulatorRows_.contains(electronics::ChipSimulator::Python)) {
        return;
    }
    permission_ = new QWidget(form->parentWidget());
    permission_->setObjectName(QStringLiteral("permissionRow"));
    auto* layout = new QVBoxLayout(permission_);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(tr("The program of a Raspberry Pi is not simulated. It really runs on this computer and can do what any other program can, "
                               "such as change your files. Only allow programs that you trust."),
                            permission_);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* row = new QHBoxLayout;
    allow_ = new QCheckBox(tr("Allow this program"), permission_);
    allow_->setObjectName(QStringLiteral("allowProgram"));
    row->addWidget(allow_, 1);
    auto* show = new QPushButton(tr("Show Program…"), permission_);
    show->setObjectName(QStringLiteral("showProgram"));
    show->setAutoDefault(false);
    row->addWidget(show);
    layout->addLayout(row);
    form->addRow(permission_);
    connect(allow_, &QCheckBox::clicked, this, [this](bool isAllowed) {
        // Kept for exactly this text, so another program needs another yes.
        constexpr qsizetype kMostPrograms = 200;
        auto known = Settings().value(QLatin1String(kAllowedPrograms)).toStringList();
        for (const auto& mark : MarksOfPrograms()) {
            known.removeAll(mark);
            if (isAllowed) {
                known.append(mark);
            }
        }
        Settings().setValue(QLatin1String(kAllowedPrograms), known.mid(std::max<qsizetype>(0, known.size() - kMostPrograms)));
        message_->clear();
    });
    connect(show, &QPushButton::clicked, this, &CircuitDialog::ShowSource);
    ShowPermission();
}

QStringList CircuitDialog::MarksOfPrograms() const {
    QStringList out;
    for (std::size_t i = 0; i < chips_.size(); ++i) {
        if (electronics::SimulatorOf(chips_[i].chip) == electronics::ChipSimulator::Python && !firmware_[i].hex.empty()) {
            out << QString::fromLatin1(QCryptographicHash::hash(QByteArrayView(firmware_[i].hex), QCryptographicHash::Sha256).toHex());
        }
    }
    return out;
}

bool CircuitDialog::IsAllowed() const {
    const auto known = Settings().value(QLatin1String(kAllowedPrograms)).toStringList();
    return std::ranges::all_of(MarksOfPrograms(), [&known](const QString& mark) { return known.contains(mark); });
}

void CircuitDialog::ShowPermission() {
    if (permission_) {
        permission_->setVisible(!MarksOfPrograms().isEmpty());
        allow_->setChecked(IsAllowed());
    }
}

void CircuitDialog::ShowSource() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("programSource"));
    dialog.setWindowTitle(tr("Program of the Raspberry Pi"));
    dialog.resize(720, 560);
    auto* layout = new QVBoxLayout(&dialog);
    QString text;
    for (std::size_t i = 0; i < chips_.size(); ++i) {
        if (electronics::SimulatorOf(chips_[i].chip) == electronics::ChipSimulator::Python && !firmware_[i].hex.empty()) {
            text += QStringLiteral("# %1: %2\n%3\n").arg(Text(chips_[i].reference), Text(firmware_[i].name), Text(firmware_[i].hex));
        }
    }
    auto* view = new QPlainTextEdit(text, &dialog);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    layout->addWidget(view);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void CircuitDialog::ShowPrograms() {
    for (int row = 0; row < programs_->rowCount(); ++row) {
        const auto& firmware = firmware_[static_cast<std::size_t>(row)];
        auto* choose = qobject_cast<QPushButton*>(programs_->cellWidget(row, 1));
        choose->setText(firmware.hex.empty() ? tr("Choose…") : Text(firmware.name));
        if (electronics::IsLogicController(chips_[static_cast<std::size_t>(row)].chip)) {
            choose->setToolTip((firmware.hex.empty() ? QString() : Text(firmware.name) + QLatin1Char('\n')) +
                               tr("Choose a program in Structured Text, an .st file, or write one with the button below. The OpenPLC Editor writes one for every project that it builds, also from ladder diagrams."));
            continue;
        }
        if (electronics::SimulatorOf(chips_[static_cast<std::size_t>(row)].chip) == electronics::ChipSimulator::Python) {
            choose->setToolTip((firmware.hex.empty() ? QString() : Text(firmware.name) + QLatin1Char('\n')) +
                               tr("Choose a Python program, a .py file. It can use GPIO Zero, RPi.GPIO, spidev, smbus and serial."));
            continue;
        }
        choose->setToolTip((firmware.hex.empty() ? QString() : Text(firmware.name) + QLatin1Char('\n')) +
                           tr("Choose the compiled program, a .hex, .elf or .uf2 file, or for an ESP32 a .bin file. The Arduino IDE makes one with Sketch > Export Compiled Binary. "
                              "STM32CubeIDE and PlatformIO put one into the folder of the build."));
    }
}

bool CircuitDialog::LoadProgram(const QString& component, const QString& file) {
    const auto firmware = std::ranges::find(firmware_, component.toStdString(), &electronics::Firmware::reference);
    if (firmware == firmware_.end()) {
        return false;
    }
    const auto& chip = chips_[static_cast<std::size_t>(firmware - firmware_.begin())].chip;
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        message_->setText(picked.Error());
        return false;
    }
    auto program = electronics::OpenProgramFile(picked.ReadablePath().toStdU16String(), chip);
    if (!program) {
        message_->setText(Text(program.error) + QLatin1Char('.'));
        return false;
    }
    firmware->hex = std::move(program.value);
    // Only the name. The folder could hold the name of a person.
    firmware->name = NameWithEnding(file).toStdString();
    ShowPrograms();
    ShowPermission();
    message_->clear();
    return true;
}

void CircuitDialog::EditProgram(std::size_t chip) {
    auto& firmware = firmware_[chip];
    PlcEditor editor(Text(firmware.reference), electronics::PlcTerminalsOf(device_, firmware.reference), firmware.hex, Text(firmware.name), this);
    if (editor.exec() != QDialog::Accepted) {
        return;
    }
    firmware.hex = editor.Program();
    firmware.name = editor.Name().isEmpty() ? tr("Program").toStdString() : editor.Name().toStdString();
    ShowPrograms();
    message_->clear();
}

void CircuitDialog::AddOperations(QFormLayout* form, const electronics::CircuitSetup& setup) {
    operable_ = electronics::FindOperable(device_);
    if (operable_.empty()) {
        return;
    }
    operations_ = new QTableWidget(static_cast<int>(operable_.size()), 4, form->parentWidget());
    operations_->setObjectName(QStringLiteral("circuitOperations"));
    operations_->setHorizontalHeaderLabels({tr("Part"), tr("Position"), tr("From"), tr("Until")});
    operations_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    operations_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (const int column : {2, 3}) {
        operations_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
        operations_->setColumnWidth(column, 95);
    }
    operations_->verticalHeader()->hide();
    operations_->setSelectionMode(QAbstractItemView::NoSelection);
    operations_->setMaximumHeight(150);
    for (int row = 0; row < operations_->rowCount(); ++row) {
        const auto& part = operable_[static_cast<std::size_t>(row)];
        const auto saved = std::ranges::find(setup.operations, part.reference, &electronics::Operation::reference);
        isSaved_.push_back(saved != setup.operations.end());
        const auto now = isSaved_.back() ? *saved : electronics::Operation{part.reference, part.position};
        auto* name = new QTableWidgetItem(Text(part.reference));
        name->setFlags(Qt::ItemIsEnabled);
        name->setToolTip(Text(part.description));
        operations_->setItem(row, 0, name);
        if (part.kind == electronics::Operable::Kind::Potentiometer) {
            auto* percent = new QDoubleSpinBox(operations_);
            percent->setRange(0.0, 100.0);
            percent->setDecimals(1);
            percent->setSuffix(QStringLiteral(" %"));
            percent->setToolTip(tr("How far it is turned, from pin 1 to pin 3."));
            percent->setValue(now.position * 100.0);
            operations_->setCellWidget(row, 1, percent);
            continue;
        }
        auto* position = new QComboBox(operations_);
        position->addItems({tr("Not pressed"), tr("Pressed"), tr("For a time")});
        position->setToolTip(tr("A switch that opens when it is pressed is closed while it is not. A switch with two positions is taken as pressed in the second one."));
        position->setCurrentIndex(now.IsTimed() ? 2 : now.position > 0.5 ? 1 : 0);
        operations_->setCellWidget(row, 1, position);
        for (const int column : {2, 3}) {
            auto* time = new QDoubleSpinBox(operations_);
            time->setRange(0.0, 1e6);
            time->setDecimals(3);
            time->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
            time->setButtonSymbols(QAbstractSpinBox::NoButtons);
            time->setSuffix(tr(" ms"));
            const double end = now.IsTimed() ? now.until : setup.seconds * 0.6;
            time->setValue((column == 3 ? end : now.IsTimed() ? now.from : setup.seconds * 0.3) * 1000.0);
            time->setEnabled(now.IsTimed());
            operations_->setCellWidget(row, column, time);
            connect(position, &QComboBox::currentIndexChanged, time, [time](int index) { time->setEnabled(index == 2); });
        }
    }
    form->addRow(tr("Switches and potentiometers:"), operations_);
}

electronics::Operation CircuitDialog::OperationIn(int row) const {
    electronics::Operation out;
    out.reference = operable_[static_cast<std::size_t>(row)].reference;
    if (const auto* percent = qobject_cast<QDoubleSpinBox*>(operations_->cellWidget(row, 1))) {
        out.position = percent->value() / 100.0;
        return out;
    }
    const int position = qobject_cast<QComboBox*>(operations_->cellWidget(row, 1))->currentIndex();
    out.position = position == 0 ? 0.0 : 1.0;
    if (position == 2) {
        out.from = qobject_cast<QDoubleSpinBox*>(operations_->cellWidget(row, 2))->value() / 1000.0;
        out.until = qobject_cast<QDoubleSpinBox*>(operations_->cellWidget(row, 3))->value() / 1000.0;
    }
    return out;
}

QWidget* CircuitDialog::MakeScreens() {
    auto* page = new QWidget(pages_);
    auto* layout = new QVBoxLayout(page);
    screenList_ = new QComboBox(page);
    screenList_->setObjectName(QStringLiteral("circuitScreenList"));
    layout->addWidget(screenList_);
    screen_ = new CircuitScreen(page);
    screen_->setObjectName(QStringLiteral("circuitScreen"));
    layout->addWidget(screen_, 1);
    auto* row = new QHBoxLayout;
    screenTime_ = new QSlider(Qt::Horizontal, page);
    screenTime_->setObjectName(QStringLiteral("circuitScreenTime"));
    screenTime_->setRange(0, 1000);
    screenTime_->setValue(1000);
    screenTime_->setAccessibleName(tr("Time"));
    screenTimeText_ = new QLabel(page);
    screenTimeText_->setMinimumWidth(90);
    row->addWidget(screenTime_, 1);
    row->addWidget(screenTimeText_);
    layout->addLayout(row);
    connect(screenList_, &QComboBox::currentIndexChanged, this, [this](int index) {
        screen_->Show(index >= 0 && static_cast<std::size_t>(index) < result_.screens.size() ? &result_.screens[static_cast<std::size_t>(index)] : nullptr);
    });
    connect(screenTime_, &QSlider::valueChanged, this, &CircuitDialog::ShowScreens);
    page->hide(); // It gets its place among the pages when a circuit has a display.
    return page;
}

void CircuitDialog::ShowScreens() {
    const double seconds = result_.seconds.empty() ? 0.0 : result_.seconds.back() * screenTime_->value() / screenTime_->maximum();
    screenTimeText_->setText(WithUnit(seconds, QStringLiteral("s")));
    screen_->SetTime(seconds);
}

void CircuitDialog::AddSupply(const QString& net, double volts) {
    const int row = supplies_->rowCount();
    supplies_->insertRow(row);
    supplies_->setCellWidget(row, 0, MakeNetList(net));
    auto* box = new QDoubleSpinBox(supplies_);
    box->setRange(-1000.0, 1000.0);
    box->setDecimals(3);
    box->setSuffix(QStringLiteral(" V"));
    box->setValue(volts);
    supplies_->setCellWidget(row, 1, box);
}

electronics::CircuitSetup CircuitDialog::Setup() const {
    electronics::CircuitSetup out;
    out.ground = ground_->currentText().toStdString();
    out.seconds = milliseconds_->value() / 1000.0;
    for (int row = 0; row < supplies_->rowCount(); ++row) {
        const auto net = qobject_cast<QComboBox*>(supplies_->cellWidget(row, 0))->currentText();
        if (!net.isEmpty()) {
            out.supplies.push_back({net.toStdString(), qobject_cast<QDoubleSpinBox*>(supplies_->cellWidget(row, 1))->value()});
        }
    }
    for (std::size_t i = 0; i < firmware_.size(); ++i) {
        if (!firmware_[i].hex.empty()) {
            out.firmware.push_back(firmware_[i]);
            out.firmware.back().hertz = qobject_cast<QDoubleSpinBox*>(programs_->cellWidget(static_cast<int>(i), 2))->value() * 1e6;
        }
    }
    for (int row = 0; row < static_cast<int>(operable_.size()); ++row) {
        const auto operation = OperationIn(row);
        const auto index = static_cast<std::size_t>(row);
        if (isSaved_[index] || operation.IsTimed() || std::abs(operation.position - operable_[index].position) > 1e-6) {
            out.operations.push_back(operation);
        }
    }
    return out;
}

void CircuitDialog::Start() {
    for (int row = 0; row < static_cast<int>(operable_.size()); ++row) {
        const auto* position = qobject_cast<QComboBox*>(operations_->cellWidget(row, 1));
        if (position && position->currentIndex() == 2 && !OperationIn(row).IsTimed()) {
            message_->setText(tr("%1 must be pressed until a later time than from when.").arg(Text(operable_[static_cast<std::size_t>(row)].reference)));
            return;
        }
    }
    if (permission_ && !IsAllowed()) {
        message_->setText(tr("The program of the Raspberry Pi would really run on this computer. Read it with Show Program, and allow it if you trust it."));
        return;
    }
    auto circuit = electronics::BuildCircuit(device_, Setup());
    if (!circuit) {
        message_->setText(Text(circuit.error) + QLatin1Char('.'));
        return;
    }
    start_->setEnabled(false);
    if (heat_) {
        heat_->setEnabled(false);
    }
    message_->setText(tr("Simulating…"));
    // Another program takes much longer than the circuit alone.
    const bool isSlow = std::ranges::any_of(circuit.value.controllers, [](const auto& c) { return !c.hex.empty(); });
    const auto limit = std::chrono::minutes(isSlow ? 10 : 2);
    using Simulator = electronics::ChipSimulator;
    const auto folder = [](Simulator simulator) { return SimulatorFolder(NamesOf(simulator).folder); };
    const electronics::SimulatorPlaces places{folder(Simulator::Renode), folder(Simulator::Node), folder(Simulator::Python), permission_ != nullptr};
    running_ = std::async(std::launch::async, [circuit = std::move(circuit.value), program = program_, limit, places]() mutable {
        auto result = electronics::RunCircuit(program, circuit, limit, places);
        return Run{std::move(circuit), std::move(result)};
    });
    poll_->start();
}

void CircuitDialog::Finish() {
    if (running_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    poll_->stop();
    auto run = running_.get();
    start_->setEnabled(true);
    if (closing_) {
        QDialog::reject();
        return;
    }
    ShowNotes(run.circuit);
    if (!run.result) {
        message_->setText(Text(run.result.error) + QLatin1Char('.'));
        return;
    }
    // The graph points into the old result until ShowResult gives it the new one.
    graph_->Show(nullptr, {});
    screen_->Show(nullptr);
    result_ = std::move(run.result.value);
    ShowResult();
    if (heat_) {
        heat_->setEnabled(true);
    }
}

void CircuitDialog::ShowResult() {
    // Keeps the choice of connections between two simulations. At first it shows the supplies.
    QStringList checked;
    for (int i = 0; i < netList_->count(); ++i) {
        if (netList_->item(i)->checkState() == Qt::Checked) {
            checked << netList_->item(i)->text();
        }
    }
    if (netList_->count() == 0) {
        for (const auto& supply : Setup().supplies) {
            checked << Text(supply.net);
        }
        // Then connections with a name of their own. KiCad starts those of one sheet with a slash,
        // so the ones without are used in the whole circuit.
        for (const bool everywhere : {true, false}) {
            for (const auto& name : nets_) {
                const bool isNamed = !name.startsWith(QStringLiteral("Net-")) && !name.contains(QStringLiteral("/Net-")) && name.startsWith(QLatin1Char('/')) != everywhere;
                if (checked.size() < 4 && isNamed && name != ground_->currentText() && !checked.contains(name)) {
                    checked << name;
                }
            }
        }
    }
    {
        const QSignalBlocker quiet(netList_);
        netList_->clear();
        for (const auto& net : nets_) {
            if (result_.volts.contains(net.toStdString()) && net != ground_->currentText()) {
                auto* item = new QListWidgetItem(net, netList_);
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                item->setCheckState(checked.contains(net) ? Qt::Checked : Qt::Unchecked);
            }
        }
    }
    ShowGraph();

    auto parts = result_.parts;
    std::ranges::stable_partition(parts, [](const electronics::PartResult& p) { return p.overLimit; });
    parts_->clear();
    int over = 0;
    for (const auto& part : parts) {
        QString limit;
        switch (part.limitOf) {
            case electronics::CircuitPart::Limit::Power: limit = WithUnit(part.limit, QStringLiteral("W")); break;
            case electronics::CircuitPart::Limit::Current: limit = WithUnit(part.limit, QStringLiteral("A")); break;
            case electronics::CircuitPart::Limit::Voltage: limit = WithUnit(part.limit, QStringLiteral("V")); break;
            case electronics::CircuitPart::Limit::None: break;
        }
        auto* row = new QTreeWidgetItem(
            parts_, {Text(part.reference), Text(part.description), Text(part.state), WithUnit(part.peakVoltage, QStringLiteral("V")),
                     WithUnit(part.peakCurrent, QStringLiteral("A")), WithUnit(part.averageCurrent, QStringLiteral("A")),
                     part.averagePower ? WithUnit(*part.averagePower, QStringLiteral("W")) : QString(),
                     part.overLimit ? tr("Over %1").arg(limit) : limit});
        if (part.overLimit) {
            ++over;
            for (int column = 0; column < parts_->columnCount(); ++column) {
                row->setForeground(column, QColor(0xd0, 0x30, 0x20));
            }
        }
    }
    pages_->setTabText(1, over > 0 ? tr("Components (%1 over limit)").arg(over) : tr("Components"));
    message_->setText(over > 0 ? tr("Done. %n component(s) get more than their limit.", nullptr, over) : tr("Done. No simulated component is over its limit."));
    for (const auto& note : result_.notes) {
        message_->setText(message_->text() + QLatin1Char(' ') + Text(note));
    }
    {
        const QSignalBlocker quiet(screenList_);
        const QString chosen = screenList_->currentText();
        screenList_->clear();
        for (const auto& screen : result_.screens) {
            screenList_->addItem(Text(screen.reference));
        }
        screenList_->setCurrentIndex(std::max(0, screenList_->findText(chosen)));
    }
    const int page = pages_->indexOf(screenPage_);
    if (result_.screens.empty()) {
        pages_->removeTab(page); // Does nothing for -1
    } else {
        if (page < 0) {
            pages_->addTab(screenPage_, tr("Displays"));
        }
        screen_->Show(&result_.screens[static_cast<std::size_t>(screenList_->currentIndex())]);
        ShowScreens();
    }
    if (serial_) {
        QString text;
        for (const auto& [reference, sent] : result_.serial) {
            if (firmware_.size() > 1) {
                text += Text(reference) + QStringLiteral(":\n");
            }
            text += Text(sent) + QLatin1Char('\n');
        }
        serial_->setPlainText(text);
    }
}

void CircuitDialog::ShowGraph() {
    std::vector<CircuitGraph::Line> lines;
    const QSignalBlocker quiet(netList_);
    for (int i = 0; i < netList_->count(); ++i) {
        auto* item = netList_->item(i);
        const auto volts = result_.volts.find(item->text().toStdString());
        if (item->checkState() == Qt::Checked && volts != result_.volts.end()) {
            const QColor color = CircuitGraph::LineColor(static_cast<int>(lines.size()));
            item->setForeground(color);
            lines.push_back({item->text(), color, &volts->second});
        } else {
            item->setData(Qt::ForegroundRole, QVariant());
        }
    }
    graph_->Show(&result_.seconds, std::move(lines));
}

void CircuitDialog::ShowNotes(const electronics::Circuit& circuit) {
    QString text = QStringLiteral("<p>") +
                   tr("The models are typical for each kind of component. They are not the data of its manufacturer, so check important values "
                      "against the data sheet and a real board.") +
                   QStringLiteral("</p>");
    const auto list = [&text](const QString& title, const QStringList& items) {
        if (!items.isEmpty()) {
            text += QStringLiteral("<h4>") + title.toHtmlEscaped() + QStringLiteral("</h4><ul>");
            for (const auto& item : items) {
                text += QStringLiteral("<li>") + item.toHtmlEscaped() + QStringLiteral("</li>");
            }
            text += QStringLiteral("</ul>");
        }
    };
    QStringList items;
    for (const auto& item : warnings_) {
        items << Text(item);
    }
    list(tr("Check the wiring"), items);
    items.clear();
    for (const auto& item : circuit.leftOut) {
        items << Text(item.reference) + QStringLiteral(": ") + Text(item.reason) + QLatin1Char('.');
    }
    list(tr("Not simulated"), items);
    items.clear();
    for (const auto& item : circuit.assumptions) {
        items << Text(item);
    }
    list(tr("Assumptions"), items);
    notes_->setHtml(text);
    pages_->setTabText(2, circuit.leftOut.empty() ? tr("What is simulated") : tr("What is simulated (%1 left out)").arg(circuit.leftOut.size()));
}

void CircuitDialog::reject() {
    if (running_.valid()) {
        closing_ = true;
        message_->setText(tr("Closing when the simulation has ended…"));
        return;
    }
    QDialog::reject();
}

} // namespace spark3d::ui::desktop
