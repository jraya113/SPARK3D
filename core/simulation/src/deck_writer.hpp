#pragma once

#include "contact_search.hpp"
#include "free_movement.hpp"
#include "integrate.hpp"
#include "spark3d/simulation/deck.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

inline constexpr double kTonPerMm3 = 1.0e-12; // From kg/m3
inline constexpr int kTemperatureDof = 11;

/// Writes the input file of CalculiX for one study. `BuildDeck` uses it once.
class DeckWriter {
public:
    DeckWriter(const Study& study, const meshing::VolumeMesh& mesh, const PrintMesh* printed, const FaceLookup& faceIndex, const std::vector<MeshPart>& parts);
    kernel::Result<Deck> Build();

private:
    /// Heat at one place of a face
    std::string AddBearing(const Load& load, const std::vector<int>& faces, const FaceFrame& frame, const Vec3& along);
    std::string AddMoment(const Load& load, const std::vector<int>& faces, const FaceFrame& frame, const Vec3& along);
    void AddHeatFlow(const Load& load, const std::vector<int>& faces, const FaceFrame& frame);
    std::optional<std::string> AddHeatSpot(const Load& load, const std::vector<int>& faces);
    /// Heat that arises in a body
    std::optional<std::string> AddHeatSource(const Load& load);
    /// The share of a tetrahedron that is plastic.
    [[nodiscard]] double PlasticIn(std::size_t element) const {
        return print_ ? fill_[element] + (1.0 - fill_[element]) * print_->solid[element] : 1.0;
    }

    [[nodiscard]] std::size_t PartOfElement(std::size_t element) const {
        std::size_t part = 0;
        while (part + 1 < parts_.size() && element >= parts_[part].elements.end) {
            ++part;
        }
        return part;
    }

    /// Calls `use` with places that are spread in the plastic, the volume that each stands for, the
    /// nodes around it with their shares, and the density there.
    template <typename Use>
    void ForEachPlastic(const Use& use) const {
        ForEachPoint(mesh_, [&](const VolumePoint& p) {
            const auto element = static_cast<std::size_t>(p.element - mesh_.elements.data());
            use(p.at, p.volume * PlasticIn(element), *p.element, p.shape, MaterialOf(study_, PartOfElement(element)).densityKgM3);
        });
        for (const auto& wedge : wedges_) {
            for (const auto& p : PointsOf(mesh_, wedge)) {
                Vec3 at;
                for (std::size_t i = 0; i < wedge.size(); ++i) {
                    at = Plus(at, Times(mesh_.nodes[static_cast<std::size_t>(wedge[i])], p.shape[i]));
                }
                use(at, p.volume, wedge, p.shape, study_.material.densityKgM3);
            }
        }
    }

    /// Where the faces are in the mesh. Nothing, with a reason, when the body lost one of them.
    std::optional<std::vector<int>> FacesOf(const std::string& owner, const std::vector<std::string>& ids, std::string& reason) const;

    std::string AddSupports();
    std::string FindContacts();

    /// Lets the nodes of one part follow the surface of the other.
    void AddTies();

    /// Weak springs at the ends of each part that contacts leave free to move. Without them, the
    /// smallest push along a contact without friction has no answer.
    void WriteSprings();

    /// The surfaces that press on each other, for contacts that CalculiX solves. Nodes that press on a
    /// surface give the same results as surfaces that press on each other, in a tenth of the time.
    void WriteContacts();

    [[nodiscard]] bool SolvesContacts() const {
        return std::any_of(deck_.pairs.begin(), deck_.pairs.end(), [](const Deck::Pair& p) { return p.solved; });
    }

    /// The temperature of a node follows that of the surface it touches.
    void WriteWarmTies();

    void HoldNode(const Support& support, const FaceFrame& frame, const Vec3& normal, int node);
    std::string AddLoads();

    /// Cuts the bolt where nothing else holds its nodes, and gives the upper side nodes of its own.
    std::string Tighten(const Load& load, const std::vector<int>& faces, const FaceFrame& frame);

    /// The nodes of the upper sides follow those of the lower ones, moved along the axis by what the
    /// first coordinate of the node of the bolt says. A force on that node pulls the bolt together.
    void WriteBolts();

    /// Adds a force per area to the nodes of the faces.
    void Pull(const std::vector<int>& faces, const std::function<Vec3(const Vec3& at, const Vec3& normal)>& force);

    /// Adds a force per volume to all nodes.
    void PullBody(const std::function<Vec3(const Vec3& at, double density)>& force);

    /// Calls `use` with the number of the element behind each triangle of the faces and that of its side.
    void ForEachSide(const std::vector<int>& faces, const std::function<void(std::size_t element, std::size_t side)>& use);

    void AddConvection(const Load& load, const std::vector<int>& faces);
    void WriteModel();

    template <typename Nodes>
    void WriteElement(std::size_t index, const Nodes& nodes);

    /// The infill, the walls, and steps between them for tetrahedra that a wall ends in.
    void WritePrinted();

    /// `share` is how much of the space is plastic. Without a stiffness, it is the same in all directions.
    void WriteMaterial(const char* name, const Material& m, double share, const Stiffness* stiffness);

    /// The stress that it takes to stretch the material further, by how much it has stretched for good.
    void WriteYielding(const Material& m);

    [[nodiscard]] bool Expands() const { return study_.kind == StudyKind::HeatStress || warming_ != 0.0; }

    /// Turns the held directions into fixed coordinates where they follow the axes, and into
    /// equations between coordinates where they are slanted.
    void WriteHolds();

    void WriteBoundaries();
    void WriteStep();

    const Study& study_;
    const meshing::VolumeMesh& mesh_;
    const PrintMesh* print_; // With `mesh_`, or nothing
    const FaceLookup& faceIndex_;
    std::vector<MeshPart> parts_;
    std::vector<TouchingParts> touching_; // In the order of the pairs of the deck
    std::vector<double> friction_;
    std::vector<const TouchingNode*> warmTies_;
    Deck deck_;
    std::ostringstream out_;
    std::ostringstream boundaries_;
    std::ostringstream films_;
    std::map<int, Hold> holds_;
    std::map<int, double> temperatures_;
    std::vector<double> nodeHeat_; // mW
    std::map<std::array<int, 3>, std::pair<std::size_t, std::size_t>> sides_;
    double warming_ = 0.0;
    bool warm_ = false;
    bool moves_ = true;
    std::vector<double> fill_; // For each tetrahedron, the share of its infill that is plastic
    std::vector<PrintMesh::Wedge> wedges_;
    std::size_t nextNode_ = 0;                // The number of the next node that the mesh does not have
    std::map<int, std::size_t> upperNodes_;   // Of tightened bolts: the lower node, and the number of the one on it
    std::set<std::size_t> upperElements_;     // That have the upper nodes
    std::vector<std::size_t> boltNodes_;      // In the order of the bolts of the deck
};

} // namespace spark3d::simulation
