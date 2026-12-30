#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

/// Stage C parametric Native-IFC4 BIM authoring tools (zero Qt, pure C++20).
/// All operations mutate the authoritative IfcDocument directly (Bonsai-style)
/// and validate geometric/level constraints before committing.
class BimAuthoring {
public:
    static Result<std::string> AddWallBetween(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        const Vec3& startXY,
        const Vec3& endXY,
        double thicknessM = 0.20,
        double heightM = 3.20,
        const std::string& material = "CMU 200mm");

    static Result<std::string> AddHostedOpening(
        IfcDocument& doc,
        const std::string& hostWallGlobalId,
        const std::string& globalId,
        const std::string& name,
        IfcElementType type, // Door or Window
        double offsetAlongWallM,
        double sillHeightM,
        double widthM,
        double heightM,
        const std::string& material = "Aluminum / Glass");

    static Result<std::string> AddSlab(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        double minX,
        double minY,
        double maxX,
        double maxY,
        double thicknessM = 0.25,
        const std::string& material = "Concrete C30");

    /// A floor, a flat roof or a room with any outline: the outer edge, and after it the edges of holes. `heightM` is
    /// the thickness, or the height of the room.
    static Result<std::string> AddOutline(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        IfcElementType type, // Slab, Roof or Space
        std::vector<std::vector<Vec3>> outline,
        double heightM,
        const std::string& material = "Concrete C30");

    static Result<std::string> AddStructuralColumn(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& baseLevelGlobalId,
        const std::string& topLevelGlobalId,
        double x,
        double y,
        double sectionSizeM = 0.30,
        const std::string& material = "Steel A992");

    static Result<std::string> AddStructuralBeam(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        const Vec3& startXY,
        const Vec3& endXY,
        double widthM = 0.25,
        double depthM = 0.40,
        double topOffsetBelowLevelM = 0.0,
        const std::string& material = "Steel A992");

    /// Routes a connected multi-segment MEP Duct or Pipe run through `waypoints`.
    /// Returns the list of generated segment GlobalIds. Without a name, the segments get the next free ones, such as "Duct 2".
    static Result<std::vector<std::string>> AddMepRun(
        IfcDocument& doc,
        const std::string& idPrefix,
        const std::string& levelGlobalId,
        IfcElementType type, // Duct or Pipe
        const std::vector<Vec3>& waypoints,
        double widthOrDiaM = 0.30,
        double heightM = 0.30,
        const std::string& material = "Galvanized Steel",
        const std::string& name = {},
        bool isRound = false); // Pipes always are.

    static Result<std::string> AddRoomSpace(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        double minX,
        double minY,
        double maxX,
        double maxY,
        double heightM = 2.95,
        int occupancy = 10);

    static Result<std::string> AddStair(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& baseLevelGlobalId,
        const std::string& topLevelGlobalId,
        double minX,
        double minY,
        double widthM = 1.40,
        double runLengthM = 4.20,
        int stepCount = 12,
        const std::string& material = "Concrete / Steel");

    static Result<std::string> AddFooting(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        double centerX,
        double centerY,
        double sizeX = 1.30,
        double sizeY = 1.30,
        double thicknessM = 0.50,
        const std::string& material = "Concrete C30");

    static Result<std::string> AddRoof(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        double minX,
        double minY,
        double maxX,
        double maxY,
        double thicknessM = 0.30,
        const std::string& material = "Membrane + Rigid Insulation");

    /// Automatically routes a clashing MEP duct/pipe underneath the obstructing
    /// element by splitting into a lowered run with vertical jog segments.
    static Result<std::vector<std::string>> RouteAroundClash(
        IfcDocument& doc,
        std::string_view clashId,
        double extraClearanceM = 0.08);

    /// Places a single MEP terminal fixture (Diffuser, Luminaire, Sprinkler, Plumbing)
    /// inside the document with semantic `FixtureKind` property.
    static Result<std::string> AddMepFixture(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        const std::string& fixtureKind,
        const Vec3& center,
        double sizeX = 0.60,
        double sizeY = 0.60,
        double heightM = 0.15,
        const std::string& material = "Painted Aluminum");

    /// Auto-arrays MEP ceiling fixtures across the footprint of an `IfcSpace` room.
    static Result<std::vector<std::string>> AutoArrayRoomFixtures(
        IfcDocument& doc,
        const std::string& spaceGlobalId,
        const std::string& fixtureKind = "Diffuser",
        double spacingXM = 3.0,
        double spacingYM = 3.0);

    /// Duplicates a wall parallel to itself by `offsetM` along its perpendicular axis.
    static Result<std::string> OffsetWall(
        IfcDocument& doc,
        std::string_view sourceWallId,
        const std::string& newWallId,
        double offsetM);

    /// Splits a wall into two collinear segments at its midpoint, reassigning hosted openings.
    static Result<std::pair<std::string, std::string>> SplitWallMidpoint(
        IfcDocument& doc,
        std::string_view wallGlobalId);

    /// Authors a parametric sloped ramp (`IfcRamp` proxy) with `RampSlopePct` property.
    static Result<std::string> AddRamp(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& name,
        const std::string& levelGlobalId,
        const Vec3& startXY,
        double lengthM,
        double widthM,
        double riseM);

    /// Generates a full structural column + beam + footing bay grid in one operation.
    static Result<int> GenerateBayGrid(
        IfcDocument& doc,
        int baysX,
        int baysY,
        double spanXM,
        double spanYM,
        int stories,
        double storyHeightM = 3.6);

    /// Adds perimeter parapet walls around a flat roof slab.
    static Result<std::vector<std::string>> AddParapetWalls(
        IfcDocument& doc,
        std::string_view roofGlobalId,
        double parapetHeightM = 1.05,
        double thicknessM = 0.20);

    /// Adds a vertical elevator/stair core enclosure spanning all levels.
    static Result<std::vector<std::string>> AddElevatorCore(
        IfcDocument& doc,
        const std::string& idPrefix,
        double minX,
        double minY,
        double widthM = 2.6,
        double depthM = 2.6,
        double thicknessM = 0.25);

    /// Adds a structural diagonal X-brace bay between two XY points across a level height.
    static Result<std::vector<std::string>> AddXBrace(
        IfcDocument& doc,
        const std::string& idPrefix,
        const std::string& levelGlobalId,
        const Vec3& startXY,
        const Vec3& endXY,
        double heightM = 3.6);
};

} // namespace spark3d::bim
