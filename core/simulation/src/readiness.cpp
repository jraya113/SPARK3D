#include "spark3d/simulation/readiness.hpp"

#include <algorithm>
#include <vector>

namespace spark3d::simulation {

namespace {

bool HasAll(const std::vector<std::string>& faces, const StudySurroundings& around) {
    return !around.hasFace || std::ranges::all_of(faces, [&around](const std::string& key) { return around.hasFace(key); });
}

/// Why the first broken item is broken, or nothing. Items that the study does not calculate cannot break it.
std::string BrokenItem(const Study& study, const StudySurroundings& around) {
    const auto gone = [](const std::string& name) { return "A face of \"" + name + "\" no longer exists. Edit it and pick the face again"; };
    for (const auto& support : study.supports) {
        if (Accepts(study.kind, support.kind) && StatusOf(support, around) == ItemStatus::BrokenLink) {
            return gone(support.name);
        }
    }
    for (const auto& load : study.loads) {
        if (Accepts(study.kind, load.kind) && StatusOf(load, around) == ItemStatus::BrokenLink) {
            return gone(load.name);
        }
    }
    for (const auto& size : study.localSizes) {
        if (StatusOf(size, around) == ItemStatus::BrokenLink) {
            return "A face with elements of " + NumberText(size.size) + " mm no longer exists. Edit the local size and pick the face again";
        }
    }
    return {};
}

} // namespace

ItemStatus StatusOf(const Support& support, const StudySurroundings& around) {
    if (support.suppressed) {
        return ItemStatus::Suppressed;
    }
    if (!HasAll(support.faceIds, around)) {
        return ItemStatus::BrokenLink;
    }
    return support.faceIds.empty() ? ItemStatus::Incomplete : ItemStatus::Valid;
}

ItemStatus StatusOf(const Load& load, const StudySurroundings& around) {
    if (load.suppressed) {
        return ItemStatus::Suppressed;
    }
    if (!HasAll(load.faceIds, around)) {
        return ItemStatus::BrokenLink;
    }
    return NeedsFaces(load.kind) && load.faceIds.empty() ? ItemStatus::Incomplete : ItemStatus::Valid;
}

ItemStatus StatusOf(const LocalSize& size, const StudySurroundings& around) {
    if (!HasAll(size.faceIds, around)) {
        return ItemStatus::BrokenLink;
    }
    return size.faceIds.empty() || !(size.size > 0.0) ? ItemStatus::Incomplete : ItemStatus::Valid;
}

Readiness ReadinessOf(const Study& study, const StudySurroundings& around) {
    if (around.solving) {
        return {StudyStatus::Solving, {}};
    }
    if (!study.bodyId.empty() && around.hasBodies && !around.hasBodies()) {
        return {StudyStatus::BrokenLink, "A body of this study no longer exists. Choose the bodies again in Edit Study"};
    }
    if (auto broken = BrokenItem(study, around); !broken.empty()) {
        return {StudyStatus::BrokenLink, std::move(broken)};
    }
    if (auto missing = MissingInput(study); !missing.empty()) {
        return {StudyStatus::Incomplete, std::move(missing)};
    }
    if (!around.failure.empty()) {
        return {StudyStatus::Failed, around.failure};
    }
    if (around.hasResult && !around.outOfDate) {
        return {StudyStatus::Solved, {}};
    }
    return {StudyStatus::NeedsSolve, around.hasResult ? "The study or a body has changed since it was solved" : std::string()};
}

} // namespace spark3d::simulation
