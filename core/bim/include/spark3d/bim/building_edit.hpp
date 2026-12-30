#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <string_view>

namespace spark3d::bim {

/// The name under which a SPARK3D document keeps its building, as the text of an IFC file. So the building is
/// saved, undone and restored together with the rest of the document.
inline constexpr const char* kBuildingRecord = "building";

/// Starts with one level at height 0 and `levels - 1` more above it, each `storyHeight` meters higher.
[[nodiscard]] IfcDocument EmptyBuilding(const std::string& name, int levels = 1, double storyHeight = 3.0);

/// An ID that no part and no level has yet, such as "WALL_3".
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

} // namespace spark3d::bim
