#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::sheetmetal {

/// The numbers are stored in documents, so append new entries and never reorder them.
enum class BendReliefType {
    None,
    Rectangular,
    Round,
};

/// What every bend of a part shares, unless a feature says otherwise.
struct SheetMetalRule {
    double thicknessMm = 2.0;
    double bendRadiusMm = 2.0; // On the inside of the bend
    double kFactor = 0.44;
    double reliefWidthMm = 2.0;
    double reliefDepthMm = 3.0;
};

/// One bend in the flat pattern.
struct FlatBend {
    std::string id;     // "bend_1" and so on. A document gives it the name of its feature
    int faceIndex = -1; // Of the bend in the folded body
    double angleDeg = 90.0;
    double radiusMm = 2.0; // Inside
    double kFactor = 0.44;
    double bendAllowanceMm = 0.0;
    double bendDeductionMm = 0.0;
    bool up = true; // Folds towards the viewer of the flat pattern
    /// Only a line for whoever forms the sheet. The part has no bend there, and no face.
    bool isMark = false;
    /// The center line of the bend, in pieces where a cutout interrupts it.
    std::vector<std::pair<kernel::Vec2, kernel::Vec2>> lines;
};

/// The shape of a punch. Stored in documents.
enum class PunchKind {
    Round,
    Rectangle,
    Slot,   // With round ends
    Dimple, // Raises the sheet and leaves it whole
    Outline, // Any closed outline
};

/// Where one punch was used, to find it again in the flat pattern.
struct PunchMark {
    std::string id;
    PunchKind kind = PunchKind::Round;
    double lengthMm = 0.0;
    double widthMm = 0.0;
    double heightMm = 0.0;
    bool up = true;       // A dimple rises towards the side of `normal`
    kernel::Vec3 normal{}; // Of the face that was punched
    std::vector<kernel::Vec3> places;
    double reachMm = 0.0; // From a place to the farthest point of the shape
};

struct FlatPunch {
    PunchMark punch; // With `up` as the viewer of the flat sheet sees it
    std::vector<kernel::Vec2> places;
};

/// The unfolded sheet in millimetres, with its lower left corner at the origin.
struct FlatPattern {
    std::vector<kernel::ProfileCurve> outline; // The edges of the sheet, holes included
    std::vector<kernel::ProfileCurve> forms;   // Where a punched shape such as a dimple begins
    std::vector<FlatBend> bends;
    std::vector<FlatPunch> punches;
    double lengthMm = 0.0; // Along X
    double widthMm = 0.0;  // Along Y
    /// Where the flat sheet lies in the model when the face that the unfolding begins with stays in place.
    kernel::Plane3 place{};
    double thicknessMm = 0.0;
    double areaMm2 = 0.0;
    int lostMarks = 0; // Lines for forming that do not lie on a flat face of the sheet
};

/// Lines on flat faces of the part that the flat pattern shows like the middle of a bend.
struct FormingMark {
    std::string id;
    std::vector<std::pair<kernel::Vec3, kernel::Vec3>> lines;
    double angleDeg = 90.0;
    double radiusMm = 2.0;
    bool up = true; // Towards the side of the sheet that the lines were drawn on
};

struct UnfoldOptions {
    double kFactor = 0.44;
    int stationaryFace = -1; // The flat face that stays in place. -1 takes the largest one
    std::vector<FormingMark> marks;
    std::vector<PunchMark> punches;
};

/// A part taken apart into flat pieces and bends, with the place of each in the flat sheet.
struct SheetDevelopment;
using DevelopmentPtr = std::shared_ptr<const SheetDevelopment>;

/// One fold of a flange or hem, seen along the edge: a bend, then a straight piece.
struct FoldStep {
    double angleDeg = 90.0; // Negative turns back the other way. Not for the first step
    double radiusMm = 2.0;  // Inside
    double legMm = 0.0;    // Length of the straight piece. 0 ends with the bend
};

/// Where the height of a flange starts. Stored in documents.
enum class HeightFrom {
    OuterFaces, // Where the outer sides of the wall and the sheet would meet
    InnerFaces, // Where their inner sides would meet
    BendEnd,    // Where the bend ends, so it is the length of the flat piece
};

/// Where the bend lies, seen from the edge that was picked. Stored in documents.
enum class BendPosition {
    FromEdge,        // The sheet keeps its size and the bend starts at the edge
    MaterialInside,  // The outer side of the flange lies where the edge was
    MaterialOutside, // The inner side of the flange lies where the edge was
};

/// How much of the edge gets the flange. Stored in documents.
enum class FlangeWidth {
    Full,
    Centered, // `widthMm` in the middle of the edge
    Offsets,  // All but `startOffsetMm` and `endOffsetMm` at the ends
};

/// The hole where two bends meet at a corner of the sheet. Stored in documents.
enum class CornerRelief {
    None,
    Round,
    Square,
};

struct EdgeFoldSpec {
    std::vector<int> edges;       // Straight edges of the sheet
    std::vector<FoldStep> steps;  // At least one
    BendPosition position = BendPosition::FromEdge;
    bool flipped = false;         // Folds away from the side of the picked edge
    FlangeWidth width = FlangeWidth::Full;
    double widthMm = 0.0;
    double startOffsetMm = 0.0;
    double endOffsetMm = 0.0;
    BendReliefType relief = BendReliefType::Rectangular; // Where the sheet goes on beside the bend
    /// Half a relief in each corner of the sheet, as the first versions of SPARK3D cut them.
    bool cornerReliefs = false;
    CornerRelief cornerRelief = CornerRelief::None;
    double cornerSizeMm = 8.0; // The diameter of the hole, or its side
    double miterGapMm = 0.5; // Between two flanges that would run into each other at a corner
};

