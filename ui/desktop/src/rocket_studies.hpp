#pragma once

#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/rocketry/flight_setup.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// The load on one fin at the highest speed of the flight.
struct FinLoad {
    std::string name;
    std::string bodyId;
    kernel::Vec3 axis{};      ///< A point on the axis of the body that the fin stands on, in the model.
    std::string material;     ///< In the material library. Empty when it has none that fits.
    double force = 0.0;       ///< To the side, in newton.
    double speed = 0.0;       ///< In m/s at the launch site
};

/// The angle between the fin and the air that this load is for, in degrees.
inline constexpr double kFinLoadAngle = 5.0;

/// The wind for a study of the air around a rocket.
struct RocketWind {
    std::string rocketId; ///< Its nose cone feature
    std::string name;
    std::string noseBodyId;
    double speed = 0.0;     ///< In m/s
    double density = 0.0;   ///< Of the air at the launch site, in kg/m3
    double viscosity = 0.0; ///< In Pa s
    double drag = 0.0;      ///< By the quick estimate, in newton
};

/// Faster air is squeezed together, which such a study leaves out.
inline constexpr double kFastestStudyWind = 80.0;

/// The wind at the highest speed of the rocket, but no more than `kFastestStudyWind`. Nothing while the
/// rocket has a problem. `motorsFit` says whether it can fly with the motors of the setup.
[[nodiscard]] std::optional<RocketWind> WindAround(const document::Rocket& rocket, std::span<const document::FeatureNode> features,
                                                   const rocketry::FlightSetup& setup, bool motorsFit);
/// The load on each set of fins of a rocket that can fly.
[[nodiscard]] std::vector<FinLoad> FinLoads(const document::Rocket& rocket, std::span<const document::FeatureNode> features,
                                            const rocketry::FlightSetup& setup);

} // namespace spark3d::ui::desktop
