#include "rebuild_checkpoints.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace spark3d::document {

namespace {

constexpr std::size_t kPlaces = 16;       // Spread over the history, for the first edit of another feature
constexpr std::size_t kMostItems = 100000; // Faces and edges in all of them, about 40 MB

std::size_t ItemsIn(const std::vector<BodyRecord>& bodies) {
    std::size_t items = 0;
    for (const auto& body : bodies) {
        items += body.faces.size() + body.edges.size();
    }
    return items;
}

std::string ErrorOf(const std::map<std::string, std::string>& constraintErrors, const std::string& id) {
    const auto found = constraintErrors.find(id);
    return found == constraintErrors.end() ? std::string() : found->second;
}

} // namespace

RebuildCheckpoints::Start RebuildCheckpoints::Begin(const std::vector<FeatureNode>& features,
                                                    const std::set<std::string>& repeated,
                                                    const std::map<std::string, std::string>& constraintErrors) {
    const auto isSame = [&](const RebuiltFeature& old, const FeatureNode& now) {
        return old.feature == now && (old.tools || !repeated.contains(now.id)) &&
               old.constraintError == ErrorOf(constraintErrors, now.id);
    };
    const std::size_t most = std::min(done_.size(), features.size());
    firstChanged_ = 0;
    while (firstChanged_ < most && isSame(done_[firstChanged_], features[firstChanged_])) {
        ++firstChanged_;
    }
    count_ = features.size();
    hasNews_ = false;
    bodies_.erase(bodies_.upper_bound(firstChanged_), bodies_.end());
    if (bodies_.empty()) {
        done_.clear();
        return {};
    }
    const auto& [index, bodies] = *bodies_.rbegin();
    done_.resize(index);
    return {index, bodies};
}

void RebuildCheckpoints::Before(std::size_t index, const std::vector<BodyRecord>& bodies) {
    if (!hasNews_) {
        return; // Nothing would be saved.
    }
    if (index == firstChanged_ || index == count_) { // The next edit is most likely here or in a new feature.
        Keep(index, bodies);
        while (bodies_.size() > 1) {
            std::size_t items = 0;
            for (const auto& entry : bodies_) {
                items += ItemsIn(*entry.second);
            }
            if (items <= kMostItems) {
                break;
            }
            // The one for this edit goes last.
            bodies_.erase(bodies_.begin()->first == firstChanged_ ? std::next(bodies_.begin()) : bodies_.begin());
        }
        return;
    }
    const std::size_t last = bodies_.empty() ? 0 : bodies_.rbegin()->first;
    if (index - last < std::max<std::size_t>(1, count_ / kPlaces)) {
        return;
    }
    std::size_t items = ItemsIn(bodies);
    for (const auto& entry : bodies_) {
        items += ItemsIn(*entry.second);
    }
    if (items <= kMostItems) {
        Keep(index, bodies);
    }
}

void RebuildCheckpoints::Keep(std::size_t index, const std::vector<BodyRecord>& bodies) {
    bodies_[index] = std::make_shared<const std::vector<BodyRecord>>(bodies);
    hasNews_ = false;
}

void RebuildCheckpoints::Add(RebuiltFeature result) {
    // Parts of an assembly are remembered on their own, see DocumentSession::Impl::placedBodies.
    hasNews_ = hasNews_ || (!result.bodyIds.empty() && result.feature.type != FeatureType::Component);
    done_.push_back(std::move(result));
}

} // namespace spark3d::document
