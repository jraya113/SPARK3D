#include "rocket_studies.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/flutter.hpp"
#include "spark3d/rocketry/materials.hpp"
#include "spark3d/rocketry/vertical_flight.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

std::optional<RocketWind> WindAround(const document::Rocket& rocket, std::span<const document::FeatureNode> features,
                                     const rocketry::FlightSetup& setup, bool motorsFit) {
    if (!rocket.design.Problems().empty()) {
        return {};
    }
    const auto nose = std::ranges::find(features, rocket.noseFeatureId, &document::FeatureNode::id);
    if (nose == features.end()) {
        return {};
    }
    RocketWind wind{rocket.noseFeatureId, rocket.name, nose->outputBodyId, kFastestStudyWind};
    if (const auto motors = setup.Plan(rocket.design); motors && motorsFit) {
        const auto flight = rocketry::EstimateVerticalFlight(rocket.design, *motors, setup.Conditions());
        if (flight.liftsOff) {
            wind.speed = std::min(wind.speed, flight.maxSpeed);
        }
    }
    const auto air = rocketry::StandardAir(setup.siteHeight);
    wind.density = air.density;
    wind.viscosity = air.density * air.kinematicViscosity;
    const rocketry::RocketAerodynamics aerodynamics(rocket.design);
    wind.drag = 0.5 * air.density * wind.speed * wind.speed * aerodynamics.ReferenceArea() * aerodynamics.Drag(wind.speed, air).Total();
    return wind;
}

std::vector<FinLoad> FinLoads(const document::Rocket& rocket, std::span<const document::FeatureNode> features,
                              const rocketry::FlightSetup& setup) {
    const auto& design = rocket.design;
    const auto motors = setup.Plan(design);
    if (!motors || !design.Problems().empty()) {
        return {};
    }
    const auto flight = rocketry::EstimateVerticalFlight(design, *motors, setup.Conditions());
    const auto checks = rocketry::CheckFins(design, *motors, flight, setup.Conditions());
    const double air = rocketry::StandardAir(setup.siteHeight).density;

    // The checks list the fins of the rocket and then those of each side group, in history order.
    std::vector<std::vector<const document::FeatureNode*>> sets(design.sides.size() + 1);
    for (const auto& feature : features) {
        const auto part = std::ranges::find(rocket.featureIds, feature.id);
        if (part != rocket.featureIds.end() && feature.type == document::FeatureType::RocketFins) {
            sets[static_cast<std::size_t>(rocket.featureSides[static_cast<std::size_t>(part - rocket.featureIds.begin())] + 1)]
                .push_back(&feature);
        }
    }
    std::vector<FinLoad> loads;
    std::size_t next = 0;
    for (std::size_t group = 0; group < sets.size(); ++group) {
        const auto* side = group == 0 ? nullptr : &design.sides[group - 1];
        const auto& own = side ? side->design : design;
        for (std::size_t i = 0; i < own.fins.size() && i < sets[group].size() && next < checks.size(); ++i, ++next) {
            const auto& feature = *sets[group][i];
            FinLoad load;
            load.name = checks[next].name;
            load.bodyId = feature.outputBodyId;
            load.axis = rocket.tip;
            if (side) { // The first of them
                load.axis.x += 1000.0 * side->distance * std::cos(side->turn);
                load.axis.y += 1000.0 * side->distance * std::sin(side->turn);
            }
            const auto material = feature.parameters.find(document::param::kMaterial);
            load.material = rocketry::LibraryName(material == feature.parameters.end() ? rocketry::kBalsa : static_cast<int>(material->second));
            load.force = rocketry::FinSideForce(own.fins[i], own.MaxRadius(), checks[next].highestPressure, flight.maxMach,
                                                kFinLoadAngle * std::numbers::pi / 180.0);
            load.speed = std::sqrt(2.0 * checks[next].highestPressure / air);
            loads.push_back(std::move(load));
        }
    }
    return loads;
}

} // namespace spark3d::ui::desktop
