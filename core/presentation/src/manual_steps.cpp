// In which order the parts of an assembly go on
#include "spark3d/presentation/assembly_manual.hpp"

#include "spark3d/assembly/contact.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::presentation {

namespace {

using kernel::BoundingBox;
using kernel::Vec3;

constexpr double kTogether = 1.0e-6;
constexpr int kMostPlaces = 40;       // Looked at along the way of a part
constexpr std::size_t kMostKinds = 4; // Of screws, washers and nuts in one step

double LengthOf(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

/// Whether the boxes share some space, not only a side.
bool Share(const BoundingBox& a, const BoundingBox& b) {
    constexpr double kTouch = 1.0e-3;
    return a.min.x < b.max.x - kTouch && b.min.x < a.max.x - kTouch && a.min.y < b.max.y - kTouch && b.min.y < a.max.y - kTouch &&
           a.min.z < b.max.z - kTouch && b.min.z < a.max.z - kTouch;
}

/// The box around a part in all places between here and there.
BoundingBox Swept(const BoundingBox& box, const Vec3& by) {
    return {{box.min.x + std::min(0.0, by.x), box.min.y + std::min(0.0, by.y), box.min.z + std::min(0.0, by.z)},
            {box.max.x + std::max(0.0, by.x), box.max.y + std::max(0.0, by.y), box.max.z + std::max(0.0, by.z)}};
}

struct Piece {
    std::shared_ptr<const assembly::ContactSurface> surface; // Null for a shape without faces
    BoundingBox box{};
    double distance = 0.0;
    std::size_t part = 0; // Its index in the model
    bool isFastener = false;
    std::set<std::size_t> before; // What has to be there first
};

/// Whether `moving` runs into `other`, which is in its place, on the way there. Parts that share space in
/// the finished assembly, such as a screw and its thread, say nothing about that.
bool RunsInto(const Piece& moving, const Vec3& apart, const Piece& other) {
    if (!moving.surface || !other.surface || !Share(Swept(moving.box, apart), other.box)) {
        return false;
    }
    const kernel::Plane3 home{};
    if (assembly::FindOverlap(*moving.surface, home, *other.surface, home)) {
        return false;
    }
    const double step = std::max(0.5 * (moving.surface->Thickness() + other.surface->Thickness()), moving.distance / kMostPlaces);
    const int places = std::max(1, static_cast<int>(std::ceil(moving.distance / step)));
    for (int i = 1; i <= places; ++i) {
        const double share = static_cast<double>(i) / places;
        kernel::Plane3 at;
        at.origin = {share * apart.x, share * apart.y, share * apart.z};
        if (assembly::FindOverlap(*moving.surface, at, *other.surface, home)) {
            return true;
        }
    }
    return false;
}

class Planner {
public:
    Planner(const ManualModel& model, const ManualProgress& goesOn) : model_(model), goesOn_(goesOn) {
        std::map<std::string, std::size_t> partOf;
        for (std::size_t i = 0; i < model.parts.size(); ++i) {
            for (const auto& body : model.parts[i].bodies) {
                partOf[body] = i;
            }
        }
        for (std::size_t i = 0; i < model.bodies.size(); ++i) {
            const auto& body = model.bodies[i];
            index_[body.id] = i;
            Piece piece;
            piece.distance = LengthOf(body.apart);
            const auto part = partOf.find(body.id);
            piece.part = part == partOf.end() ? model.parts.size() + i : part->second;
            piece.isFastener = part != partOf.end() && model.parts[part->second].isFastener;
            pieces_.push_back(std::move(piece));
        }
    }

    std::vector<ManualStep> Plan() {
        if (!FindSurfaces() || !FindOrder()) {
            return {};
        }
        std::vector<std::vector<std::size_t>> groups;
        std::vector<std::size_t> first;
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (pieces_[i].distance < kTogether && pieces_[i].before.empty()) {
                first.push_back(i);
                done_.insert(i);
            }
        }
        while (done_.size() < pieces_.size()) {
            groups.push_back(NextGroup());
        }
        // The parts that are there from the beginning have nothing to go onto, so they come with the first ones that do.
        // When the view moves all of them, the one that goes the shortest way takes their place.
        if (first.empty() && groups.size() > 1) {
            first = std::move(groups.front());
            groups.erase(groups.begin());
        }
        JoinFasteners(groups);
        if (groups.empty()) {
            groups.emplace_back();
        }
        groups.front().insert(groups.front().begin(), first.begin(), first.end());
        std::vector<ManualStep> steps;
        for (const auto& group : groups) {
            auto& step = steps.emplace_back();
            for (const auto i : group) {
                step.bodies.push_back(model_.bodies[i].id);
            }
        }
        return steps;
    }

private:
    bool FindSurfaces() {
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (!GoesOn(0.3 * static_cast<double>(i) / static_cast<double>(pieces_.size()))) {
                return false;
            }
            if (auto made = assembly::ContactSurface::Make(model_.bodies[i].shape)) {
                pieces_[i].surface = std::move(made.value);
                pieces_[i].box = pieces_[i].surface->Bounds();
            }
        }
        return true;
    }

