#pragma once

#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/deck.hpp"
#include "spark3d/simulation/results.hpp"

#include <atomic>
#include <functional>
#include <vector>

namespace spark3d::simulation {

/// What an impact study needs beside the study itself.
struct ImpactInput {
    const Study& study;
    const Deck& deck; // What is held and what is tied together
    std::vector<MeshPart> parts; // One at least
    std::function<void(int microseconds)> onTime; // How much of the impact is calculated
    std::atomic<bool>* cancel = nullptr;
    std::atomic<bool>* enough = nullptr; // Stops early, with results
};

struct ImpactOutput {
    std::vector<ResultStep> steps; // The highest stress of all moments, then the moments
    ImpactResult impact;
    std::vector<std::string> warnings;
};

/// Follows the movement of every node in very small steps of time. Parts that have to fly before they
/// hit something are moved to where they touch, in `mesh`.
[[nodiscard]] kernel::Result<ImpactOutput> FollowImpact(const ImpactInput& input, meshing::VolumeMesh& mesh);

} // namespace spark3d::simulation
