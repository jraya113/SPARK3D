#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

/// The circuits of a building: which sockets, lights and machines hang on which breaker of a distribution board
namespace spark3d::bim {

struct CircuitRules {
    bool isUs = false; // 120 and 240 V with AWG cables, instead of 230 and 400 V
    int lights = 12;   // At most on one circuit
    int sockets = 8;
};

struct Circuit {
    std::string id;
    std::string name;
    std::string board; // Its name
    std::vector<std::string> devices; // IDs
    int phases = 1;
    double voltage = 0.0;
    double load = 0.0;    // W, with everything on
    double current = 0.0; // A, with everything on
    double breaker = 0.0; // A
    std::string cable;    // "2.5 mm²" or "AWG 12"
    double length = 0.0;  // Meters along the walls from device to device, a first estimate
    double drop = 0.0;    // Percent of the voltage at the last device
    double mostDrop = 0.0;
    [[nodiscard]] bool IsRight() const { return current <= breaker && drop <= mostDrop; }
};

/// Puts every socket, light and machine on a circuit of the nearest board of its level. Circuits that were made this way
/// before are replaced, and those of other programs stay. Fails without a board or without devices.
Result<bool> MakeCircuits(IfcDocument& building, const CircuitRules& rules);
/// The circuits with their boards, breakers and cables as the devices are now
[[nodiscard]] std::vector<Circuit> CircuitsOf(const IfcDocument& building);

} // namespace spark3d::bim
