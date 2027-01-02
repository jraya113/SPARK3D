#include "occupancy.hpp"

#include <stdexcept>
#include <string>

namespace spark3d::bim {

std::optional<int> OccupancyOf(const IfcElement& room) {
    const auto found = room.properties.find("Occupancy");
    if (found == room.properties.end()) {
        return std::nullopt;
    }
    try {
        return std::stoi(found->second);
    } catch (const std::invalid_argument&) {
        return std::nullopt; // A text such as "unknown"
    } catch (const std::out_of_range&) {
        return std::nullopt;
    }
}

} // namespace spark3d::bim
