#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// What lies around a building: the ground with its heights, and the line of the property. Both are parts of the building
/// with a shape, so other programs see them too, and keep what they were made from in their properties.
namespace spark3d::bim {

inline constexpr const char* kTerrain = "TerrainPoints";
inline constexpr const char* kPropertyLine = "PropertyLine";

/// The ground. It is dug out by itself where floors and walls of the building lie in it.
struct Terrain {
    std::vector<Vec3> points; // Measured heights
    double depth = 1.0;       // How much of the ground is shown below its lowest point

    bool operator==(const Terrain&) const = default;
};

struct PropertyLine {
    std::vector<Vec3> corners; // Without heights
    double setback = 0.0;      // How far walls and columns have to stay away from the line, or 0

    bool operator==(const PropertyLine&) const = default;
};

[[nodiscard]] bool IsSitePart(const IfcElement& part);
[[nodiscard]] bool HasSiteParts(const IfcDocument& building);
/// The building alone, for lists, checks and most drawings
[[nodiscard]] IfcDocument WithoutSite(const IfcDocument& building);

/// These take the place of an older one, and give back the ID.
Result<std::string> SetTerrain(IfcDocument& building, const Terrain& terrain);
Result<std::string> SetPropertyLine(IfcDocument& building, const PropertyLine& line);
[[nodiscard]] std::optional<Terrain> TerrainOf(const IfcDocument& building);
[[nodiscard]] std::optional<PropertyLine> PropertyLineOf(const IfcDocument& building);
/// The earth that is dug out for the building, in m3
[[nodiscard]] double DugOut(const IfcDocument& building);
/// The height of the ground at a place. Without a terrain, and around it, that is GroundHeightOf.
[[nodiscard]] std::function<double(double x, double y)> GroundOf(const IfcDocument& building);
/// Digs again when the floors or the walls in the ground have moved. UpdateShapes calls this.
void UpdateSite(IfcDocument& building);

/// Reads measured points from a text with one point in each line: x, y and the height in meters, with a number before and
/// a note after them if there are any. Fails when it has fewer than three.
[[nodiscard]] Result<std::vector<Vec3>> PointsFrom(std::string_view text);
/// The first two numbers of each line as the corners of a line on the ground
[[nodiscard]] std::vector<Vec3> CornersFrom(std::string_view text);
/// At most this many points stay, spread evenly.
inline constexpr std::size_t kMostTerrainPoints = 600;
[[nodiscard]] std::vector<Vec3> Thinned(const std::vector<Vec3>& points, std::size_t most = kMostTerrainPoints);

/// In m2
[[nodiscard]] double AreaOf(const PropertyLine& line);
/// Parts that stand outside the property line, or closer to it than the setback
struct SiteFault {
    std::string part;
    bool isOutside = false;
    double distance = 0.0; // To the line, in meters
};
[[nodiscard]] std::vector<SiteFault> SiteFaultsOf(const IfcDocument& building);

} // namespace spark3d::bim
