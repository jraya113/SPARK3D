#pragma once

#include "spark3d/ui/desktop/spacemouse_controller.hpp"

#include <QCoreApplication>
#include <QString>

#include <chrono>
#include <cstdint>

namespace spark3d::ui::desktop {

/// What the device reports with the cap pushed all the way.
inline constexpr int kSpaceMouseFullScale = 350;

/// The clock that SpaceMouseController is used with, in seconds.
[[nodiscard]] inline double SpaceMouseNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// The name of the device. One that reports is there, even if its model is not known.
[[nodiscard]] inline QString SpaceMouseName(const SpaceMouseController& device) {
    if (device.ActiveModel() == SpaceMouseModel::Unknown && device.ReportCount() > 0) {
        return QCoreApplication::translate("SpaceMouse", "3Dconnexion device");
    }
    return QString::fromLatin1(SpaceMouseController::ModelDisplayName(device.ActiveModel()));
}

/// A movement of the cap. `sign` makes the first of the two directions in its label positive.
struct SpaceMouseAxis {
    const char* name; // Ends the names of its settings
    const char* label;
    bool SpaceMouseConfig::*active;
    double SpaceMouseConfig::*speed;
    bool SpaceMouseConfig::*reverse;
    int16_t SpaceMousePacket::*raw;
    int sign;

    [[nodiscard]] QString Key(const char* setting) const { return QLatin1String(setting) + QLatin1String(name); }
};
inline constexpr SpaceMouseAxis kSpaceMouseAxes[] = {
    {"Right", QT_TRANSLATE_NOOP("SpaceMouse", "Push right (+) or left (-)"), &SpaceMouseConfig::activeRight,
     &SpaceMouseConfig::speedRight, &SpaceMouseConfig::reverseRight, &SpaceMousePacket::tx, 1},
    {"Forward", QT_TRANSLATE_NOOP("SpaceMouse", "Push away (+) or towards you (-)"), &SpaceMouseConfig::activeForward,
     &SpaceMouseConfig::speedForward, &SpaceMouseConfig::reverseForward, &SpaceMousePacket::ty, -1},
    {"Up", QT_TRANSLATE_NOOP("SpaceMouse", "Pull up (+) or press down (-)"), &SpaceMouseConfig::activeUp,
     &SpaceMouseConfig::speedUp, &SpaceMouseConfig::reverseUp, &SpaceMousePacket::tz, -1},
    {"Tilt", QT_TRANSLATE_NOOP("SpaceMouse", "Tilt away (+) or towards you (-)"), &SpaceMouseConfig::activeTilt,
     &SpaceMouseConfig::speedTilt, &SpaceMouseConfig::reverseTilt, &SpaceMousePacket::rx, -1},
    {"Roll", QT_TRANSLATE_NOOP("SpaceMouse", "Tilt right (+) or left (-)"), &SpaceMouseConfig::activeRoll,
     &SpaceMouseConfig::speedRoll, &SpaceMouseConfig::reverseRoll, &SpaceMousePacket::ry, -1},
    {"Spin", QT_TRANSLATE_NOOP("SpaceMouse", "Twist clockwise (+) or back (-)"), &SpaceMouseConfig::activeSpin,
     &SpaceMouseConfig::speedSpin, &SpaceMouseConfig::reverseSpin, &SpaceMousePacket::rz, 1},
};

} // namespace spark3d::ui::desktop
