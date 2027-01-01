#include "bought_drive_fields.hpp"

#include "aircraft_texts.hpp"
#include "drive_fields.hpp"
#include "spark3d/aircraft/bought_drive.hpp"
#include "spark3d/hobby/hobby_parts.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QScopedValueRollback>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStyle>

#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

using aircraft_texts::Mass;
using aircraft_texts::Text;

namespace {

constexpr int kOwnValues = -1;
constexpr double kMmPerInch = 25.4;

template <class Part>
void AddItem(QComboBox* choice, std::span<const Part> table, std::size_t at) {
    const auto& product = table[at].product;
    choice->addItem(Text(std::string(product.maker) + " " + std::string(product.model)), static_cast<int>(at));
    choice->setItemData(choice->count() - 1, Text(std::string(product.source)), Qt::ToolTipRole);
}

template <class Part>
void AddItems(QComboBox* choice, std::span<const Part> table) {
    for (std::size_t i = 0; i < table.size(); ++i) {
        AddItem(choice, table, i);
    }
}

} // namespace

BoughtDriveFields::BoughtDriveFields(const Boxes& boxes, SetWeight setWeight, QObject* parent)
    : QObject(parent), boxes_(boxes), setWeight_(std::move(setWeight)) {}

BoughtDriveFields::Row BoughtDriveFields::AddRow(QFormLayout* form, const char* name) {
    Row row{new QComboBox(form->parentWidget()), new QLabel(form->parentWidget())};
    row.choice->setObjectName(QLatin1String(name));
    row.choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    row.choice->setMinimumContentsLength(22);
    row.choice->addItem(tr("Own values"), kOwnValues);
    row.choice->setToolTip(tr("Fills in what the maker publishes. The parts are also in the Content Center"));
    row.note->setObjectName(QLatin1String(name) + QStringLiteral("Note"));
    row.note->setWordWrap(true);
    row.note->hide();
    form->insertRow(0, tr("From the library:"), row.choice);
    form->insertRow(1, row.note);
    return row;
}

void BoughtDriveFields::Show(const Row& row, const QStringList& notes) {
    row.note->setText(notes.join(QLatin1Char(' ')));
    // Forms squeeze their other rows when a text says that its height depends on its width, so it gets a fixed one. It
    // leaves room for the scroll bar, which may appear now.
    const int width = row.note->parentWidget()->layout()->contentsRect().width() - row.note->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    row.note->setFixedHeight(row.note->heightForWidth(width));
    QSizePolicy policy = row.note->sizePolicy();
    policy.setHeightForWidth(false);
    row.note->setSizePolicy(policy);
    row.note->setVisible(!notes.isEmpty());
}

void BoughtDriveFields::Connect(const Row& row, const std::vector<QObject*>& boxes, const std::function<QStringList(int)>& fill) {
    connect(row.choice, &QComboBox::currentIndexChanged, this, [this, row, fill]() {
        const QScopedValueRollback<bool> now(filling_, true);
        Show(row, fill(row.choice->currentData().toInt()));
    });
    const auto typed = [this, choice = row.choice]() {
        if (!filling_) {
            choice->setCurrentIndex(0);
        }
    };
    for (auto* box : boxes) {
        if (auto* number = qobject_cast<QDoubleSpinBox*>(box)) {
            connect(number, &QDoubleSpinBox::valueChanged, this, typed);
        } else if (auto* whole = qobject_cast<QSpinBox*>(box)) {
            connect(whole, &QSpinBox::valueChanged, this, typed);
        } else if (auto* list = qobject_cast<QComboBox*>(box)) {
            connect(list, &QComboBox::currentIndexChanged, this, typed);
        }
    }
}

void BoughtDriveFields::AddBattery(QFormLayout* form) {
    const Row row = AddRow(form, "libraryBattery");
    AddItems(row.choice, hobby::Batteries());
    Connect(row, {boxes_.batteryType, boxes_.cellVoltage, boxes_.capacity, boxes_.usablePart, boxes_.batteryResistance},
            [this](int at) { return FillBattery(at); });
    connect(boxes_.cells, &QSpinBox::valueChanged, this, [this, choice = row.choice]() {
        const int at = choice->currentData().toInt();
        if (filling_ || at == kOwnValues) {
            return;
        }
        if (aircraft::IsBareCell(hobby::Batteries()[static_cast<std::size_t>(at)])) {
            emit choice->currentIndexChanged(choice->currentIndex()); // A pack with more or fewer of them
        } else {
            choice->setCurrentIndex(0);
        }
    });
}

void BoughtDriveFields::AddMotor(QFormLayout* form, bool airplane) {
    motorRow_ = AddRow(form, "libraryMotor");
    const Row& row = motorRow_;
    const auto motors = hobby::Motors();
    const auto wanted = airplane ? hobby::MotorUse::Airplane : hobby::MotorUse::Drone;
    for (const bool first : {true, false}) { // Those for the other kind of aircraft come last.
        if (!first) {
            row.choice->insertSeparator(row.choice->count());
        }
        for (std::size_t i = 0; i < motors.size(); ++i) {
            if ((motors[i].use == wanted) == first) {
                AddItem(row.choice, motors, i);
            }
        }
    }
    Connect(row, {boxes_.turnsPerVolt, boxes_.resistance, boxes_.noLoad, boxes_.mostCurrent}, [this](int at) {
        const auto notes = FillMotor(at);
        Show(propellerRow_, NotesOfPropeller());
        return notes;
    });
}

