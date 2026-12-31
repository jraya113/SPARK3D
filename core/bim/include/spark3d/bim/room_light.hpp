#pragma once

#include "spark3d/bim/room_envelope.hpp"
#include "spark3d/bim/sun_position.hpp"

#include <array>
#include <string>
#include <vector>

/// How much light and heat the sky and the sun bring into the rooms
namespace spark3d::bim {

struct RoomLight {
    std::string id;
    std::string name;
    double daylight = 0.0; // The daylight factor in the middle of the room at the height of a table, in percent
    double least = 0.0;    // Of a grid of places half a meter from the walls
    double average = 0.0;
};
/// Under a sky full of clouds, after the CIE: straight from the sky, back from what stands outside, and back from the walls
[[nodiscard]] std::vector<RoomLight> DaylightOf(const IfcDocument& building, const Envelopes& envelopes);

struct RoomSun {
    std::string id;
    std::string name;
    std::array<double, 24> watts{}; // In the middle of each hour
    [[nodiscard]] double Most() const;
    [[nodiscard]] double KilowattHours() const;
};
/// The heat of the sun through the windows on a clear day. The building, its roofs and its neighbors throw shadows.
/// `day` says the date and the zone of the clocks. Its hour does not count.
[[nodiscard]] std::vector<RoomSun> SunIntoRooms(const IfcDocument& building, const Envelopes& envelopes, const SitePlace& place, const SunMoment& day);

} // namespace spark3d::bim
