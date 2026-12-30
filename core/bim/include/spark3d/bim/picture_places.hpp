#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

/// Good places for the camera in and around a building, and the height of the ground for its pictures
namespace spark3d::bim {

inline constexpr double kEyeHeight = 1.6; // Meters

struct EyePlace {
    enum class From {
        Room,
        MinusY, // Outside, before the side of the building that faces against the Y axis
        PlusX,
        PlusY,
        MinusX,
    };
    From from = From::Room;
    std::string room{};  // Its name
    std::string level{}; // Its name
    Vec3 eye{};
    Vec3 target{};
};

/// In front of each side of the building at the height of the eyes, and in each room
[[nodiscard]] std::vector<EyePlace> EyePlacesOf(const IfcDocument& building);

/// Where the ground lies: a little below the doors that are nearest to the height 0, which buildings are measured from,
/// or below the level that is nearest to it. Cellars lie below the ground then.
[[nodiscard]] double GroundHeightOf(const IfcDocument& building);

} // namespace spark3d::bim
