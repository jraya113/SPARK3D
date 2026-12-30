#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

/// Devices that ducts, pipes and cables lead to: air outlets, radiators, washbasins, sockets and what feeds them
namespace spark3d::bim {

enum class Service { Air,
                     Water, // For drinking and washing
                     Heat,  // Water for heating
                     Power };

struct EquipmentKind {
    const char* name = "";     // In English
    const char* ifcClass = ""; // With its predefined type
    Service service = Service::Air;
    bool isSource = false; // Feeds the others: a fan, a boiler, a water meter, a distribution board
    Vec3 size{};           // Meters
    double height = 0.0;   // Of its bottom above the floor
    double flow = 0.0;     // Liters per second of air or drinking water
    double heat = 0.0;     // Watts that it gives to a room
    double power = 0.0;    // Watts of electricity
};
[[nodiscard]] const std::vector<EquipmentKind>& EquipmentKinds();
/// Also for devices from other programs, by their class in IFC. Null for all other parts.
[[nodiscard]] const EquipmentKind* EquipmentKindOf(const IfcElement& part);

inline constexpr const char* kFlow = "FlowLitersPerSecond"; // Properties of a device. Without them, its kind says the value.
inline constexpr const char* kHeat = "HeatW";
inline constexpr const char* kPower = "PowerW";
[[nodiscard]] double FlowOf(const IfcElement& device);
[[nodiscard]] double HeatOf(const IfcElement& device);
[[nodiscard]] double PowerOf(const IfcElement& device);

/// Adds a device with the middle of its base at this place.
Result<std::string> AddEquipment(IfcDocument& building, const EquipmentKind& kind, const std::string& level, const Vec3& base, double turnDegrees);

/// Leads a new duct or pipe from the device straight up or down, and then square to the nearest one of the building.
/// Gives back the IDs of the new runs.
Result<std::vector<std::string>> ConnectToRun(IfcDocument& building, const std::string& device);

} // namespace spark3d::bim
