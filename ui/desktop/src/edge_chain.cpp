#include "edge_chain.hpp"

#include "spark3d/kernel/related_items.hpp"

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr qint64 kForgottenAfter = 3000; // Milliseconds. Later, a double-click starts with the first step again

} // namespace

std::vector<viewport::SelectionInfo> EdgeChain::Next(const viewport::SelectionInfo& edge, bool wholeLoop) {
    const auto shape = session_.GetBodyShape(edge.bodyId);
    const auto index = session_.ResolveEdgeIndex(edge.bodyId, edge.subId);
    const auto steps = shape && index ? kernel::EdgeChains(shape.value, *index) : std::vector<std::vector<int>>{};
    if (steps.empty()) {
        return {edge};
    }
    const bool goesOn = since_.isValid() && since_.elapsed() < kForgottenAfter && edge == last_;
    step_ = goesOn ? step_ + 1 : wholeLoop ? 1 : 0;
    step_ = step_ < steps.size() ? step_ : steps.size() == 1 || !wholeLoop ? 0 : 1;
    last_ = edge;
    since_.start();
    const auto& wanted = steps[step_];
    std::vector<viewport::SelectionInfo> out;
    for (const auto& found : session_.ListEdges(edge.bodyId)) {
        if (found.id != edge.subId && std::find(wanted.begin(), wanted.end(), found.currentIndex) != wanted.end()) {
            out.push_back({viewport::SelectionKind::Edge, edge.bodyId, found.id, found.currentIndex, found.id});
        }
    }
    out.push_back(edge); // The rules in Select More start from the last one.
    return out;
}

} // namespace spark3d::ui::desktop
