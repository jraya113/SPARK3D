#include "harness_dialog.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"

#include "spark3d/document/wire_list.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

enum ConnectorColumn { kName, kEnd, kKind, kPins, kPart, kConnectorColumns };
enum WireColumn { kWire, kFrom, kFromPin, kTo, kToPin, kArea, kColor, kSignal, kLength, kWireColumns };

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

QTableWidgetItem* Put(QTableWidget* table, int row, int column, const QString& text) {
    auto* item = new QTableWidgetItem(text);
    table->setItem(row, column, item);
    return item;
}

QString AreaText(double area) {
    return QLocale().toString(area, 'g', 4) + QStringLiteral(" mm²");
}

} // namespace

HarnessDialog::HarnessDialog(generators::HarnessPlan plan, QStringList ends, LengthsOf lengthsOf, document::LengthUnit unit, bool isNew, QWidget* parent)
    : QDialog(parent), plan_(std::move(plan)), ends_(std::move(ends)), lengthsOf_(std::move(lengthsOf)), unit_(unit), isNew_(isNew) {
    setObjectName(QStringLiteral("harnessDialog"));
    setWindowTitle(tr("Wires and Pins"));
    resize(980, 620);
    auto* layout = new QVBoxLayout(this);
    const auto makeTable = [this](const char* name, const QStringList& headings) {
        auto* table = new QTableWidget(0, static_cast<int>(headings.size()), this);
        table->setObjectName(QString::fromLatin1(name));
        table->setHorizontalHeaderLabels(headings);
        table->verticalHeader()->hide();
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        return table;
    };
    const auto makeButton = [this](const char* name, const QString& text, QHBoxLayout* row) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        row->addWidget(button);
        return button;
    };

    layout->addWidget(new QLabel(tr("Connectors"), this));
    connectors_ = makeTable("harnessConnectors", {tr("Name"), tr("At"), tr("Type"), tr("Pins"), tr("Part number")});
    connectors_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    connectors_->horizontalHeader()->setSectionResizeMode(kEnd, QHeaderView::ResizeToContents);
    connectors_->horizontalHeader()->setSectionResizeMode(kKind, QHeaderView::ResizeToContents);
    connectors_->horizontalHeaderItem(kPins)->setToolTip(tr("Names with commas between them, such as 1-4, GND"));
    layout->addWidget(connectors_, 2);
    auto* row = new QHBoxLayout;
    addConnector_ = makeButton("addConnector", tr("Add Connector"), row);
    auto* removeConnector = makeButton("removeConnector", tr("Remove Connector"), row);
    row->addStretch();
    layout->addLayout(row);

    layout->addWidget(new QLabel(tr("Wires"), this));
    wires_ = makeTable("harnessWires", {tr("Wire"), tr("From"), tr("Pin"), tr("To"), tr("Pin"), tr("Copper"), tr("Color"), tr("Signal"), tr("Length")});
    wires_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    wires_->horizontalHeaderItem(kArea)->setToolTip(tr("In mm², or as a gauge such as 18 AWG"));
    layout->addWidget(wires_, 3);
    row = new QHBoxLayout;
    auto* addWire = makeButton("addHarnessWire", tr("Add Wire"), row);
    auto* removeWire = makeButton("removeHarnessWire", tr("Remove Wire"), row);
    row->addStretch();
    auto* load = makeButton("loadWireList", tr("Load Wire List…"), row);
    load->setToolTip(tr("Takes the wires from a spreadsheet with the columns Wire, From, From pin, To, To pin, Size, Color and Signal"));
    save_ = makeButton("saveHarnessWires", tr("Save Wire List…"), row);
    layout->addLayout(row);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("harnessMessage"));
    message_->setWordWrap(true);
    layout->addWidget(message_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(addConnector_, &QPushButton::clicked, this, &HarnessDialog::AddConnector);
    connect(removeConnector, &QPushButton::clicked, this, &HarnessDialog::RemoveConnector);
    connect(addWire, &QPushButton::clicked, this, &HarnessDialog::AddWire);
    connect(removeWire, &QPushButton::clicked, this, &HarnessDialog::RemoveWires);
    connect(connectors_, &QTableWidget::cellChanged, this, &HarnessDialog::ConnectorEdited);
    connect(wires_, &QTableWidget::cellChanged, this, &HarnessDialog::WireEdited);
    const QString filter = document::CanUseExcelFiles() ? tr("Spreadsheets (*.xlsx *.csv)") : tr("CSV Files (*.csv)");
    connect(load, &QPushButton::clicked, this, [this, filter]() {
        if (const QString file = files::OpenFileName(this, tr("Load Wire List"), QString(), filter); !file.isEmpty()) {
            LoadList(file);
        }
    });
    connect(save_, &QPushButton::clicked, this, [this]() {
        const QString filters = document::CanUseExcelFiles() ? tr("CSV Files (*.csv);;Excel Files (*.xlsx)") : tr("CSV Files (*.csv)");
        if (const QString file = files::SaveFileName(this, tr("Save Wire List"), QStringLiteral("wire-list.csv"), filters); !file.isEmpty()) {
            SaveList(file);
        }
    });

    FillConnectors();
    FillWires();
    Check();
}

