// What holds the parts: supports, and parts that touch.
#include "deck_writer.hpp"

#include "contact_search.hpp"
#include "free_movement.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

std::optional<std::vector<int>> DeckWriter::FacesOf(const std::string& owner, const std::vector<std::string>& ids, std::string& reason) const {
    std::vector<int> faces;
    for (const auto& id : ids) {
        const int index = faceIndex_(id);
        if (index < 0 || static_cast<std::size_t>(index) >= mesh_.faces.size() ||
            mesh_.faces[static_cast<std::size_t>(index)].triangles.empty()) {
            reason = "A face of \"" + owner + "\" no longer exists. Edit it and pick the face again";
            return std::nullopt;
        }
        faces.push_back(index);
    }
    if (faces.empty()) {
        reason = "\"" + owner + "\" has no face";
        return std::nullopt;
    }
    return faces;
}

std::string DeckWriter::AddSupports() {
    std::vector<bool> counted(mesh_.nodes.size(), false);
    for (const auto& support : study_.supports) {
        if (!Accepts(study_.kind, support.kind)) {
            continue;
        }
        std::string reason;
        const auto faces = FacesOf(support.name, support.faceIds, reason);
        if (!faces) {
            return reason;
        }
        const FaceFrame frame = FrameOf(mesh_, *faces);
        if (support.kind == SupportKind::Pin && !frame.round) {
            return "\"" + support.name + "\" needs round faces around one axis";
        }
        Deck::SupportNodes own{support.id, {}};
        for (const int f : *faces) {
            const auto& face = mesh_.faces[static_cast<std::size_t>(f)];
            for (std::size_t i = 0; i < face.nodes.size(); ++i) {
                const int node = face.nodes[i];
                HoldNode(support, frame, face.normals[i], node);
                if (!counted[static_cast<std::size_t>(node)]) {
                    counted[static_cast<std::size_t>(node)] = true;
                    own.nodes.push_back(node);
                }
            }
        }
        deck_.supports.push_back(std::move(own));
    }
    for (const auto& [node, hold] : holds_) {
        if (std::all_of(hold.follows.begin(), hold.follows.end(), [](const auto& terms) { return terms.empty(); })) {
            deck_.held.push_back({node, hold.directions, hold.distances});
        }
    }
    if (study_.kind == StudyKind::Vibration || study_.kind == StudyKind::Impact) {
        return {};
    }
    return parts_.size() > 1 ? FreeMovement(mesh_, holds_, touching_, parts_) : FreeMovement(mesh_, wedges_, holds_);
}

std::string DeckWriter::FindContacts() {
    bool slides = false;
    for (auto& pair : FindTouchingParts(mesh_, parts_, study_.contactGap)) {
        auto contact = ContactBetween(study_, pair.follower, pair.leader);
        if (contact.kind == ContactKind::None) {
            continue;
        }
        if (contact.kind == ContactKind::Touching && study_.kind != StudyKind::Stress && study_.kind != StudyKind::Heat && study_.kind != StudyKind::Impact) {
            contact.kind = ContactKind::Sliding; // These studies are about small movements, in which contacts stay as they are.
            slides = true;
        }
        deck_.pairs.push_back({pair.follower, pair.leader, contact.kind, contact.kind == ContactKind::Touching && moves_, pair.followerFaces});
        friction_.push_back(contact.friction);
        touching_.push_back(std::move(pair));
    }
    if (study_.kind == StudyKind::Stress && study_.largeMovement &&
        std::any_of(deck_.pairs.begin(), deck_.pairs.end(), [](const Deck::Pair& p) { return p.kind == ContactKind::Sliding; })) {
        return "Parts that slide cannot make large movements. Set the contact to Touching, or turn off large movements";
    }
    if (slides) {
        deck_.warnings.push_back("Parts that can come apart were calculated as sliding, because only stress studies can open a contact");
    }
    return {};
}

void DeckWriter::AddTies() {
    for (std::size_t i = 0; i < touching_.size(); ++i) {
        const auto& pair = deck_.pairs[i];
        for (const auto& touch : touching_[i].nodes) {
            if (warm_) {
                warmTies_.push_back(&touch);
            }
            if (!moves_ || pair.solved) {
                continue;
            }
            auto& hold = holds_[touch.node];
            const auto follow = [&](const Vec3& d) {
                std::vector<Deck::Term> terms;
                const auto v = Values(d);
                for (std::size_t n = 0; n < 6; ++n) {
                    for (int axis = 0; axis < 3; ++axis) {
                        const double factor = touch.shape[n] * v[static_cast<std::size_t>(axis)];
                        if (std::abs(factor) > 1.0e-9) {
                            terms.push_back({(*touch.on)[n], axis, factor});
                        }
                    }
                }
                if (hold.Add(d, 0.0, std::move(terms))) {
                    deck_.ties.push_back({touch.node, i, hold.directions.back(), hold.follows.back()});
                }
            };
            if (pair.kind == ContactKind::Sliding) {
                follow(touch.normal);
            } else {
                for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                    follow(axis);
                }
            }
        }
    }
}

void DeckWriter::HoldNode(const Support& support, const FaceFrame& frame, const Vec3& normal, int node) {
    auto& hold = holds_[node];
    constexpr Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    switch (support.kind) {
    case SupportKind::Fixed:
        for (const auto& axis : axes) {
            hold.Add(axis, 0.0);
        }
        break;
    case SupportKind::Frictionless: hold.Add(normal, 0.0); break;
    case SupportKind::Pin: {
        const Vec3 radial = Minus(normal, Times(frame.axis, Dot(normal, frame.axis)));
        if (support.holdsRadial) {
            hold.Add(radial, 0.0);
        }
        if (support.holdsAxial) {
            hold.Add(frame.axis, 0.0);
        }
        if (support.holdsTurning) {
            hold.Add(Cross(frame.axis, radial), 0.0);
        }
        break;
    }
    case SupportKind::Displacement:
        for (std::size_t i = 0; i < 3; ++i) {
            if (support.displacement[i]) {
                hold.Add(axes[i], *support.displacement[i]);
            }
        }
        break;
    }
    if (hold.directions.empty()) {
        holds_.erase(node);
    }
}

} // namespace spark3d::simulation
