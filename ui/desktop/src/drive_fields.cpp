#include "drive_fields.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/aircraft/propeller_estimate.hpp"
#include "value_box.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QStringList>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kFewestBlades = 2;
constexpr int kMostBlades = 8;

QString Tr(const char* text) {
    return QCoreApplication::translate("DriveFields", text);
}

} // namespace

QString PropellerName(double diameterMm, double pitchMm, int blades) {
    const auto inches = [](double mm) { return QLocale().toString(mm / 25.4, 'g', 3); };
    const QString cross = QStringLiteral("×");
    return inches(diameterMm) + cross + inches(pitchMm) + cross + QString::number(blades);
}

void AddBatteryTypes(QComboBox* choice, aircraft::BatteryType type) {
    for (const auto& battery : aircraft::BatteryChemistries()) {
        choice->addItem(QString::fromUtf8(battery.name.data(), static_cast<qsizetype>(battery.name.size())),
                        static_cast<int>(battery.type));
    }
    choice->setCurrentIndex(std::max(0, choice->findData(static_cast<int>(type))));
}

aircraft::BatteryType BatteryTypeOf(const QComboBox* choice) {
    return static_cast<aircraft::BatteryType>(choice->currentData().toInt());
}

DriveFields::DriveFields(ParameterDialog& panel, double diameterMm, double pitchMm, int blades,
                         aircraft::BatteryType battery) {
    const double pitch = pitchMm > 0.0 ? pitchMm : aircraft::UsualPitchMm(diameterMm);
    diameter_ = panel.AddLength(QStringLiteral("propellerDiameter"), Tr("Propeller:"), diameterMm, 25.0, 1500.0);
    pitch_ = panel.AddLength(QStringLiteral("propellerPitch"), Tr("Pitch:"), pitch, 5.0, 2400.0);
    pitch_->setToolTip(Tr("How far the propeller would move in one turn without slip. It is the second number of its name"));
    QStringList counts;
    for (int i = kFewestBlades; i <= kMostBlades; ++i) {
        counts << QString::number(i);
    }
    blades_ = panel.AddChoice(QStringLiteral("propellerBlades"), Tr("Blades:"), counts);
    blades_->setCurrentIndex(std::clamp(blades > 0 ? blades : aircraft::UsualBlades(diameterMm), kFewestBlades, kMostBlades) - kFewestBlades);
    auto* name = panel.AddNote(QStringLiteral("propellerName"));
    // The panel can outlive this object, so its signals use the boxes themselves.
    const auto show = [name, diameter = diameter_, pitchBox = pitch_, count = blades_]() {
        name->setText(Tr("In shops: %1 inches").arg(PropellerName(diameter->value(), pitchBox->value(), count->currentIndex() + kFewestBlades)));
    };
    show();
    // A larger propeller of the same kind, until the user says otherwise.
    QObject::connect(diameter_, &QDoubleSpinBox::valueChanged, pitch_, [box = pitch_, ratio = pitch / diameterMm](double diameter) {
        if (!box->property("typed").toBool()) {
            const QSignalBlocker quiet(box);
            box->setValue(ratio * diameter);
        }
    });
    QObject::connect(pitch_, &QDoubleSpinBox::valueChanged, pitch_, [box = pitch_]() { box->setProperty("typed", true); });
    QObject::connect(diameter_, &QDoubleSpinBox::valueChanged, name, show);
    QObject::connect(pitch_, &QDoubleSpinBox::valueChanged, name, show);
    QObject::connect(blades_, &QComboBox::currentIndexChanged, name, show);
    battery_ = panel.AddChoice(QStringLiteral("batteryType"), Tr("Battery type:"), {});
    const QSignalBlocker quiet(battery_);
    AddBatteryTypes(battery_, battery);
}

double DriveFields::Diameter() const { return diameter_->value(); }

double DriveFields::Pitch() const { return pitch_->value(); }

int DriveFields::Blades() const { return blades_->currentIndex() + kFewestBlades; }

aircraft::BatteryType DriveFields::Battery() const { return BatteryTypeOf(battery_); }

} // namespace spark3d::ui::desktop
