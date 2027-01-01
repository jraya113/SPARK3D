#pragma once

#include "spark3d/document/length_unit.hpp"

#include <QString>

class QDoubleSpinBox;

namespace spark3d::ui::desktop {

/// How a flight shows its heights and speeds: in feet and miles per hour when the document is in
/// inches, and otherwise in meters and meters per second. All calculations stay in meters.
class FlightUnits {
public:
    explicit FlightUnits(document::LengthUnit unit) : inFeet_(unit == document::LengthUnit::Inch) {}

    [[nodiscard]] bool InFeet() const { return inFeet_; }
    /// The meters in one unit of height, and the meters per second in one of speed.
    [[nodiscard]] double MetersInHeight() const { return inFeet_ ? 0.3048 : 1.0; }
    [[nodiscard]] double MetersPerSecondInSpeed() const { return inFeet_ ? 0.44704 : 1.0; }
    /// "m" or "ft", and "m/s" or "mph"
    [[nodiscard]] QString HeightSymbol() const;
    [[nodiscard]] QString SpeedSymbol() const;

    /// With the unit, such as "120 m" or "394 ft". Also for distances over the ground.
    [[nodiscard]] QString Height(double meters, int decimals = 0) const;
    [[nodiscard]] QString Speed(double metersPerSecond, int decimals = 0) const;
    /// The same for the slow speeds off the rail and under a parachute, which rocket flyers also know in
    /// feet per second.
    [[nodiscard]] QString SlowSpeed(double metersPerSecond, int decimals = 1) const;

    /// Gives a field that holds a height or a speed its unit, its limits in meters or meters per second,
    /// and its value. What is typed into it has to be multiplied with the functions above.
    void ShowHeight(QDoubleSpinBox* field, double least, double most, double meters) const;
    void ShowSpeed(QDoubleSpinBox* field, double most, double metersPerSecond) const;

private:
    bool inFeet_;
};

} // namespace spark3d::ui::desktop
