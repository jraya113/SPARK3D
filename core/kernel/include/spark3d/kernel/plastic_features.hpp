#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <vector>

// Features of molded plastic parts, which often shape two bodies that meet at a parting plane.
namespace spark3d::kernel {

/// What a feature does to one body: first `add` joins it, then its corners with the body get
/// `fillet` as radius where they have room for it, and then `cut` goes away. A null shape or 0 leaves that step out.
struct BodyChange {
    Shape add;
    Shape cut;
    double fillet = 0.0;
    std::optional<Plane3> parting{}; // Another body lies on the far side of it, so corners in it stay sharp
};
/// Fails when the change does not touch the body or leaves loose pieces.
[[nodiscard]] Result<Shape> ApplyChange(const Shape& body, const BodyChange& change, TopologyHistory* history = nullptr);

/// Plates that hold a boss upright. They start `start` below its top, and are cut off at 45 degrees there.
struct BossRibs {
    int count = 0;
    double thickness = 1.0;
    double length = 3.0; // From the wall of the boss outwards
    double start = 3.0;
    double turnDegrees = 0.0;
};

enum class ScrewSeat {
    None,       // The hole goes through the wall as it is
    Flat,       // For a pan head or a socket head
    Countersunk // 90 degrees
};

/// Screw posts between the parting plane and the inside of a body.
struct BossSpec {
    std::vector<Axis3> axes; // From the parting plane towards the body
    double diameter = 8.0;   // At the parting plane. The draft makes the post wider from there on
    double draftDegrees = 0.5;
    double hole = 2.4;
    double holeDepth = 0.0;  // From the parting plane. 0 goes through the body
    ScrewSeat seat = ScrewSeat::None;
    double seatDiameter = 6.0;
    double seatDistance = 3.0; // From the parting plane to the head of the screw
    /// A collar that centers one post in the other. Positive stands out over the parting plane, negative
    /// is the room for it.
    double collar = 0.0;
    double collarDiameter = 5.0;
    BossRibs ribs;
    double fillet = 0.0; // At the wall of the body
};
[[nodiscard]] Result<BodyChange> MakeBosses(const Shape& body, const BossSpec& spec);

/// A springy arm with a hook, or with a window that a hook snaps into.
struct SnapSpec {
    struct Place {
        Vec3 at{};       // In the parting plane, in the middle of the side of the arm that faces the hook
        Vec3 insertion{}; // The way the arm goes in: away from the body it stands on
        Vec3 side{};     // Across the insertion, the way the hook points
    };
    std::vector<Place> places;
    double width = 6.0;
    double thickness = 1.5; // Of the arm
    double reach = 6.0;     // From the parting plane to the face that holds
    double catchDepth = 1.0;
    double landing = 0.5;   // Of the flat top of the hook
    double entryDegrees = 30.0;     // Of the slope that bends the arm, to the way it goes in
    double retentionDegrees = 90.0; // Of the face that holds, to the same. Less than 90 opens again
    double clearance = 0.2;
    double fillet = 0.5; // Where the arm meets its body
};
/// The arm with a hook, on the body behind the parting plane.
[[nodiscard]] Result<BodyChange> MakeSnapHooks(const Shape& body, const SnapSpec& spec);
/// The room for it in the other body.
[[nodiscard]] Result<BodyChange> MakeSnapGrooves(const SnapSpec& spec);
/// The arm with a window, on the body behind the parting plane.
[[nodiscard]] Result<BodyChange> MakeSnapLoops(const Shape& body, const SnapSpec& spec);
/// The wedges that snap into the windows, on the wall of the other body.
[[nodiscard]] Result<BodyChange> MakeSnapWedges(const Shape& body, const SnapSpec& spec);

/// A raised or lowered strip along edges of a rim, so that two shells close without a gap.
struct LipSpec {
    /// Of the body with the lip. They form one chain. Without any, the lip follows the largest opening of
    /// `rim`, or its outside.
    std::vector<int> edges;
    bool outside = false;
    int rim = -1;            // The flat face they lie on. -1 finds it
    double width = 1.0;      // From the edges into the rim
    double height = 1.0;
    double draftDegrees = 0.0; // Makes the lip narrower at its top. Only for flat rims
    double clearance = 0.1;  // How much wider and deeper the groove is
};
struct LipShapes {
    Shape lip;
    Shape groove;      // In a body that lies on the rim
    Shape ownGroove;   // In the body with the edges
};
[[nodiscard]] Result<LipShapes> MakeLip(const Shape& body, const LipSpec& spec);

/// A flat landing on a wall that is not flat. The wall keeps its thickness, so it is hollow behind.
struct RestSpec {
    Shape faces;      // The flat top
    Vec3 direction{}; // To the wall it stands on
    double thickness = 2.0;
    double draftDegrees = 0.0;
    bool hollow = true;
    bool clearAbove = true; // Take away what the body has over the landing
};
[[nodiscard]] Result<BodyChange> MakeRest(const Shape& body, const RestSpec& spec);

} // namespace spark3d::kernel
