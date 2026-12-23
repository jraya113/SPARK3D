#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/generators/bolts.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

struct FastenerFillOptions {
    /// Of holes that have no seat for a head. Others get what fits to their seat.
    generators::BoltHead head = generators::BoltHead::Hex;
    /// Which sizes to use. Automatic takes the one that fits the hole best.
    enum class Sizes { Automatic, Metric, Inch } sizes = Sizes::Automatic;
    std::vector<std::string> bodyIds{}; // Look only at holes through these. Empty for all
};

struct FastenerPlan {
    /// Bolted Joint features for AddFeatures. Bolts of the same size on the same face are one feature.
    std::vector<FeatureNode> joints;
    int bolts = 0;
    int filled = 0;  // Holes that have a screw already
    int skipped = 0; // Holes through several parts that no standard screw fits
};

/// Finds the holes that go through two or more parts, and chooses screws for them: the size by the
/// diameter, the head by the seat, and a nut where the last part has no hole for a thread.
[[nodiscard]] FastenerPlan PlanFasteners(const ICommandSession& session, const FastenerFillOptions& options = {});

} // namespace spark3d::document