QComboBox* HarnessDialog::List(QTableWidget* table, int row, int column, const QStringList& items, int index) {
    auto* list = new QComboBox(table);
    list->addItems(items);
    list->setCurrentIndex(index);
    table->setCellWidget(row, column, list);
    // Rows are never moved: both tables are filled again when one goes.
    connect(list, &QComboBox::currentIndexChanged, this, [this, table, row, column]() {
        if (table == connectors_) {
            ConnectorEdited(row, column);
        } else {
            WireEdited(row, column);
        }
    });
    return list;
}

void HarnessDialog::FillConnectors() {
    const QScopedValueRollback guard(filling_, true);
    connectors_->setRowCount(0);
    connectors_->setRowCount(static_cast<int>(plan_.connectors.size()));
    int row = 0;
    for (const auto& c : plan_.connectors) {
        Put(connectors_, row, kName, Text(c.name));
        List(connectors_, row, kEnd, ends_, c.end < ends_.size() ? c.end : -1);
        List(connectors_, row, kKind, {tr("Loose wires"), tr("One row"), tr("Two rows"), tr("Round")}, static_cast<int>(c.kind));
        Put(connectors_, row, kPins, Text(generators::PinsText(c.pins)));
        Put(connectors_, row, kPart, Text(c.part));
        ++row;
    }
    addConnector_->setEnabled(plan_.connectors.size() < static_cast<std::size_t>(ends_.size()));
}

void HarnessDialog::ShowPins(QComboBox* list, int connector, const std::string& pin) {
    const QScopedValueRollback guard(filling_, true);
    list->clear();
    list->setPlaceholderText(tr("Choose"));
    if (connector < 0 || connector >= static_cast<int>(plan_.connectors.size())) {
        return;
    }
    const auto& pins = plan_.connectors[static_cast<std::size_t>(connector)].pins;
    for (const auto& each : pins) {
        list->addItem(Text(each));
    }
    const auto it = std::find(pins.begin(), pins.end(), pin);
    list->setCurrentIndex(it == pins.end() ? -1 : static_cast<int>(it - pins.begin()));
}

void HarnessDialog::FillWires() {
    const QScopedValueRollback guard(filling_, true);
    QStringList names;
    for (const auto& c : plan_.connectors) {
        names << Text(c.name);
    }
    wires_->setRowCount(0);
    wires_->setRowCount(static_cast<int>(plan_.wires.size()));
    int row = 0;
    for (const auto& w : plan_.wires) {
        Put(wires_, row, kWire, Text(w.name));
        List(wires_, row, kFrom, names, w.from);
        ShowPins(List(wires_, row, kFromPin, {}, -1), w.from, w.fromPin);
        List(wires_, row, kTo, names, w.to);
        ShowPins(List(wires_, row, kToPin, {}, -1), w.to, w.toPin);
        Put(wires_, row, kArea, AreaText(w.area));
        Put(wires_, row, kColor, Text(w.color));
        Put(wires_, row, kSignal, Text(w.signal));
        auto* length = Put(wires_, row, kLength, QString());
        length->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        length->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        ++row;
    }
}

