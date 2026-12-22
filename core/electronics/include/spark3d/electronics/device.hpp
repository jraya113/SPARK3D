#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// One metal contact of a component.
struct Pin {
    std::string number;
    std::string name; // Such as "VCC", or nothing
    std::string net;  // The connection it belongs to, or nothing
    kernel::Vec3 position{};
};

struct Component {
    std::string reference; // Such as "J1"
    std::string value;     // Such as "10k"
    std::string package;   // Such as "Resistor_SMD:R_0603"
    kernel::Vec3 position{};
    bool onBottom = false;
    bool isConnector = false; // Wires from outside can be attached to it
    std::vector<Pin> pins;
};

/// A wire that joins two connections of a device that is made of several.
struct Link {
    std::string name; // Shown to the user
    std::string from; // Connections
    std::string to;
    double ohms = 0.0;
    double amps = 0.0; // The most it can carry, or 0 when that is not known
};

/// What SPARK3D knows about an electronic device besides its shape. Lengths are in millimeters.
/// The origin is the middle of the board outline, X points right and Y up on the drawing of the
/// board, and the board lies between z = 0 and its thickness.
struct Device {
    std::string name;
    kernel::Vec2 size{};
    double thickness = 0.0;
    std::vector<Component> components;

    // Only in the device that ConnectDevices makes of the devices in an assembly. Not saved.
    std::vector<Link> links{};
    std::map<std::string, std::string> groundOfNet{}; // What a supply of a connection is measured from

    /// The names of all connections, each once and in alphabetical order.
    [[nodiscard]] std::vector<std::string> Nets() const;
    [[nodiscard]] std::vector<const Component*> Connectors() const;
};

/// The text that a document keeps for its device.
[[nodiscard]] std::string Serialize(const Device& device);
[[nodiscard]] kernel::Result<Device> ParseDevice(std::string_view text);

} // namespace spark3d::electronics
