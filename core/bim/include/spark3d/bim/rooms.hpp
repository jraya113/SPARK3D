#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <string_view>
#include <vector>

/// Rooms that take their outline from the walls around them, and change with these walls
namespace spark3d::bim {

using Outline = std::vector<std::vector<Vec3>>;

/// The space between the walls around a point: its edge along the faces of the walls, and after it the edges of what stands
/// free inside. Fails when the point is in a wall, or when the walls leave a gap. The walls have to be joined already, see
/// UpdateShapes.
[[nodiscard]] Result<Outline> RoomAround(const IfcDocument& building, std::string_view levelId, const Vec3& point);

/// Adds a room between the walls around a point. It changes with them from then on.
Result<std::string> AddRoomAround(IfcDocument& building, const std::string& id, const std::string& name, const std::string& levelId, const Vec3& point, double height);

void SetFollowsWalls(IfcElement& room, bool follows);
[[nodiscard]] bool FollowsWalls(const IfcElement& room);

/// The rooms that should follow their walls, but whose walls leave a gap now
[[nodiscard]] std::vector<std::string> OpenRooms(const IfcDocument& building);

} // namespace spark3d::bim
