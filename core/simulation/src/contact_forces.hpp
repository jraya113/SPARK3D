#pragma once

#include "spark3d/simulation/deck.hpp"

#include <optional>

namespace spark3d::simulation {

/// What the other part does to these faces: the forces that the elements behind them need to keep their
/// shape, without those of loads and supports. It is as exact as the solution, while the stress in a
/// surface is only an estimate. Empty where the stress does not follow from the movement alone.
[[nodiscard]] std::optional<kernel::Vec3> ForceOnFaces(const StudyResult& result, const Deck& deck, std::size_t part, const std::vector<int>& faces);

} // namespace spark3d::simulation
