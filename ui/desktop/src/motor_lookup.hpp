#pragma once

#include "spark3d/rocketry/motor.hpp"

#include <QUrl>

#include <optional>

class QWidget;

namespace spark3d::ui::desktop {

/// Lets the user search ThrustCurve.org for a motor and downloads it. With `largest` above 0, only
/// motors up to that diameter in meters are shown. `address` replaces the site for tests.
[[nodiscard]] std::optional<rocketry::Motor> LookUpMotor(QWidget* parent, double largest, const QUrl& address = {});

} // namespace spark3d::ui::desktop
