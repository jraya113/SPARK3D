#pragma once

#include "component_models.hpp"

namespace spark3d::electronics {

/// The letters at the start of a reference, in capitals: "R" for "R12".
[[nodiscard]] std::string Prefix(const std::string& reference);

/// Models of the parts that a person moves, sees or hears: switches, relays, lamps, motors, servos,
/// buzzers and displays of digits. Nothing when the component is none of them.
[[nodiscard]] std::optional<ModelOutput> ModelLoad(
    const Component& component, const std::string& id, const std::function<std::string(const Pin&)>& node, const Operation* operation);

/// The model of a potentiometer whose wiper is at this part of its way, from pin 1 (0) to pin 3 (1).
[[nodiscard]] ModelOutput ModelPotentiometer(
    const Component& component, const std::string& id, const std::function<std::string(const Pin&)>& node, double position);

} // namespace spark3d::electronics
