#pragma once

#include "spark3d/bim/room_envelope.hpp"

#include <string>
#include <vector>

/// How much heat each room needs on the coldest day, to choose radiators and a boiler
namespace spark3d::bim {

struct HeatRules {
    double outside = -10.0;    // °C on the coldest days
    double yearly = 10.0;      // °C on average, which the ground has
    double inside = 20.0;      // °C in rooms without a temperature of their own
    double airChanges = 0.5;   // Of the whole air of the room in an hour
    double bridges = 0.05;     // W/(m2 K) more for corners and edges
};

struct RoomHeat {
    std::string id;
    std::string name;
    double area = 0.0;
    double temperature = 0.0;
    double walls = 0.0; // W
    double windows = 0.0; // With doors
    double floor = 0.0;
    double roof = 0.0;
    double air = 0.0;
    double planned = 0.0; // Of the radiators in the room
    [[nodiscard]] double Total() const { return walls + windows + floor + roof + air; }
};

inline constexpr const char* kRoomTemperature = "RoomTemperature"; // A property of rooms, °C
[[nodiscard]] double RoomTemperatureOf(const IfcElement& room, double usual);

/// After the simplified way of EN 12831, with U-values after ISO 6946 and floors on the ground after ISO 13370
[[nodiscard]] std::vector<RoomHeat> HeatLossOf(const IfcDocument& building, const Envelopes& envelopes, const HeatRules& rules);

/// Of a floor on the ground: its area, the length of its edge to the outside, the thickness of the walls and the
/// resistance of the floor without the air. ISO 13370
[[nodiscard]] double GroundFloorU(double area, double edge, double wallThickness, double resistance);

} // namespace spark3d::bim