void HarnessDialog::ConnectorEdited(int row, int column) {
    if (filling_ || row >= static_cast<int>(plan_.connectors.size())) {
        return;
    }
    isNew_ = false;
    auto& connector = plan_.connectors[static_cast<std::size_t>(row)];
    const auto text = [&]() { return connectors_->item(row, column)->text().trimmed().toStdString(); };
    const auto index = [&]() { return qobject_cast<QComboBox*>(connectors_->cellWidget(row, column))->currentIndex(); };
    switch (column) {
    case kName: connector.name = text(); break;
    case kPart: connector.part = text(); break;
    case kKind: connector.kind = static_cast<generators::ConnectorKind>(std::max(0, index())); break;
    case kEnd: {
        const int before = std::exchange(connector.end, index());
        // Whoever was there takes the other end.
        for (std::size_t i = 0; i < plan_.connectors.size(); ++i) {
            if (static_cast<int>(i) != row && plan_.connectors[i].end == connector.end) {
                plan_.connectors[i].end = before;
                const QScopedValueRollback guard(filling_, true);
                qobject_cast<QComboBox*>(connectors_->cellWidget(static_cast<int>(i), kEnd))->setCurrentIndex(before);
            }
        }
        break;
    }
    case kPins: {
        const auto before = std::exchange(connector.pins, generators::PinsFrom(text()));
        if (before.size() == connector.pins.size()) { // The pins have new names, and the wires stay in them.
            const auto rename = [&](std::string& pin) {
                const auto it = std::find(before.begin(), before.end(), pin);
                if (it != before.end()) {
                    pin = connector.pins[static_cast<std::size_t>(it - before.begin())];
                }
            };
            for (auto& wire : plan_.wires) {
                if (wire.from == row) {
                    rename(wire.fromPin);
                }
                if (wire.to == row) {
                    rename(wire.toPin);
                }
            }
        }
        break;
    }
    default: break;
    }
    if (column == kName || column == kPins) {
        FillWires();
    }
    Check();
}

void HarnessDialog::WireEdited(int row, int column) {
    if (filling_ || row >= static_cast<int>(plan_.wires.size())) {
        return;
    }
    isNew_ = false;
    auto& wire = plan_.wires[static_cast<std::size_t>(row)];
    const auto text = [&]() { return wires_->item(row, column)->text().trimmed().toStdString(); };
    const auto list = [&](int which) { return qobject_cast<QComboBox*>(wires_->cellWidget(row, which)); };
    switch (column) {
    case kWire: wire.name = text(); break;
    case kColor: wire.color = text(); break;
    case kSignal: wire.signal = text(); break;
    case kFrom:
        wire.from = list(kFrom)->currentIndex();
        ShowPins(list(kFromPin), wire.from, wire.fromPin);
        break;
    case kTo:
        wire.to = list(kTo)->currentIndex();
        ShowPins(list(kToPin), wire.to, wire.toPin);
        break;
    case kFromPin: wire.fromPin = list(kFromPin)->currentText().toStdString(); break;
    case kToPin: wire.toPin = list(kToPin)->currentText().toStdString(); break;
    case kArea: {
        wire.area = generators::ReadWireArea(text(), false).value_or(0.0);
        if (wire.area > 0.0) {
            const QScopedValueRollback guard(filling_, true);
            wires_->item(row, kArea)->setText(AreaText(wire.area));
        }
        break;
    }
    default: return;
    }
    Check();
}

void HarnessDialog::AddConnector() {
    std::set<int> taken;
    std::set<std::string> names;
    for (const auto& c : plan_.connectors) {
        taken.insert(c.end);
        names.insert(c.name);
    }
    int end = 0;
    while (taken.contains(end)) {
        ++end;
    }
    int number = 1;
    while (names.contains("J" + std::to_string(number))) {
        ++number;
    }
    plan_.connectors.push_back({"J" + std::to_string(number), end, generators::ConnectorKind::OneRow, {}, {"1"}});
    FillConnectors();
    FillWires();
    Check();
}

void HarnessDialog::RemoveConnector() {
    const int row = connectors_->currentRow();
    if (row < 0) {
        message_->setText(tr("Click the connector to remove first."));
        return;
    }
    if (std::any_of(plan_.wires.begin(), plan_.wires.end(), [&](const auto& w) { return w.from == row || w.to == row; })) {
        message_->setText(tr("Wires still go to %1. Remove them first.").arg(connectors_->item(row, kName)->text()));
        return;
    }
    plan_.connectors.erase(plan_.connectors.begin() + row);
    for (auto& wire : plan_.wires) {
        wire.from -= wire.from > row ? 1 : 0;
        wire.to -= wire.to > row ? 1 : 0;
    }
    FillConnectors();
    FillWires();
    Check();
}

