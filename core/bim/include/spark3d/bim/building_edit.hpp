#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

/// The name under which a SPARK3D document keeps its building, as the text of an IFC file. So the building is
/// saved, undone and restored together with the rest of the document.
inline constexpr const char* kBuildingRecord = "building";

/// Starts with one level at height 0 and `levels - 1` more above it, each `storyHeight` meters higher.
[[nodiscard]] IfcDocument EmptyBuilding(const std::string& name, int levels = 1, double storyHeight = 3.0);

/// An ID that no part has yet or had before, such as "WALL_3_k7q2x9".
[[nodiscard]] std::string NewPartId(const IfcDocument& building, IfcElementType type);
[[nodiscard]] std::string NewLevelId(const IfcDocument& building);
/// A name for people, such as "Wall 3".
[[nodiscard]] std::string NewPartName(const IfcDocument& building, IfcElementType type);
[[nodiscard]] const char* KindName(IfcElementType type) noexcept;

/// Moves a part by meters, with the doors and windows in it.
Result<bool> MovePart(IfcDocument& building, std::string_view id, const Vec3& by);

/// Copies a part with its doors and windows, and gives back the ID of the copy. With another level, the copy
/// stands as high above it as the part does above its own.
Result<std::string> CopyPart(IfcDocument& building, std::string_view id, const Vec3& by, std::string_view level = {});

/// Moves several parts together. A door or a window whose wall is among them goes along with it. When one cannot be
/// moved, nothing changes.
Result<bool> MoveParts(IfcDocument& building, const std::vector<std::string>& ids, const Vec3& by);

/// Moves one end of a wall, a beam, a duct or a pipe: 0 for the start and 1 for the end. Parts of the same kind that end at
/// the same place go along. The height of the end stays.
Result<bool> MoveEnd(IfcDocument& building, std::string_view id, std::size_t end, const Vec3& to);

/// Like MoveParts, and walls, beams, ducts and pipes that end at a moved one of their kind stay joined to it. Ducts and
/// pipes keep their directions, and the devices at them go along.
Result<bool> MoveJoined(IfcDocument& building, const std::vector<std::string>& ids, const Vec3& by);

/// Turns parts around an upright axis through `middle`, counterclockwise seen from above. Doors and windows go along with their walls.
Result<bool> TurnParts(IfcDocument& building, const std::vector<std::string>& ids, const Vec3& middle, double degrees);

/// Copies in a row, and the row again beside itself
struct Rows {
    Vec3 step{};      // From one copy to the next
    int copies = 1;   // Without the part itself
    Vec3 rowStep{};   // From one row to the next
    int rows = 1;     // With the row of the part itself
};
/// Gives back the IDs of the copies, without their doors and windows.
Result<std::vector<std::string>> CopyParts(IfcDocument& building, const std::vector<std::string>& ids, const Rows& rows, std::string_view level = {});

/// Lets the top of an upright part stay at the same distance from this level when the level moves. Empty for a height of its own.
void TieTop(IfcElement& part, const std::string& level);
[[nodiscard]] std::string TopLevelOf(const IfcElement& part);

} // namespace spark3d::bim
