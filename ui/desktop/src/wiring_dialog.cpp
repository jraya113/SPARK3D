#include "wiring_dialog.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "value_box.hpp"

#include "spark3d/generators/routes.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

enum Column { kFrom, kTo, kCable, kArea, kLength, kColumns };

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

kernel::Vec3 InAssembly(const kernel::Plane3& place, const kernel::Vec3& p) {
    const auto& x = place.xDir;
    const auto& z = place.normal;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    return {place.origin.x + p.x * x.x + p.y * y.x + p.z * z.x, place.origin.y + p.x * x.y + p.y * y.y + p.z * z.y,
            place.origin.z + p.x * x.z + p.y * y.z + p.z * z.z};
}

/// The sizes for hand-made connections, and those that a harness can have.
std::vector<double> Areas() {
    std::vector<double> areas{0.08, 0.14, 0.25};
    for (const auto& size : generators::WireSizes()) {
        areas.push_back(size.area);
    }
    return areas;
}

} // namespace

void WiringDialog::FindContacts(const std::map<std::string, kernel::Plane3>& places) {
    for (const auto& placed : devices_) {
        const auto place = places.find(placed.id);
        for (const auto* connector : placed.device.Connectors()) {
            std::set<std::string> numbers; // Several pads can be one pin.
            for (const auto& pin : connector->pins) {
                if (pin.number.empty() || !numbers.insert(pin.number).second) {
                    continue;
                }
                const auto at = place == places.end() ? pin.position : InAssembly(place->second, pin.position);
                ends_.push_back({{placed.id, connector->reference, pin.number}, at, static_cast<int>(connectorNames_.size())});
                QString name = Text(placed.name + "  " + connector->reference + "." + pin.number);
                if (const auto& net = pin.net; !net.empty() && !net.starts_with("unconnected-")) {
                    name += QStringLiteral("  (") + Text(net) + QLatin1Char(')');
                }
                endNames_ << name;
            }
            connectorNames_ << Text(placed.name + "  " + connector->reference + (connector->value.empty() ? "" : "  " + connector->value));
        }
    }
}

QPushButton* WiringDialog::AddConnectorRow(QVBoxLayout* layout) {
    auto* whole = new QHBoxLayout;
    whole->addWidget(new QLabel(tr("Connect two plugs:"), this));
    const auto connectorList = [this](const char* name) {
        auto* list = new QComboBox(this);
        list->setObjectName(QString::fromLatin1(name));
        list->addItems(connectorNames_);
        return list;
    };
    first_ = connectorList("firstConnector");
    second_ = connectorList("secondConnector");
    second_->setCurrentIndex(static_cast<int>(connectorNames_.size()) - 1);
    whole->addWidget(first_, 1);
    whole->addWidget(second_, 1);
    auto* all = new QPushButton(tr("Connect Pin by Pin"), this);
    all->setObjectName(QStringLiteral("connectAllPins"));
    all->setToolTip(tr("Adds a wire between each two pins with the same number"));
    whole->addWidget(all);
    layout->addLayout(whole);
    return all;
}