void HarnessDialog::AddWire() {
    if (plan_.connectors.size() < 2) {
        message_->setText(tr("A wire needs two connectors."));
        return;
    }
    generators::PlanWire wire;
    if (!plan_.wires.empty()) { // The next one usually goes the same way.
        const int row = wires_->currentRow() < 0 ? wires_->rowCount() - 1 : wires_->currentRow();
        const auto& like = plan_.wires[static_cast<std::size_t>(row)];
        wire.from = like.from;
        wire.to = like.to;
        wire.area = like.area;
    }
    const auto freePin = [&](int index) {
        if (index < 0) {
            return std::string();
        }
        auto& pins = plan_.connectors[static_cast<std::size_t>(index)].pins;
        std::set<std::string> used;
        for (const auto& w : plan_.wires) {
            used.insert(w.from == index ? w.fromPin : std::string());
            used.insert(w.to == index ? w.toPin : std::string());
        }
        for (const auto& pin : pins) {
            if (!used.contains(pin)) {
                return pin;
            }
        }
        std::size_t number = pins.size() + 1;
        while (std::find(pins.begin(), pins.end(), std::to_string(number)) != pins.end()) {
            ++number;
        }
        pins.push_back(std::to_string(number));
        return pins.back();
    };
    wire.fromPin = freePin(wire.from);
    wire.toPin = freePin(wire.to);
    std::set<std::string> names;
    for (const auto& w : plan_.wires) {
        names.insert(w.name);
    }
    int number = 1;
    while (names.contains("W" + std::to_string(number))) {
        ++number;
    }
    wire.name = "W" + std::to_string(number);
    plan_.wires.push_back(std::move(wire));
    FillConnectors();
    FillWires();
    wires_->setCurrentCell(wires_->rowCount() - 1, kWire);
    Check();
}

void HarnessDialog::RemoveWires() {
    std::set<int, std::greater<>> rows;
    for (const auto& index : wires_->selectionModel()->selectedRows()) {
        rows.insert(index.row());
    }
    if (rows.empty() && wires_->currentRow() >= 0) {
        rows.insert(wires_->currentRow());
    }
    if (rows.empty()) {
        message_->setText(tr("Click the wire to remove first."));
        return;
    }
    for (const int row : rows) {
        plan_.wires.erase(plan_.wires.begin() + row);
    }
    FillWires();
    Check();
}

bool HarnessDialog::LoadList(const QString& file) {
    auto list = document::ReadWireList(ToPath(PickedFile(file).ReadablePath()), isNew_ ? generators::HarnessPlan{} : plan_, static_cast<int>(ends_.size()));
    if (!list) {
        message_->setText(tr("The list was not used. %1.").arg(Text(list.error)));
        return false;
    }
    plan_ = std::move(list.value.plan);
    isNew_ = false;
    notes_.clear();
    for (const auto& note : list.value.notes) {
        notes_ << Text(note);
    }
    FillConnectors();
    FillWires();
    Check();
    return true;
}

bool HarnessDialog::SaveList(const QString& file) {
    const auto saved = WritePickedFile(file, [this](const std::filesystem::path& path) { return document::WriteWireList(plan_, lengths_, path); });
    message_->setText(saved ? tr("Saved the wire list.") : Text(saved.error) + QLatin1Char('.'));
    return saved.ok;
}

void HarnessDialog::Check() {
    auto problem = generators::ProblemOf(plan_, static_cast<int>(ends_.size()));
    lengths_.clear();
    if (!problem) {
        auto lengths = lengthsOf_(plan_);
        if (lengths) {
            lengths_ = std::move(lengths.value);
        } else {
            problem = lengths.error;
        }
    }
    {
        const QScopedValueRollback guard(filling_, true);
        for (int row = 0; row < wires_->rowCount(); ++row) {
            const auto index = static_cast<std::size_t>(row);
            wires_->item(row, kLength)->setText(index < lengths_.size() ? viewport::LengthText(lengths_[index], unit_, 1) : QString());
        }
    }
    ok_->setEnabled(!problem);
    save_->setEnabled(!problem);
    QStringList lines = notes_;
    if (problem) {
        lines.prepend(Text(*problem));
    } else {
        for (const auto& note : generators::NotesOn(plan_)) {
            lines << Text(note);
        }
    }
    constexpr qsizetype kShown = 4;
    const auto more = lines.size() - kShown;
    message_->setText(lines.mid(0, kShown).join(QStringLiteral(".\n")) + (lines.isEmpty() ? QString() : QStringLiteral(".")) +
                      (more > 0 ? tr("\nand %1 more").arg(more) : QString()));
}

} // namespace spark3d::ui::desktop