/// What a fold takes away from a body and what it adds. `removed` may be null.
struct EdgeFold {
    kernel::Shape removed;
    kernel::Shape added;
};

/// Where a fold goes, in the middle of its width, for the arrows that drag it.
struct FoldPath {
    kernel::Axis3 axis{};     // Of the first bend. The wall turns around it counter-clockwise
    kernel::Vec3 flat{};      // The way that the wall would go without a bend, of length one
    kernel::Vec3 way{};       // The way of the first flat piece, of length one
    kernel::Vec3 insideTip{}; // Its end, on the inside and on the outside of the bend
    kernel::Vec3 outsideTip{};
    kernel::Vec3 up{};        // Square to the sheet, to the side that it folds to
    kernel::Vec3 edgeStart{};
    kernel::Vec3 edgeEnd{};
};

enum class HemKind {
    Single,   // Folded back flat
    Teardrop, // Folded back until its end meets the sheet
    Rolled,   // Only rolled up
    Double,   // Folded back twice
    Rope,     // Rolled around a rope, then along the sheet
};

/// Where the material lies, seen along the section. Stored in documents.
enum class SheetSide {
    Left,
    Right,
    Middle, // Half on each side
};

struct ContourSpec {
    double thicknessMm = 2.0;
    double radiusMm = 2.0; // Inside, of the bends that take the place of sharp corners
    SheetSide side = SheetSide::Left;
    double widthMm = 50.0;  // At a right angle to the section
    bool symmetric = false; // Half of the width on each side of the section
    bool flipped = false;   // Against the normal of the plane
};

/// Where a fold line lies in the flat width of its bend. Stored in documents.
enum class FoldLine {
    Middle,
    Start,
    End,
};

struct LineFoldSpec {
    int face = -1;           // The flat face with the line
    kernel::Vec3 start{};    // Of the line
    kernel::Vec3 end{};
    double angleDeg = 90.0;
    double radiusMm = 2.0;   // Inside
    double kFactor = 0.44;
    FoldLine line = FoldLine::Middle;
    bool down = false;       // Folds away from the face
    bool otherSide = false;  // Moves the part on the right of the line instead of the left one
};

struct RipSpec {
    int face = -1; // Flat or round
    kernel::Plane3 plane{};
    std::vector<kernel::ProfileCurve> lines; // Where the cuts go, on `plane`
    double gapMm = 0.5;
};

/// How two walls meet at a corner. Stored in documents.
enum class CornerKind {
    Miter,
    FirstOverSecond,
    SecondOverFirst,
};

struct CornerSpec {
    int firstFace = -1; // The narrow side of each wall that looks at the corner
    int secondFace = -1;
    CornerKind kind = CornerKind::Miter;
    double gapMm = 0.5;
    double overlap = 1.0; // How much of the thickness of the lower wall the other one covers, from 0 to 1
};

/// How two sheets are joined that lie beside each other. Sheets at an angle always get one bend.
/// Stored in documents.
enum class JoinShape {
    RightAngles, // Two bends with a wall square to the sheets
    Slanted,     // Two bends of 45 degrees
    EdgeToEdge,  // A wall from one edge straight to the other
    FullRadius,  // One round bend of 180 degrees
};

struct JoinSpec {
    int firstEdge = -1;  // Of the first sheet
    int secondEdge = -1; // Of the second sheet, or of the same one
    double radiusMm = 2.0;
    JoinShape shape = JoinShape::RightAngles;
    BendReliefType relief = BendReliefType::Rectangular; // Where a sheet is cut back and goes on beside the bend
};

/// What a join takes away from each sheet and what it puts between them. Null for nothing.
struct SheetJoin {
    kernel::Shape removedFirst;
    kernel::Shape removedSecond;
    kernel::Shape added;
};

struct ConvertSpec {
    int baseFace = -1;
    double thicknessMm = 2.0;
    double radiusMm = 2.0;
    bool outwards = false;      // The sheet lies around the solid instead of inside it
    std::vector<int> bendEdges; // Empty chooses them, so that every face is joined to the base
    double gapMm = 0.5;         // At the edges that are cut open
};

/// A changed sheet and where its faces and edges went.
struct SheetEdit {
    kernel::Shape shape;
    kernel::TopologyHistory history;
};

/// The bends that lie flat in a sheet and can be folded again. Opaque outside of core/sheetmetal.
struct OpenBends;
using OpenBendsPtr = std::shared_ptr<const OpenBends>;

struct UnfoldEdit {
    SheetEdit sheet;
    OpenBendsPtr bends;
};

struct PunchSpec {
    int face = -1; // Flat
    std::vector<kernel::Vec3> places;
    kernel::Vec3 xDir{1.0, 0.0, 0.0}; // The length of the punch runs along it
    PunchKind kind = PunchKind::Round;
    double lengthMm = 10.0; // The diameter of a round punch
    double widthMm = 5.0;
    double heightMm = 2.0;  // Dimple only
    bool down = false;      // Dimple only
    double angleDeg = 0.0;  // Turns the punch, counter-clockwise seen from outside
    std::vector<kernel::ProfileCurve> outline; // Outline only. The origin comes to lie at each place
};

struct RollFlangeSpec {
    double thicknessMm = 2.0;
    double radiusMm = 2.0;
    SheetSide side = SheetSide::Left;
    kernel::Axis3 axis{};
    double angleDeg = 180.0;
};

struct LoftFlangeSpec {
    double thicknessMm = 2.0;
    double radiusMm = 2.0;
    int facets = 6;        // Flat pieces in a quarter turn of a round section
    double gapMm = 0.5;    // Of the open seam. Open sections have none
    bool outwards = false; // The sheet lies around the sections instead of inside them
};

} // namespace spark3d::sheetmetal
