#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/print_mesh.hpp"
#include "spark3d/simulation/study.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::simulation {

/// Returns the index of a face in the body, or -1 when the body has no such face any more.
using FaceLookup = std::function<int(std::string_view faceId)>;

/// Where a group of faces is and which way it points.
struct FaceFrame {
    kernel::Vec3 center;
    kernel::Vec3 normal;  // Average direction outward. Zero for a full cylinder
    kernel::Vec3 axis;    // Of a round face, else the normal
    bool round = false;   // The faces lie around one axis
    double area = 0.0;
};

[[nodiscard]] FaceFrame FrameOf(const meshing::VolumeMesh& mesh, const std::vector<int>& faces);

/// The input of a CalculiX run, and what is needed to read its results.
struct Deck {
    std::string text;
    std::vector<kernel::Vec3> nodeLoads; // N, from all loads, for each node
    struct SupportNodes {
        int supportId = 0;
        std::vector<int> nodes; // A node that two supports share only counts for the first
    };
    std::vector<SupportNodes> supports;
    kernel::Vec3 totalForce; // N, of all loads
    double totalHeat = 0.0;  // W, of all heat flows and sources
    double massKg = 0.0;
    std::optional<PrintMesh> printed; // The elements that the input has, when the body is printed
};

/// Writes the CalculiX input for a study. Units inside: mm, N, MPa, t, s and mW.
/// Fails with a reason for the user when the study cannot be solved, for example because the
/// supports let the part move.
[[nodiscard]] kernel::Result<Deck> BuildDeck(
    const Study& study, const meshing::VolumeMesh& mesh, const FaceLookup& faceIndex);

} // namespace spark3d::simulation
