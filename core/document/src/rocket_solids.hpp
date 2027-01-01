#pragma once

#include "feature_support.hpp"
#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/rocketry/rocket_shapes.hpp"

#include <cstddef>
#include <vector>

namespace spark3d::document {

/// Stands behind the ID of the body of a side booster, with its number, for the other ones of its group.
inline constexpr const char* kSideCopy = ".side";

/// A ring in the tube, in meters from the tip of the nose
struct RocketRing {
    double start = 0.0;
    double thickness = 0.0;
    double outerRadius = 0.0;
    double innerRadius = 0.0;
};

/// What one feature adds to a rocket. Lengths are in meters from the tip of the nose.
struct RocketPart {
    std::size_t rocket = 0;
    int stage = 0;
    double start = 0.0;
    double length = 0.0;
    rocketry::BodySection section; // Of a nose cone, a body tube or a transition
    rocketry::RocketShoulder front;
    rocketry::RocketShoulder rear;
    bool isTube = false;
    bool isTaken = false; // Another part follows this one
    double innerRadius = 0.0; // At the back end
    double outerRadius = 0.0; // Of a motor mount or a launch lug
    rocketry::FinSet fins;
    double bodyRadius = 0.0; // Under the fins or the launch lug
    std::vector<RocketRing> rings;
    std::vector<kernel::Vec2> tubes; // Of a motor mount, around the axis
    std::vector<rocketry::RailButton> buttons;
    int side = -1; // The group beside the rocket. Lengths then count from the tip of its own nose.
};

/// The solids of a part on the first body, with the nose tip of the rocket or the side booster at `tip`.
[[nodiscard]] support::Outcome MakeRocketSolids(const FeatureNode& f, const RocketPart& part, const kernel::Vec3& tip);

/// Puts copies of the solids around the rocket, one for each side booster of the group.
[[nodiscard]] support::Outcome AroundRocket(const FeatureNode& f, const support::Outcome& made, const kernel::Vec3& tip,
                                            const rocketry::SideGroup& side);

} // namespace spark3d::document
