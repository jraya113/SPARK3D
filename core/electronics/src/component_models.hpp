#pragma once

#include "spark3d/electronics/circuit.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::electronics {

/// What a component model writes into the circuit.
struct ModelOutput {
    std::vector<std::string> lines;
    std::vector<CircuitPart> parts;
    std::vector<std::string> assumptions;
    std::vector<DigitDisplay> digits;
    std::string leftOut; // Why there is no model. Empty when there is one.
};

/// Makes the model of one component. `id` is unique and safe in a netlist, and `node` gives the
/// node of a pin. The models are SPARK3D's own: typical values of a kind of part, not the data of
/// a manufacturer.
/// `operation` says how the component is moved, or is null.
[[nodiscard]] ModelOutput ModelComponent(
    const Component& component, const std::string& id, const std::function<std::string(const Pin&)>& node,
    const Operation* operation = nullptr);

/// True for a component with no electrical function, such as a mounting hole or a test point.
[[nodiscard]] bool HasNoFunction(const Component& component);

/// The pin that a fixed voltage regulator feeds, or null for every other component.
[[nodiscard]] const Pin* RegulatorOutput(const Component& component);

[[nodiscard]] bool IsBattery(const Component& component);

/// A number as the simulator reads it, whatever the language of the computer.
[[nodiscard]] std::string SpiceNumber(double value);

[[nodiscard]] std::string Upper(std::string text);

} // namespace spark3d::electronics