void BoughtDriveFields::AddPropeller(QFormLayout* form) {
    propellerRow_ = AddRow(form, "libraryPropeller");
    const Row& row = propellerRow_;
    AddItems(row.choice, hobby::Propellers());
    Connect(row, {boxes_.propeller, boxes_.pitch, boxes_.blades}, [this](int at) {
        const auto notes = FillPropeller(at);
        Show(motorRow_, NotesOfMotor());
        return notes;
    });
}

QStringList BoughtDriveFields::FillBattery(int at) {
    if (at == kOwnValues) {
        return {};
    }
    const auto& chosen = hobby::Batteries()[static_cast<std::size_t>(at)];
    const auto battery = aircraft::BatteryFrom(chosen, boxes_.cells->value());
    boxes_.batteryType->setCurrentIndex(boxes_.batteryType->findData(static_cast<int>(battery.type)));
    boxes_.cells->setValue(battery.cells);
    boxes_.cellVoltage->setValue(battery.cellVoltage);
    boxes_.capacity->setValue(battery.capacityMah);
    boxes_.usablePart->setValue(100.0 * battery.usablePart);
    boxes_.batteryResistance->setValue(1000.0 * battery.resistanceOhm);
    QStringList notes;
    if (aircraft::IsBareCell(chosen)) {
        notes << tr("A pack of %n cells in series, without its wires.", nullptr, battery.cells);
    }
    if (!chosen.cellResistanceMilliohm) {
        notes << tr("The resistance is an estimate.");
    }
    if (const double kg = aircraft::WeightFrom(chosen, battery.cells); kg > 0.0) {
        notes << (setWeight_("Battery", kg) ? tr("It weighs %1, now also under Weights.") : tr("It weighs %1. Type that under Weights.")).arg(Mass(kg));
    }
    return notes;
}

QStringList BoughtDriveFields::FillMotor(int at) {
    motor_ = at == kOwnValues ? nullptr : &hobby::Motors()[static_cast<std::size_t>(at)];
    if (!motor_) {
        return {};
    }
    const aircraft::Motor before{boxes_.turnsPerVolt->value(), 1.0e-3 * boxes_.resistance->value(), boxes_.noLoad->value(), boxes_.mostCurrent->value()};
    const auto motor = aircraft::MotorFrom(*motor_, before);
    boxes_.turnsPerVolt->setValue(motor.turnsPerVolt);
    boxes_.resistance->setValue(1000.0 * motor.resistanceOhm);
    boxes_.noLoad->setValue(motor.noLoadCurrentA);
    boxes_.mostCurrent->setValue(motor.maxCurrentA);
    return NotesOfMotor();
}

QStringList BoughtDriveFields::NotesOfMotor() {
    if (!motor_) {
        return {};
    }
    QStringList notes;
    if (motor_->mostCells > 0) {
        notes << (motor_->leastCells == motor_->mostCells ? tr("For %1 cells.").arg(motor_->mostCells)
                                                          : tr("For %1 to %2 cells.").arg(motor_->leastCells).arg(motor_->mostCells));
    }
    QStringList missing;
    if (!motor_->resistanceOhm) {
        missing << tr("resistance");
    }
    if (!motor_->noLoadCurrentA) {
        missing << tr("current without load");
    }
    if (!motor_->maxCurrentA) {
        missing << tr("highest current");
    }
    if (!missing.isEmpty()) {
        notes << tr("Not published, so still the value from before: %1.").arg(missing.join(QStringLiteral(", ")));
    }
    notes << WeighMotorAndPropeller();
    return notes;
}

QStringList BoughtDriveFields::FillPropeller(int at) {
    propeller_ = at == kOwnValues ? nullptr : &hobby::Propellers()[static_cast<std::size_t>(at)];
    if (!propeller_) {
        return {};
    }
    boxes_.propeller->setValue(kMmPerInch * propeller_->diameterIn);
    boxes_.pitch->setValue(kMmPerInch * propeller_->pitchIn);
    boxes_.blades->setValue(propeller_->blades);
    return NotesOfPropeller();
}

QStringList BoughtDriveFields::NotesOfPropeller() {
    return propeller_ ? QStringList{WeighMotorAndPropeller()} : QStringList{};
}

QString BoughtDriveFields::WeighMotorAndPropeller() {
    const double motor = motor_ ? 1.0e-3 * motor_->product.weightG.value_or(0.0) : 0.0;
    const double propeller = propeller_ ? 1.0e-3 * propeller_->product.weightG.value_or(0.0) : 0.0;
    if (motor > 0.0 && propeller > 0.0) {
        const QString both = Mass(motor + propeller);
        return setWeight_("Motor and propeller", motor + propeller) ? tr("Motor and propeller weigh %1, now also under Weights.").arg(both)
                                                                    : tr("Motor and propeller weigh %1. Type that under Weights.").arg(both);
    }
    return tr("It weighs %1. Weights changes once motor and propeller are both from the library.").arg(Mass(motor + propeller));
}

} // namespace spark3d::ui::desktop
