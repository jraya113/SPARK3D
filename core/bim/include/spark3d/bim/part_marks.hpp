#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <map>
#include <string>

namespace spark3d::bim {

/// The properties of doors and windows that drawings and lists use
inline constexpr const char* kMark = "Mark";   // A short name, such as "D101"
inline constexpr const char* kHinge = "Hinge"; // Doors: "start" or "end" of their line
inline constexpr const char* kOpens = "Opens"; // Doors: to the "left" or the "right" of their line

/// The mark of every door and window, by the ID of the part. Those without one get the next free one: D for doors and W
/// for windows, then the number of the storey, then two digits.
[[nodiscard]] std::map<std::string, std::string> MarksOf(const IfcDocument& building);

} // namespace spark3d::bim