WiringDialog::WiringDialog(
    const std::vector<electronics::PlacedDevice>& devices,
    const std::map<std::string, kernel::Plane3>& places,
    std::vector<document::HarnessWireInfo> cables,
    std::vector<electronics::Wire> wires,
    document::LengthUnit unit,
    QWidget* parent)
    : QDialog(parent), devices_(devices), cables_(std::move(cables)), unit_(unit) {
    setObjectName(QStringLiteral("wiringDialog"));
    setWindowTitle(tr("Wiring"));
    resize(980, 480);
    FindContacts(places);

    auto* layout = new QVBoxLayout(this);
    table_ = new QTableWidget(0, kColumns, this);
    table_->setObjectName(QStringLiteral("wiringTable"));
    table_->setHorizontalHeaderLabels({tr("From"), tr("To"), tr("Runs in"), tr("Copper"), tr("Length")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(kArea, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(kLength, QHeaderView::ResizeToContents);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    layout->addWidget(table_, 1);

    auto* edit = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add Wire"), this);
    add->setObjectName(QStringLiteral("addWire"));
    auto* remove = new QPushButton(tr("Remove"), this);
    remove->setObjectName(QStringLiteral("removeWire"));
    edit->addWidget(add);
    edit->addWidget(remove);
    edit->addStretch();
    auto* save = new QPushButton(tr("Save Wire List…"), this);
    save->setObjectName(QStringLiteral("saveWireList"));
    save->setToolTip(tr("Saves a table with the ends, the copper and the length of each wire"));
    edit->addWidget(save);
    connect(save, &QPushButton::clicked, this, [this]() {
        const QString file = files::SaveFileName(this, tr("Save Wire List"), QStringLiteral("wire-list.csv"), tr("Table (*.csv)"));
        if (!file.isEmpty()) {
            SaveList(file);
        }
    });
    layout->addLayout(edit);

    auto all = AddConnectorRow(layout);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("wiringMessage"));
    message_->setWordWrap(true);
    layout->addWidget(message_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    for (auto* button : {add, remove, all, save}) {
        button->setAutoDefault(false);
    }
    const bool canConnect = ends_.size() > 1;
    add->setEnabled(canConnect);
    all->setEnabled(connectorNames_.size() > 1);
    connect(add, &QPushButton::clicked, this, [this]() {
        // From the first pin to the first one on another device
        const auto other = std::ranges::find_if(ends_, [this](const End& e) { return e.end.device != ends_.front().end.device; });
        AddWire(0, other == ends_.end() ? 1 : static_cast<int>(other - ends_.begin()));
        Check();
    });
    connect(remove, &QPushButton::clicked, this, &WiringDialog::RemoveRow);
    connect(all, &QPushButton::clicked, this, &WiringDialog::ConnectAllPins);

    for (const auto& wire : wires) {
        AddRow(wire);
    }
    Check();
}

int WiringDialog::IndexOf(const electronics::WireEnd& end) const {
    const auto it = std::ranges::find(ends_, end, &End::end);
    return it == ends_.end() ? -1 : static_cast<int>(it - ends_.begin());
}

QComboBox* WiringDialog::MakeEndList(const electronics::WireEnd& chosen) {
    auto* list = new QComboBox(table_);
    list->addItems(endNames_);
    list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    list->setMinimumContentsLength(12);
    list->setPlaceholderText(tr("Not there any more"));
    list->setCurrentIndex(IndexOf(chosen));
    return list;
}

void WiringDialog::AddWire(int from, int to) {
    const auto& a = ends_[static_cast<std::size_t>(from)];
    const auto& b = ends_[static_cast<std::size_t>(to)];
    // A wire is never quite straight. This is only a start for the user to correct.
    const double straight = std::hypot(a.position.x - b.position.x, a.position.y - b.position.y, a.position.z - b.position.z);
    const double length = std::max(20.0, std::ceil(straight * 1.2 / 10.0) * 10.0);
    AddRow({a.end, b.end, 0.5, length / 1000.0});
}

void WiringDialog::AddRow(const electronics::Wire& wire) {
    const int row = table_->rowCount();
    table_->insertRow(row);
    wires_.push_back(wire);
    table_->setCellWidget(row, kFrom, MakeEndList(wire.from));
    table_->setCellWidget(row, kTo, MakeEndList(wire.to));

    auto* cable = new QComboBox(table_);
    cable->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cable->setMinimumContentsLength(10);
    cable->setPlaceholderText(tr("Harness is gone"));
    cable->addItem(tr("On its own"));
    int chosen = wire.harness.empty() ? 0 : -1;
    for (const auto& c : cables_) {
        if (c.harness == wire.harness && c.wire == wire.harnessWire) {
            chosen = cable->count();
        }
        cable->addItem(c.label.empty() ? tr("%1, wire %2").arg(Text(c.name)).arg(c.wire + 1) : Text(c.name + ", " + c.label));
    }
    cable->setCurrentIndex(chosen);
    table_->setCellWidget(row, kCable, cable);

    auto* area = new QComboBox(table_);
    auto sizes = Areas();
    if (std::ranges::find(sizes, wire.area) == sizes.end()) {
        sizes.push_back(wire.area);
        std::ranges::sort(sizes);
    }
    for (const double size : sizes) {
        area->addItem(QLocale().toString(size) + tr(" mm²"), size);
    }
    area->setCurrentIndex(area->findData(wire.area));
    table_->setCellWidget(row, kArea, area);

    auto* length = new ValueBox({}, table_);
    length->setRange(1.0, 1e6);
    length->setDecimals(1);
    length->ShowAsLength(unit_);
    length->setValue(wire.meters * 1000.0);
    table_->setCellWidget(row, kLength, length);
    ShowCable(row);

    // The row of a widget changes when one above it is removed.
    const auto changed = [this, cable]() {
        for (int r = 0; r < table_->rowCount(); ++r) {
            if (table_->cellWidget(r, kCable) == cable) {
                ReadRow(r);
                ShowCable(r);
                Check();
                return;
            }
        }
    };
    for (const int column : {kFrom, kTo, kCable, kArea}) {
        connect(qobject_cast<QComboBox*>(table_->cellWidget(row, column)), &QComboBox::currentIndexChanged, this, changed);
    }
    connect(length, &QDoubleSpinBox::valueChanged, this, changed);
}

void WiringDialog::ReadRow(int row) {
    auto& wire = wires_[static_cast<std::size_t>(row)];
    const auto index = [this, row](int column) { return qobject_cast<QComboBox*>(table_->cellWidget(row, column))->currentIndex(); };
    if (const int from = index(kFrom); from >= 0) {
        wire.from = ends_[static_cast<std::size_t>(from)].end;
    }
    if (const int to = index(kTo); to >= 0) {
        wire.to = ends_[static_cast<std::size_t>(to)].end;
    }
    if (const int cable = index(kCable); cable > 0) {
        const auto& c = cables_[static_cast<std::size_t>(cable - 1)];
        wire.harness = c.harness;
        wire.harnessWire = c.wire;
        wire.area = c.area;
        wire.meters = c.length / 1000.0;
    } else if (cable == 0) {
        wire.harness.clear();
        wire.harnessWire = 0;
        wire.area = qobject_cast<QComboBox*>(table_->cellWidget(row, kArea))->currentData().toDouble();
        wire.meters = qobject_cast<QDoubleSpinBox*>(table_->cellWidget(row, kLength))->value() / 1000.0;
    }
}

void WiringDialog::ShowCable(int row) {
    const int cable = qobject_cast<QComboBox*>(table_->cellWidget(row, kCable))->currentIndex();
    auto* area = qobject_cast<QComboBox*>(table_->cellWidget(row, kArea));
    auto* length = qobject_cast<QDoubleSpinBox*>(table_->cellWidget(row, kLength));
    area->setEnabled(cable == 0);
    length->setEnabled(cable == 0);
    if (cable <= 0) {
        return;
    }
    // The harness gives both.
    const auto& c = cables_[static_cast<std::size_t>(cable - 1)];
    const QSignalBlocker quietArea(area);
    const QSignalBlocker quietLength(length);
    if (area->findData(c.area) < 0) {
        area->addItem(QLocale().toString(c.area) + tr(" mm²"), c.area);
    }
    area->setCurrentIndex(area->findData(c.area));
    length->setValue(c.length);
    auto& wire = wires_[static_cast<std::size_t>(row)];
    wire.area = c.area;
    wire.meters = c.length / 1000.0;
}

void WiringDialog::RemoveRow() {
    const int row = table_->currentRow() < 0 ? table_->rowCount() - 1 : table_->currentRow();
    if (row < 0) {
        return;
    }
    table_->removeRow(row);
    wires_.erase(wires_.begin() + row);
    Check();
}

bool WiringDialog::SaveList(const QString& file) {
    std::map<std::string, std::string> harnesses;
    for (const auto& cable : cables_) {
        harnesses[cable.harness] = cable.name;
    }
    const auto text = QByteArray::fromStdString(electronics::WireListCsv(devices_, wires_, harnesses));
    if (const auto written = WritePickedText(file, text); !written) {
        message_->setText(tr("The file could not be written: %1").arg(QString::fromStdString(written.error)));
        return false;
    }
    message_->setText(tr("Saved the wire list."));
    return true;
}

void WiringDialog::ConnectAllPins() {
    const int first = first_->currentIndex();
    const int second = second_->currentIndex();
    if (first == second) {
        message_->setText(tr("Choose two different plugs."));
        return;
    }
    for (std::size_t a = 0; a < ends_.size(); ++a) {
        for (std::size_t b = 0; b < ends_.size(); ++b) {
            const bool fits = ends_[a].connector == first && ends_[b].connector == second && ends_[a].end.pin == ends_[b].end.pin;
            const bool isThere = std::ranges::any_of(wires_, [&](const electronics::Wire& w) {
                return (w.from == ends_[a].end && w.to == ends_[b].end) || (w.from == ends_[b].end && w.to == ends_[a].end);
            });
            if (fits && !isThere) {
                AddWire(static_cast<int>(a), static_cast<int>(b));
            }
        }
    }
    Check();
}

void WiringDialog::Check() {
    if (ends_.empty()) {
        message_->setText(tr("The devices in this assembly have no connectors. Spark Designer takes parts whose reference is J, P or CN and a number for connectors."));
        return;
    }
    const auto system = electronics::ConnectDevices(devices_, wires_);
    if (!system) {
        message_->setText(Text(system.error) + QLatin1Char('.'));
        return;
    }
    QStringList lines;
    for (const auto& note : system.value.notes) {
        lines << Text(note);
    }
    message_->setText(lines.join(QLatin1Char('\n')));
}

} // namespace spark3d::ui::desktop