    bool FindOrder() {
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (!GoesOn(0.3 + 0.7 * static_cast<double>(i) / static_cast<double>(pieces_.size()))) {
                return false;
            }
            for (const auto& id : model_.bodies[i].after) {
                if (const auto it = index_.find(id); it != index_.end() && it->second != i) {
                    pieces_[i].before.insert(it->second);
                }
            }
            if (pieces_[i].distance < kTogether) {
                continue;
            }
            for (std::size_t other = 0; other < pieces_.size(); ++other) {
                if (other != i && pieces_[other].distance >= kTogether && RunsInto(pieces_[i], model_.bodies[i].apart, pieces_[other])) {
                    pieces_[other].before.insert(i);
                }
            }
        }
        return true;
    }

    [[nodiscard]] bool IsFree(std::size_t i) const {
        return !done_.contains(i) && std::all_of(pieces_[i].before.begin(), pieces_[i].before.end(), [&](std::size_t other) { return done_.contains(other); });
    }

    /// The free part that moves the least, with all others like it that are free too. Screws wait for the parts.
    std::vector<std::size_t> NextGroup() {
        std::optional<std::size_t> next;
        for (const bool needsFree : {true, false}) { // Parts that wait for each other go on anyway.
            for (std::size_t i = 0; i < pieces_.size(); ++i) {
                const auto rank = [&](std::size_t k) { return std::pair(pieces_[k].isFastener, pieces_[k].distance); };
                if ((needsFree ? IsFree(i) : !done_.contains(i)) && (!next || rank(i) < rank(*next))) {
                    next = i;
                }
            }
            if (next) {
                break;
            }
        }
        std::vector<std::size_t> group{*next};
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (i != *next && pieces_[i].part == pieces_[*next].part && IsFree(i)) {
                group.push_back(i);
            }
        }
        done_.insert(group.begin(), group.end());
        return group;
    }

    void JoinFasteners(std::vector<std::vector<std::size_t>>& groups) const {
        const auto areFasteners = [&](const std::vector<std::size_t>& group) {
            return std::all_of(group.begin(), group.end(), [&](std::size_t i) { return pieces_[i].isFastener; });
        };
        const auto kinds = [&](const std::vector<std::size_t>& group) {
            std::set<std::size_t> parts;
            for (const auto i : group) {
                parts.insert(pieces_[i].part);
            }
            return parts;
        };
        std::vector<std::vector<std::size_t>> joined;
        for (auto& group : groups) {
            if (!joined.empty() && areFasteners(group) && areFasteners(joined.back())) {
                auto both = kinds(joined.back());
                both.merge(kinds(group));
                if (both.size() <= kMostKinds) {
                    joined.back().insert(joined.back().end(), group.begin(), group.end());
                    continue;
                }
            }
            joined.push_back(std::move(group));
        }
        groups = std::move(joined);
    }

    [[nodiscard]] bool GoesOn(double done) const { return !goesOn_ || goesOn_(done); }

    const ManualModel& model_;
    const ManualProgress& goesOn_;
    std::vector<Piece> pieces_;
    std::map<std::string, std::size_t> index_;
    std::set<std::size_t> done_;
};

} // namespace

std::vector<ManualStep> PlanSteps(const ManualModel& model, const ManualProgress& goesOn) {
    return model.bodies.empty() ? std::vector<ManualStep>{} : Planner(model, goesOn).Plan();
}

std::vector<ManualStep> UpdatedSteps(std::vector<ManualStep> steps, const std::vector<ManualStep>& planned) {
    std::set<std::string> missing;
    for (const auto& step : planned) {
        missing.insert(step.bodies.begin(), step.bodies.end());
    }
    // `missing` starts with all bodies, and each one counts once.
    for (auto& step : steps) {
        std::erase_if(step.bodies, [&](const std::string& body) { return missing.erase(body) == 0; });
    }
    std::erase_if(steps, [](const ManualStep& step) { return step.bodies.empty(); });
    for (auto step : planned) {
        std::erase_if(step.bodies, [&](const std::string& body) { return !missing.contains(body); });
        if (!step.bodies.empty()) {
            steps.push_back(std::move(step));
        }
    }
    return steps;
}

} // namespace spark3d::presentation
