#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/print_mesh.hpp"
#include "spark3d/simulation/results.hpp"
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
    /// The directions in which supports hold a node, at right angles to each other, and how far they move it.
    struct Held {
        int node = 0;
        std::vector<kernel::Vec3> directions;
        std::vector<double> distances; // mm
    };
    std::vector<Held> held;
    kernel::Vec3 totalForce; // N, of all loads
    double totalHeat = 0.0;  // W, of all heat flows and sources
    double massKg = 0.0;
    /// Two parts that touch, by their place in the list of parts.
    struct Pair {
        std::size_t follower = 0;
        std::size_t leader = 0;
        ContactKind kind = ContactKind::Glued;
        bool solved = false;            // CalculiX looks for the places that touch
        std::vector<int> followerFaces; // Those that touch the leader
    };
    std::vector<Pair> pairs;
    /// A node whose movement in one direction follows that of the part it touches:
    /// direction . u(node) = the sum of factor * u(term node)[axis].
    struct Term {
        int node = 0;
        int axis = 0;
        double factor = 0.0;
    };
    struct Tie {
        int node = 0;
        std::size_t pair = 0;
        kernel::Vec3 direction;
        std::vector<Term> terms;
    };
    std::vector<Tie> ties; // In an order in which forces can be passed on from one to the next
    /// Where a tightened bolt is cut across. Both sides move alike, but for one distance along the axis.
    struct Tightened {
        int loadId = 0;
        std::vector<int> nodes; // Of the lower side
        kernel::Vec3 axis;      // From the lower side to the upper one
        double force = 0.0;     // N
    };
    std::vector<Tightened> bolts;
    std::vector<std::string> warnings;
    std::optional<PrintMesh> printed; // The elements that the input has, when the body is printed
};

/// Writes the CalculiX input for a study. Units inside: mm, N, MPa, t, s and mW.
/// Fails with a reason for the user when the study cannot be solved, for example because the
/// supports let the part move. `parts` says which piece of the mesh belongs to which body of the
/// study. It may be empty when there is only one.
[[nodiscard]] kernel::Result<Deck> BuildDeck(
    const Study& study, const meshing::VolumeMesh& mesh, const FaceLookup& faceIndex, const std::vector<MeshPart>& parts = {});

} // namespace spark3d::simulation
