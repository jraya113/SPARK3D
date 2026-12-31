#pragma once

#include "contact_search.hpp"
#include "spark3d/simulation/deck.hpp"
#include "vec.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

/// The directions in which a node cannot move freely, at right angles to each other.
struct Hold {
    std::vector<Vec3> directions;
    std::vector<double> distances;
    std::vector<std::vector<Deck::Term>> follows; // What is added to the distance: the movement of other nodes

    /// False when it is held in this direction already, for example by the next face of a smooth surface.
    bool Add(const Vec3& along, double distance, std::vector<Deck::Term> terms = {}) {
        Vec3 d = Unit(along);
        for (std::size_t i = 0; i < directions.size(); ++i) {
            const double shared = Dot(d, directions[i]);
            d = Minus(d, Times(directions[i], shared));
            distance -= shared * distances[i];
            AddTerms(terms, follows[i], -shared);
        }
        const double left = Length(d);
        if (left < 0.05) {
            return false;
        }
        for (auto& term : terms) {
            term.factor /= left;
        }
        directions.push_back(Times(d, 1.0 / left));
        distances.push_back(distance / left);
        follows.push_back(std::move(terms));
        return true;
    }

    static void AddTerms(std::vector<Deck::Term>& to, const std::vector<Deck::Term>& from, double factor) {
        if (factor == 0.0) {
            return;
        }
        for (const auto& term : from) {
            const auto it = std::find_if(to.begin(), to.end(), [&](const Deck::Term& t) { return t.node == term.node && t.axis == term.axis; });
            if (it == to.end()) {
                to.push_back({term.node, term.axis, factor * term.factor});
            } else {
                it->factor += factor * term.factor;
            }
        }
    }
};

/// Tells how the part can still move as a whole, or nothing when the supports hold it.
[[nodiscard]] std::string FreeMovement(const meshing::VolumeMesh& mesh, const std::vector<PrintMesh::Wedge>& wedges, const std::map<int, Hold>& holds);

/// The same for several parts, where parts that touch count as fixed to each other. A part that is
/// left free to slide or lift off must still be stopped by something.
[[nodiscard]] std::string FreeMovement(const meshing::VolumeMesh& mesh, const std::map<int, Hold>& holds, const std::vector<TouchingParts>& touching,
                                       const std::vector<MeshPart>& parts);

} // namespace spark3d::simulation
