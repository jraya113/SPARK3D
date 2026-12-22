#pragma once

#include "spark3d/electronics/circuit.hpp"
#include "spark3d/electronics/device.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// One pin of a connector on one of the devices of an assembly.
struct WireEnd {
    std::string device; // PlacedDevice::id
    std::string connector;
    std::string pin; // Its number

    bool operator==(const WireEnd&) const = default;
};

/// A copper wire between two devices.
struct Wire {
    WireEnd from;
    WireEnd to;
    double area = 0.5;   // Of the copper, mm^2
    double meters = 0.5; // Its length
    /// The Harness feature that this is a wire of, or nothing. The length and the area then come
    /// from the wire with this place in it.
    std::string harness{};
    int harnessWire = 0;

    bool operator==(const Wire&) const = default;
};

/// The text that a document keeps for its wires.
[[nodiscard]] std::string Serialize(const std::vector<Wire>& wires);
[[nodiscard]] kernel::Result<std::vector<Wire>> ParseWires(std::string_view text);

/// Resistance of a warm copper wire, in ohms.
[[nodiscard]] double WireResistance(double area, double meters);

/// The most current for a single wire in free air, in A. For an area between two sizes it is that
/// of the smaller one, and 0 below the smallest size.
[[nodiscard]] double WireCurrentLimit(double area);

/// A device that is a part of an assembly.
struct PlacedDevice {
    std::string id;   // Stays the same when the part is renamed
    std::string name; // Shown to the user, and different for each part
    Device device;
    std::optional<CircuitSetup> setup; // As it is saved with the device
};

/// All devices of an assembly and their wires as one device. The connections are named after their
/// device, as in "Display:1/VCC", and the components too, as in "R4 (Display:1)".
struct WiredSystem {
    Device device;
    CircuitSetup setup;             // What the devices say, without voltages that a wire brings
    std::vector<std::string> notes; // What probably is a mistake, such as a device without a ground wire
};
[[nodiscard]] kernel::Result<WiredSystem> ConnectDevices(const std::vector<PlacedDevice>& devices, const std::vector<Wire>& wires);

/// The wires as a table for the workshop, with a comma between the cells: where each one starts and
/// ends, its copper and its length, and below them how much is needed of each size.
/// `harnesses` gives the names of the Harness features by their ID.
[[nodiscard]] std::string WireListCsv(
    const std::vector<PlacedDevice>& devices, const std::vector<Wire>& wires, const std::map<std::string, std::string>& harnesses);

/// The setup to simulate `system` with, from the one that was saved for it. Programs that were not
/// chosen for this assembly come from the devices, so they follow a change there.
[[nodiscard]] CircuitSetup UseSavedSetup(const WiredSystem& system, const CircuitSetup& saved);

/// The part of `setup` that has to be saved: programs that are the same as in the devices are left out.
[[nodiscard]] CircuitSetup SetupToSave(const WiredSystem& system, const CircuitSetup& setup);

} // namespace spark3d::electronics
