#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/rocket_design.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace spark3d::document {

struct RocketParachute {
    std::string name;
    double diameter = 0.0; ///< In meters.
    double dragCoefficient = 0.0;
    int stage = 0;
    bool dropsOff = false; ///< With a side booster
    rocketry::ParachuteOpening opening = rocketry::ParachuteOpening::Charge;
    double openHeight = 0.0; ///< In meters above the launch site
    double openDelay = 0.0;  ///< In seconds

    [[nodiscard]] double DragArea() const;
};

/// A rocket as the features of a document describe it, ready for the calculations in `rocketry`.
struct Rocket {
    std::string noseFeatureId;
    std::string name;
    kernel::Vec3 tip{}; ///< Of the nose, in the model. The rocket points up from there.
    rocketry::RocketDesign design;
    std::vector<RocketParachute> parachutes;
    /// Every feature that belongs to it, in history order.
    std::vector<std::string> featureIds;
    std::vector<int> featureStages; ///< The stage of each of them, counted from the nose.
    /// The place in `design.sides` of the group that each of them belongs to, or -1.
    std::vector<int> featureSides;

    /// Those that bring the top stage down, for the calculations.
    [[nodiscard]] std::vector<rocketry::Parachute> TopParachutes() const;
    /// Drag coefficient times area of the parachutes in the top stage, all open.
    [[nodiscard]] double ParachuteDragArea() const;
};

/// The rockets that the features make. Each nose cone starts one, and the parts that follow it name
/// the part that they join. A nose cone that names a body tube starts side boosters instead. Features that take no part in the model now are left out.
[[nodiscard]] std::vector<Rocket> RocketsOf(std::span<const FeatureNode> features);

/// The space that a rocket takes up in the air, as one solid in the model: its closed outside with the
/// fins and everything beside it. The tubes are filled, and launch lugs are left out.
[[nodiscard]] kernel::Result<kernel::Shape> OutsideOf(const Rocket& rocket);

[[nodiscard]] bool IsRocketPart(FeatureType type);

/// What keeps a rocket part from joining the parts before it, in plain words. Empty when it fits.
[[nodiscard]] std::string RocketPartProblem(std::span<const FeatureNode> earlier, const FeatureNode& part);

/// The shape parameter that a nose or a transition gets when it names none.
[[nodiscard]] double UsualShapeParameter(rocketry::NoseShape shape);

/// What a new part can take over from the body that it joins, in millimeters.
struct RocketJoint {
    double foreDiameter = 0.0;
    double aftDiameter = 0.0;
    double innerDiameter = 0.0; ///< At the back end. 0 for a solid part.
    double length = 0.0;
    bool isTube = false; ///< Straight, so fins, lugs and motor mounts can go on it.
    bool isLast = false; ///< Nothing follows it yet.
    bool isBeside = false; ///< On a side booster
};
/// Nothing when the body is not a nose cone, a body tube or a transition.
[[nodiscard]] std::optional<RocketJoint> RocketJointOf(std::span<const FeatureNode> features,
                                                       const std::string& bodyId);

} // namespace spark3d::document
