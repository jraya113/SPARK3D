#pragma once

namespace spark3d::ui::tablet {

/// How far beside an edge or a line a finger still hits it, in view pixels.
constexpr double kFingerRadius = 11.0;
/// How far apart the two taps of a double tap can be.
constexpr double kDoubleTapReach = 40.0;
/// The same for the mouse of the desktop interface.
constexpr double kMouseRadius = 2.0;
/// How far beside a target a pen may land.
constexpr double kPenRadius = 4.0;

} // namespace spark3d::ui::tablet
