#include "circuit_dialog_parts.hpp"

#include "circuit_dialog.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "plc_editor.hpp"
#include "settings.hpp"

#include <QCheckBox>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <utility>

// The programs of the chips, the simulators that run them, and the permission that they need.
namespace spark3d::ui::desktop {

const SimulatorNames& NamesOf(electronics::ChipSimulator simulator) {
    static const SimulatorNames renode{"Renode", "renodeRow", "chooseRenode", kRenodeFolder, electronics::FindRenode, electronics::HasRenode};
    static const SimulatorNames node{"Node.js", "nodeRow", "chooseNode", kNodeFolder, electronics::FindNode, electronics::HasNode};
    static const SimulatorNames python{"Python", "pythonRow", "choosePython", kPythonFolder, electronics::FindPython, electronics::HasPython};
    return simulator == electronics::ChipSimulator::Renode ? renode : simulator == electronics::ChipSimulator::Node ? node : python;
}

std::filesystem::path SimulatorFolder(const char* key) {
    return Settings().value(QLatin1String(key)).toString().toStdU16String();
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

} // namespace spark3d::ui::desktop
