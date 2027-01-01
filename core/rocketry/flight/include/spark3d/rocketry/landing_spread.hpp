#pragma once

#include "spark3d/rocketry/rocket_flight.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

namespace spark3d::rocketry {

/// How much each value differs from launch to launch: two of three launches lie within this much
/// of the planned value, and none is taken farther away than three times this much.
struct LaunchSpread {
    double windSpeed = 1.0;    ///< In m/s.
    double windFrom = 15.0;    ///< In degrees.
    double railTilt = 1.0;     ///< In degrees, to any side.
    double motorImpulse = 0.03; ///< A share of the planned value, like the ones below.
    double weight = 0.01;      ///< Of the empty rocket.
    double drag = 0.05;
    double parachuteDrag = 0.1;
    double ejectionDelay = 0.1; ///< Counts only when the parachute opens after a delay.
};

/// One launch of many.
struct LandingPoint {
    double north = 0.0; ///< From the pad, in meters.
    double east = 0.0;
    double apogee = 0.0;
    double landingSpeed = 0.0;
    bool hasOpened = false; ///< Every parachute opened before the ground.

    [[nodiscard]] double Distance() const;
};

struct LandingSpread {
    std::vector<LandingPoint> points;
    int failed = 0; ///< Launches that did not leave the pad, or without a result.

    /// The distance from the pad that this share of the landings does not pass. 0 without landings.
    [[nodiscard]] double DistanceOf(double share) const;
    [[nodiscard]] double LowestApogee() const;
    [[nodiscard]] double HighestApogee() const;
};

/// Flies the rocket `launches` times, each time with other values. The same `seed` gives the same
/// launches on every computer. `onLaunch` hears how many are done. Fails with an empty text when
/// `cancel` becomes true. See FlyRocket for what the design needs.
[[nodiscard]] kernel::Result<LandingSpread> SpreadLandings(const RocketDesign& design, const MotorPlan& motors,
                                                           const RocketLaunch& launch, const LaunchSpread& spread,
                                                           int launches, std::uint32_t seed = 1,
                                                           const std::function<void(int)>& onLaunch = {},
                                                           const std::atomic<bool>* cancel = nullptr);

} // namespace spark3d::rocketry
