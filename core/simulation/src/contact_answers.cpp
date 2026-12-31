// What a contact and a bolt do, from the forces at the nodes.
#include "contact_answers.hpp"

#include "integrate.hpp"

#include <algorithm>

namespace spark3d::simulation {

void AddContactAnswers(StudyResult& result, const Deck& deck) {
    for (std::size_t i = 0; i < std::min(deck.pairs.size(), result.contacts.size()); ++i) {
        const auto& pair = deck.pairs[i];
        auto& contact = result.contacts[i];
        if (!pair.solved) {
            continue;
        }
        Vec3 normal;
        double area = 0.0;
        ForEachPoint(result.mesh, pair.followerFaces, [&](const SurfacePoint& p) {
            normal = Plus(normal, Times(p.normal, p.area));
            area += p.area;
        });
        contact.flat = area > 0.0 && Length(normal) > 0.95 * area;
        contact.friction = ContactBetween(result.study, pair.follower, pair.leader).friction;
        if (contact.flat) {
            const Vec3 out = Unit(normal);
            const double across = Dot(contact.force, out); // The other part pushes against the outside of this one.
            contact.pressed = std::max(0.0, -across);
            contact.sideways = Length(Minus(contact.force, Times(out, across)));
        }
    }
}

void AddBoltForces(StudyResult& result, const Deck& deck) {
    const auto& force = result.steps.front().force;
    if (force.size() != deck.nodeLoads.size()) {
        return;
    }
    for (const auto& bolt : deck.bolts) {
        Vec3 pull;
        for (const int node : bolt.nodes) {
            const auto n = static_cast<std::size_t>(node);
            pull = Plus(pull, Minus(force[n], deck.nodeLoads[n]));
        }
        result.bolts.push_back({bolt.loadId, bolt.force, Dot(pull, bolt.axis)});
    }
}

} // namespace spark3d::simulation
