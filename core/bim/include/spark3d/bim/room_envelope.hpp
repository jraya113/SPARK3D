#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <map>
#include <string>
#include <vector>

/// What is around each room: its walls, its floor and its ceiling, what they are made of, and what is behind them
namespace spark3d::bim {

enum class Behind { Outside, Ground, Room };

struct EnvelopePatch { // A part, or several one after the other, that heat goes through
    std::vector<std::string> parts; // From the inside out. The first door or window comes first.
    IfcElementType kind = IfcElementType::Wall;
    double area = 0.0; // m2, inside
    double u = 0.0;    // W/(m2 K), with the air on both sides
};
struct EnvelopeFace {
    enum class Side { Wall, Floor, Ceiling };
    Side side = Side::Wall;
    std::vector<std::vector<Vec3>> outline; // Seen from outside, counterclockwise. Floors and ceilings can have holes.
    Vec3 out{};                             // Leads out of the room
    Behind behind = Behind::Outside;
    std::string room; // The ID of the one behind
    double area = 0.0;
    bool isOpen = false; // Nothing is between the two rooms.
    std::vector<EnvelopePatch> patches;
};
struct RoomEnvelope {
    std::string id;
    std::string name;
    std::string level;
    double area = 0.0;   // m2
    double volume = 0.0; // m3
    double bottom = 0.0; // Meters
    std::vector<EnvelopeFace> faces;
};
struct Envelopes {
    std::vector<RoomEnvelope> rooms;
    std::vector<std::string> notes; // Values that were assumed
};
/// Fails without rooms.
[[nodiscard]] Result<Envelopes> EnvelopesOf(const IfcDocument& building);

inline constexpr const char* kTransmittance = "ThermalTransmittance"; // Properties of doors, windows and their types, as IFC names them. W/(m2 K)
inline constexpr const char* kSolarGain = "SolarHeatGainTransmittance"; // How much of the sun's heat comes in, 0 to 1
inline constexpr const char* kLightTransmission = "LightTransmission";  // How much of the light, "GlazingAreaFraction" included
/// The value of the part, or else of its type, or else `usual`
[[nodiscard]] double GlassValue(const IfcDocument& building, const IfcElement& part, const char* key, double usual);

} // namespace spark3d::bim
