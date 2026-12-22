#pragma once

#include "spark3d/electronics/device.hpp"

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// A voltage that is applied to a connection from outside the board.
struct Supply {
    std::string net;
    double volts = 0.0;
};

/// How a device is connected and for how long it is simulated.
struct CircuitSetup {
    std::string ground; // The connection that all voltages are measured from
    std::vector<Supply> supplies;
    double seconds = 0.01;
};

/// Proposes the ground and the supplies from the names of the connections, such as GND and +5V.
/// Connections that a voltage regulator on the board feeds are left alone.
[[nodiscard]] CircuitSetup SuggestSetup(const Device& device);

/// The text that a document keeps for the setup.
[[nodiscard]] std::string Serialize(const CircuitSetup& setup);
[[nodiscard]] kernel::Result<CircuitSetup> ParseCircuitSetup(std::string_view text);

/// Reads a component value such as "4k7", "0.1 Ohm", "100nF/50V" or "2,2 µH" in base units.
[[nodiscard]] std::optional<double> ParseQuantity(std::string_view text);

/// A component that has a model in the simulation.
struct CircuitPart {
    enum class Limit { None, Power, Current, Voltage };

    std::string reference;
    std::string description; // Such as "Resistor 10k"
    std::string plus;        // The voltage across the part is between these two nodes
    std::string minus;
    double resistance = 0.0;  // Above zero: the current follows from the voltage
    std::string current;      // Otherwise the name of the simulated current, or nothing
    double currentSign = 1.0; // Makes a current from plus to minus positive
    bool powerKnown = true;
    Limit limitOf = Limit::None;
    double limit = 0.0; // What the part can stand, in W, A or V
};

struct LeftOut {
    std::string reference;
    std::string reason;
};

/// A device in the language of the circuit simulator.
struct Circuit {
    std::vector<std::string> netlist;
    std::map<std::string, std::string> nodeOfNet;
    std::vector<CircuitPart> parts;
    std::vector<LeftOut> leftOut;         // Components that take no part in the simulation
    std::vector<std::string> assumptions; // What the board does not say
};

[[nodiscard]] kernel::Result<Circuit> BuildCircuit(const Device& device, const CircuitSetup& setup);

/// What happened in one component.
struct PartResult {
    std::string reference;
    std::string description;
    double peakVoltage = 0.0; // Largest magnitudes
    double peakCurrent = 0.0;
    double averageCurrent = 0.0; // Of the magnitude
    std::optional<double> averagePower; // Heat, or for a supply the power it delivers
    CircuitPart::Limit limitOf = CircuitPart::Limit::None;
    double limit = 0.0;
    bool overLimit = false;
};

struct CircuitResult {
    std::vector<double> seconds;
    std::map<std::string, std::vector<double>> volts; // By connection
    std::vector<PartResult> parts;
};

/// Runs a circuit in SPARK3D's own simulation program, a separate process that contains ngspice.
[[nodiscard]] kernel::Result<CircuitResult> RunCircuit(
    const std::filesystem::path& program,
    const Circuit& circuit,
    std::chrono::milliseconds timeLimit = std::chrono::minutes(2));

} // namespace spark3d::electronics
