#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

/// Sloped roofs, the walls that go up to them, ceilings and glass walls
namespace spark3d::bim {

enum class RoofKind { Hip, Gable, Shed };

/// The slopes in degrees for the sides of an outline. Gables come at the ends, which are the short sides between two outer
/// corners. A shed roof rises from its longest side.
[[nodiscard]] std::vector<double> SlopesFor(const std::vector<Vec3>& outline, RoofKind kind, double degrees);

/// The outer edge of the walls on a level. Empty when they do not close.
[[nodiscard]] std::vector<Vec3> OuterEdgeOf(const IfcDocument& building, const std::string& level);
/// The upper edge of the highest wall on a level, above that level. Walls below a roof count with their own height.
[[nodiscard]] double WallTopOn(const IfcDocument& building, const std::string& level);

struct SlopedRoof {
    std::vector<Vec3> outline;  // Over the outer faces of the walls
    std::vector<double> slopes; // In degrees, one for each side of the outline
    double overhang = 0.0;
    double thickness = 0.3;
    double lift = 0.0; // How high above the level the lower side of the roof meets the outline
};
Result<std::string> AddSlopedRoof(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, const SlopedRoof& roof, const std::string& material);

/// Lets the walls below a sloped roof go up to it. Without IDs these are all whose top is within half a story of its lower
/// edge. Gives back how many there are.
Result<int> AttachWalls(IfcDocument& building, const std::string& roof, const std::vector<std::string>& walls = {});
/// They get their own height back.
void DetachWalls(IfcDocument& building, const std::vector<std::string>& walls);
/// The ID of the roof that a wall goes up to, or nothing
[[nodiscard]] std::string RoofOver(const IfcElement& wall);

/// `below` is how far its lower side is above the level.
Result<std::string> AddCeiling(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, std::vector<std::vector<Vec3>> outline, double below,
                               double thickness, const std::string& material);

struct GlassWallSizes {
    double height = 3.0;
    double depth = 0.1;
    double frame = 0.05;
    double paneWidth = 1.25;
    double paneHeight = 1.5;
};
/// `material` is that of the frames.
Result<std::string> AddGlassWall(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, const Vec3& from, const Vec3& to, const GlassWallSizes& sizes,
                                 const std::string& material);

} // namespace spark3d::bim
