#pragma once

#include <vector>

namespace spark3d::rocketry {

/// What rocket parts are usually made of.
struct RocketMaterial {
    const char* name = "";
    double density = 0.0; ///< In kilograms per cubic meter.
    /// How stiff a flat sheet is against twisting, in megapascal. 0 when there is no good source.
    double shearModulus = 0.0;
    double youngsModulus = 0.0; ///< Along a tube, in megapascal. 0 when there is no good source.
    double crushStrength = 0.0; ///< Along a tube, in megapascal. 0 when there is no good source.
};

/// Saved documents hold a place in this list, so append new entries and never reorder them.
/// The densities are typical values. Weigh a part to know better.
[[nodiscard]] const std::vector<RocketMaterial>& RocketMaterials();

/// The name of the same material in the material library, whose stiffness and strength are known.
/// Empty when it has none. `index` is the place in `RocketMaterials()`.
[[nodiscard]] const char* LibraryName(int index);

/// The places of materials that commands start with.
inline constexpr int kCardboard = 0;
inline constexpr int kBalsa = 1;
inline constexpr int kPlywood = 2;
inline constexpr int kPolystyrene = 3;
inline constexpr int kAcetal = 13;

} // namespace spark3d::rocketry
