#pragma once

#include "spark3d/aircraft/battery_types.hpp"

#include <QString>

class QComboBox;
class QLabel;
class QWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;
class ValueBox;

/// How shops call a propeller: diameter x pitch x blades, in inches, such as 7x3.5x3.
[[nodiscard]] QString PropellerName(double diameterMm, double pitchMm, int blades);

/// A choice for the type of battery, which shows `type`.
void AddBatteryTypes(QComboBox* choice, aircraft::BatteryType type);
[[nodiscard]] aircraft::BatteryType BatteryTypeOf(const QComboBox* choice);

/// The propeller and the battery type in the panels for new aircraft.
class DriveFields {
public:
    /// A pitch or blades of 0 show what is usual for the diameter.
    DriveFields(ParameterDialog& panel, double diameterMm, double pitchMm, int blades, aircraft::BatteryType battery);

    [[nodiscard]] double Diameter() const;
    [[nodiscard]] double Pitch() const;
    [[nodiscard]] int Blades() const;
    [[nodiscard]] aircraft::BatteryType Battery() const;

private:
    ValueBox* diameter_;
    ValueBox* pitch_;
    QComboBox* blades_;
    QComboBox* battery_;
};

} // namespace spark3d::ui::desktop
