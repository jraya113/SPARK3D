#pragma once

#include "spark3d/generators/profiles.hpp"

#include <vector>

namespace spark3d::generators::tables {

using Sizes = std::vector<ProfileSize>;

// Saved documents hold the place of a size in these lists, so append and never reorder.
[[nodiscard]] Sizes Hem();
[[nodiscard]] Sizes Ipn();
[[nodiscard]] Sizes Upn();
[[nodiscard]] Sizes UnequalAngle();
[[nodiscard]] Sizes Tee();
[[nodiscard]] Sizes MoreWideFlangeUs();
[[nodiscard]] Sizes StandardBeamUs();
[[nodiscard]] Sizes ChannelUs();
[[nodiscard]] Sizes MiscChannelUs();
[[nodiscard]] Sizes BearingPileUs();
[[nodiscard]] Sizes TeeUs(const Sizes& beams); // Half of each beam
[[nodiscard]] Sizes MoreAngleUs();
[[nodiscard]] Sizes UnequalAngleUs();
[[nodiscard]] Sizes MoreSquareTubeUs();
[[nodiscard]] Sizes RectangularTubeUs();
[[nodiscard]] Sizes PipeUs();
[[nodiscard]] Sizes FlatBarUs();
[[nodiscard]] Sizes RoundBarUs();
[[nodiscard]] Sizes SquareBarUs();

} // namespace spark3d::generators::tables
