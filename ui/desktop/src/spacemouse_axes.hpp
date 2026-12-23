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

/// A movement of the cap. `sign` makes the first of the two directions in its name positive.
struct SpaceMouseAxis {
    const char* key;
    const char* label;
    bool SpaceMouseConfig::*reverse;
    int16_t SpaceMousePacket::*raw;
    int sign;
};
inline constexpr SpaceMouseAxis kSpaceMouseAxes[] = {
    {"reverseRight", QT_TRANSLATE_NOOP("SpaceMouse", "Push right (+) or left (-)"), &SpaceMouseConfig::reverseRight,
     &SpaceMousePacket::tx, 1},
    {"reverseForward", QT_TRANSLATE_NOOP("SpaceMouse", "Push away (+) or towards you (-)"),
     &SpaceMouseConfig::reverseForward, &SpaceMousePacket::ty, -1},
    {"reverseUp", QT_TRANSLATE_NOOP("SpaceMouse", "Pull up (+) or press down (-)"), &SpaceMouseConfig::reverseUp,
     &SpaceMousePacket::tz, -1},
    {"reverseTilt", QT_TRANSLATE_NOOP("SpaceMouse", "Tilt away (+) or towards you (-)"),
     &SpaceMouseConfig::reverseTilt, &SpaceMousePacket::rx, -1},
    {"reverseRoll", QT_TRANSLATE_NOOP("SpaceMouse", "Tilt right (+) or left (-)"), &SpaceMouseConfig::reverseRoll,
     &SpaceMousePacket::ry, -1},
    {"reverseSpin", QT_TRANSLATE_NOOP("SpaceMouse", "Twist clockwise (+) or back (-)"),
     &SpaceMouseConfig::reverseSpin, &SpaceMousePacket::rz, 1},
};

} // namespace spark3d::ui::desktop
