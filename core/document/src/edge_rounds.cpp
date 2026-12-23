#include "edge_rounds.hpp"

#include "feature_support.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/smooth_fillets.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>

namespace spark3d::document {

using support::Get;
using support::GetInt;
using kernel::KernelAdapter;
using Out = kernel::Result<kernel::Shape>;

bool IsFullRound(const FeatureNode& feature) {
    return GetInt(feature, param::kMiddleFaces, 0) > 0;
}

Out RoundEdges(const FeatureNode& f, const kernel::Shape& body, const std::vector<int>& edges, kernel::TopologyHistory& history) {
    std::array<std::size_t, param::kSetEdges.size()> counts{};
    std::size_t others = 0;
    for (std::size_t s = 0; s < counts.size(); ++s) {
        counts[s] = static_cast<std::size_t>(std::max(0, GetInt(f, param::kSetEdges[s], 0)));
        others += counts[s];
    }
    if (others > f.targetEdgeIds.size() || f.targetEdgeIds.size() > edges.size()) {
        return Out::Failure("Select the edges of every set");
    }
    kernel::FilletSpec spec;
    spec.radius = Get(f, param::kRadius, 1.0);
    spec.endRadius = Get(f, param::kRadius2, 0.0);
    spec.flipped = GetInt(f, param::kFlipped, 0) != 0;
    spec.middleRadius = Get(f, param::kMiddleRadius, 0.0);
    spec.middleAt = 0.01 * Get(f, param::kMiddleAt, 50.0);
    spec.isChord = GetInt(f, param::kChord, 0) != 0;
    // The other sets come first, so that they win where a face or all edges include their edges too.
    const auto add = [&spec](int edge, double radius) {
        if (std::find(spec.edgeIndices.begin(), spec.edgeIndices.end(), edge) == spec.edgeIndices.end()) {
            spec.edgeIndices.push_back(edge);
            spec.ownRadii.push_back(radius);
        }
    };
    std::size_t next = f.targetEdgeIds.size() - others;
    for (std::size_t s = 0; s < counts.size(); ++s) {
        const double radius = Get(f, param::kSetRadius[s], 1.0);
        if (counts[s] > 0 && radius <= 0.0) {
            return Out::Failure("The radius of every edge set must be larger than 0");
        }
        for (std::size_t i = 0; i < counts[s]; ++i) {
            add(edges[next++], radius);
        }
    }
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (i < f.targetEdgeIds.size() - others || i >= f.targetEdgeIds.size()) {
            add(edges[i], 0.0);
        }
    }
    const bool rounds = GetInt(f, param::kAllRounds, 0) != 0;
    const bool fillets = GetInt(f, param::kAllFillets, 0) != 0;
    if (rounds || fillets) {
        const auto bends = kernel::EdgeBends(body);
        for (std::size_t i = 0; i < bends.size(); ++i) {
            if ((rounds && bends[i] == kernel::EdgeBend::Outward) || (fillets && bends[i] == kernel::EdgeBend::Inward)) {
                add(static_cast<int>(i), 0.0);
            }
        }
    }
    if (spec.edgeIndices.empty()) {
        return Out::Failure(rounds || fillets ? "The body has no edge of this kind" : "Select one or more edges");
    }
    if (GetInt(f, param::kSmooth, 0) == 0) {
        return KernelAdapter::FilletEdges(body, spec, &history);
    }
    if (others > 0 || spec.isChord || spec.endRadius > 0.0 || spec.middleRadius > 0.0) {
        return Out::Failure("A rounding with smooth curvature has one radius for all of its edges");
    }
    return kernel::SmoothFilletEdges(body, spec.edgeIndices, spec.radius, &history);
}

Out RoundFully(const FeatureNode& f, const kernel::Shape& body, const std::vector<int>& faces, kernel::TopologyHistory& history) {
    const auto middle = static_cast<std::size_t>(std::max(0, GetInt(f, param::kMiddleFaces, 0)));
    const auto second = static_cast<std::size_t>(std::max(0, GetInt(f, param::kSideFaces, 0)));
    if (middle == 0 || second == 0 || middle + second >= faces.size()) {
        return Out::Failure("Select faces on both sides and the face between them");
    }
    const auto toMiddle = faces.end() - static_cast<std::ptrdiff_t>(middle + second);
    const auto toSecond = faces.end() - static_cast<std::ptrdiff_t>(second);
    kernel::FullRoundSpec spec;
    spec.firstSide.assign(faces.begin(), toMiddle);
    spec.middle.assign(toMiddle, toSecond);
    spec.secondSide.assign(toSecond, faces.end());
    return kernel::FullRoundFillet(body, spec, &history);
}

} // namespace spark3d::document
