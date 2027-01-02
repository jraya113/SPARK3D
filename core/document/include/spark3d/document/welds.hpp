#pragma once

#include "spark3d/assembly/clearance.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/weld_beads.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// What a Weld feature comes to.
struct WeldFacts {
    std::string featureId;
    WeldKind kind = WeldKind::Fillet;
    std::string filler;     // What the user wrote, such as "ER70S-6"
    double length = 0.0;    // In mm, all pieces on both sides together. 0 for spots and layers
    double volume = 0.0;    // In mm3
    double gap = 0.0;       // Between the parts
    double thickness = 0.0; // Of the thinner part at a groove
    int pieces = 0;         // Solids, such as pieces, or spots
    bool isClosed = false;
    bool standsOver = false;  // A leg was longer than the face under it, so the weld is smaller
    bool wasPrepared = false; // The parts had a groove already
    kernel::Vec3 middle{};
    std::vector<kernel::WeldSection> sections{}; // Of fillets and grooves, for their strength
};

/// Whether filler goes into this weld. Spots and seams melt the parts only.
[[nodiscard]] bool TakesFiller(WeldKind kind);

/// The Weld feature that made this body, or nothing.
[[nodiscard]] std::optional<FeatureNode> WeldOf(const ICommandSession& session, std::string_view bodyId);

/// For a feature of the document or one that is not in it yet.
[[nodiscard]] kernel::Result<WeldFacts> DescribeWeld(const ICommandSession& session, const FeatureNode& weld);

/// The bodies that a weld holds together. One when it joins two places of the same body.
[[nodiscard]] std::vector<std::string> JoinedBodies(const FeatureNode& weld);

/// The bodies that are welds and hold no other bodies than these, in the order of the document.
[[nodiscard]] std::vector<std::string> WeldsBetween(const ICommandSession& session, const std::vector<std::string>& bodyIds);

/// Takes the pairs of welds out that run into each other, as at the end of two beads that meet in a corner. Returns how
/// many. Welds that lie on top of each other stay.
int LeaveOutMeetingWelds(assembly::ClearanceReport& report, const ICommandSession& session);

/// How Weld All Joints chooses its welds.
struct WeldRule {
    double mostGap = 2.0;
    double least = 10.0;       // Shorter joints get no weld
    double legShare = 0.7;     // Of a fillet, by the thinner part
    double leastLeg = 3.0;
    double mostLeg = 12.0;
    double plainUpTo = 4.0;    // Butt joints up to this thickness get no slopes
    double bothSidesFrom = 16.0; // Butt joints from this thickness on are welded from both sides
    std::string filler;
};

/// A weld for every place where two of the bodies meet and that no weld has yet. They are not in the document.
[[nodiscard]] kernel::Result<std::vector<FeatureNode>> ProposeWelds(const ICommandSession& session, const std::vector<std::string>& bodyIds, const WeldRule& rule);

} // namespace spark3d::document
