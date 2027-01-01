#include "flight_units.hpp"

#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QSignalBlocker>

namespace spark3d::ui::desktop {

namespace {

constexpr double kMetersInFoot = 0.3048;

QString WithUnit(double value, int decimals, const QString& symbol) {
    return QString::number(value, 'f', decimals) + QLatin1Char(' ') + symbol;
}

void Show(QDoubleSpinBox* field, double least, double most, double value, const QString& symbol) {
    const QSignalBlocker quiet(field);
    field->setSuffix(QLatin1Char(' ') + symbol);
    field->setRange(least, most);
    field->setValue(value);
}

} // namespace

QString FlightUnits::HeightSymbol() const {
    return inFeet_ ? QCoreApplication::translate("spark3d::ui::desktop::FlightUnits", "ft")
                   : QCoreApplication::translate("spark3d::ui::desktop::FlightUnits", "m");
}

QString FlightUnits::SpeedSymbol() const {
    return inFeet_ ? QCoreApplication::translate("spark3d::ui::desktop::FlightUnits", "mph")
                   : QCoreApplication::translate("spark3d::ui::desktop::FlightUnits", "m/s");
}

QString FlightUnits::Height(double meters, int decimals) const {
    return WithUnit(meters / MetersInHeight(), decimals, HeightSymbol());
}

QString FlightUnits::Speed(double metersPerSecond, int decimals) const {
    return WithUnit(metersPerSecond / MetersPerSecondInSpeed(), decimals, SpeedSymbol());
}

QString FlightUnits::SlowSpeed(double metersPerSecond, int decimals) const {
    const QString text = Speed(metersPerSecond, decimals);
    return inFeet_ ? QCoreApplication::translate("spark3d::ui::desktop::FlightUnits", "%1 (%2 ft/s)")
                         .arg(text, QString::number(metersPerSecond / kMetersInFoot, 'f', decimals))
                   : text;
}

void FlightUnits::ShowHeight(QDoubleSpinBox* field, double least, double most, double meters) const {
    Show(field, least / MetersInHeight(), most / MetersInHeight(), meters / MetersInHeight(), HeightSymbol());
}

void FlightUnits::ShowSpeed(QDoubleSpinBox* field, double most, double metersPerSecond) const {
    Show(field, 0.0, most / MetersPerSecondInSpeed(), metersPerSecond / MetersPerSecondInSpeed(), SpeedSymbol());
}

} // namespace spark3d::ui::desktop
