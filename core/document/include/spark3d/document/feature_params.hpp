#pragma once

#include "spark3d/document/document_types.hpp"

#include <array>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// Names of the numeric feature parameters stored in FeatureNode::parameters.
/// Use these constants instead of string literals, so that a caller and the document cannot
/// silently disagree about a name.
namespace param {
inline constexpr char kDx[] = "dx";
inline constexpr char kDy[] = "dy";
inline constexpr char kDz[] = "dz";
inline constexpr char kFreeAxis[] = "freeAxis"; // 1 turns a body around `direction` instead of a standard axis
inline constexpr char kWidth[] = "width";
inline constexpr char kHeight[] = "height";
inline constexpr char kDistance[] = "distance";
inline constexpr char kRadius[] = "radius";
inline constexpr char kRadiusBottom[] = "radiusBottom";
inline constexpr char kRadiusTop[] = "radiusTop";
inline constexpr char kMajorRadius[] = "majorRadius";
inline constexpr char kMinorRadius[] = "minorRadius";
inline constexpr char kAngleRadians[] = "angleRadians";
inline constexpr char kAngleDeg[] = "angleDeg";
inline constexpr char kOffset[] = "offset";
/// How far a FittedSurface reaches, see kernel::FittedSurface, and how much further on every side
inline constexpr char kFromU[] = "fromU";
inline constexpr char kToU[] = "toU";
inline constexpr char kFromV[] = "fromV";
inline constexpr char kToV[] = "toV";
inline constexpr char kExtendBy[] = "extendBy";
inline constexpr char kPlaceU[] = "placeU"; // Of a sketch: moves its origin along its plane,
inline constexpr char kPlaceV[] = "placeV";
inline constexpr char kPlaceDeg[] = "placeDeg"; // and turns it there
inline constexpr char kThickness[] = "thickness";
inline constexpr char kDepth[] = "depth";
inline constexpr char kLength[] = "length";
inline constexpr char kRise[] = "rise";
inline constexpr char kPitch[] = "pitch";
inline constexpr char kDiameter[] = "diameter";
inline constexpr char kMatingDiameter[] = "matingDiameter"; // Of the second pulley
inline constexpr char kLinks[] = "links";                   // Draws every link or tooth of a chain or belt
inline constexpr char kRiseDeg[] = "riseDeg";               // Of a cam, with kHoldDeg in between
inline constexpr char kFallDeg[] = "fallDeg";
inline constexpr char kThroughAll[] = "throughAll";
inline constexpr char kHeadDiameter[] = "headDiameter";
inline constexpr char kHeadDepth[] = "headDepth";
inline constexpr char kHeadAngleDeg[] = "headAngleDeg";
inline constexpr char kOffsetU[] = "offsetU"; // Position on a face, from the center inside its outer border
inline constexpr char kOffsetV[] = "offsetV";
inline constexpr char kCount[] = "count";
inline constexpr char kCopyNumber[] = "copyNumber"; // Of a PatternFollow: which place the original has, from 1
inline constexpr char kCountX[] = "countX";
inline constexpr char kCountY[] = "countY";
inline constexpr char kSpacingX[] = "spacingX";
inline constexpr char kSpacingY[] = "spacingY";
inline constexpr char kBendRadius[] = "bendRadius";
inline constexpr char kKFactor[] = "kFactor";
inline constexpr char kGap[] = "gap";
/// How far a scan may be from its FreeSurface
inline constexpr char kLimit[] = "limit";
inline constexpr char kKind[] = "kind"; // Which variant of the feature: a HoleType, MateKind, ...
inline constexpr char kStandard[] = "standard";
inline constexpr char kPlane[] = "plane"; // A StandardPlane
inline constexpr char kAxis[] = "axis";   // A StandardAxis
inline constexpr char kSide[] = "side";   // An ExtrudeSide
inline constexpr char kDistance2[] = "distance2"; // Against the normal, for ExtrudeSide::TwoDistances
inline constexpr char kExtent[] = "extent";       // An ExtrudeExtent
inline constexpr char kTaperDeg[] = "taperDeg";   // Positive makes the shape narrower
inline constexpr char kPointAngleDeg[] = "pointAngleDeg"; // Drill tip. 0 is a flat bottom
inline constexpr char kParallel[] = "parallel";   // 1 keeps the direction of a swept profile
inline constexpr char kRuled[] = "ruled";         // 1 joins loft sections by straight pieces
inline constexpr char kSurface[] = "surface";     // 1 makes a surface from the lines of a sketch
inline constexpr char kOutline[] = "outline";     // 1 also undoes cuts at the outline of a surface
inline constexpr char kEach[] = "each";           // 1 puts every face on its own
inline constexpr char kTangent[] = "tangent";     // 1 lets a patch go on smoothly from its neighbors
/// Of a blend or a match: a kernel::Smoothness. The ones with a 2 are for the second side of a blend.
inline constexpr char kSmoothness[] = "smoothness";
inline constexpr char kSmoothness2[] = "smoothness2";
inline constexpr char kTension[] = "tension";
inline constexpr char kTension2[] = "tension2";
inline constexpr char kOtherSide2[] = "otherSide2";
/// Of a bridge curve: where it meets the lines, in % of their lengths. By itself it leaves past the
/// nearer end, and with `kOtherSide` and `kOtherSide2` the other way.
inline constexpr char kAtPercent[] = "atPercent";
inline constexpr char kAtPercent2[] = "atPercent2";
inline constexpr char kReachPercent[] = "reachPercent"; // How much of a matched surface may change
inline constexpr char kNearest[] = "nearest";           // 1 matches the nearest points and not the whole edge
/// Of a repair, which also closes gaps up to `kGap`. Edges shorter than `kSmallest` go away, and holes up
/// to `kHoleSize` across get a patch.
inline constexpr char kSmallest[] = "smallest";
inline constexpr char kHoleSize[] = "holeSize";
inline constexpr char kMergeFaces[] = "mergeFaces"; // 1 makes one face of those that go on into each other
inline constexpr char kLawStraight[] = "lawStraight"; // 1 goes in even steps between the rows of a sweep's table
/// Of ControlPoints: the size of the net, and a kernel::BorderHold.
inline constexpr char kPointsAcross[] = "pointsAcross";
inline constexpr char kPointsAlong[] = "pointsAlong";
inline constexpr char kBorders[] = "borders";
inline constexpr char kGrow[] = "grow";           // A RibDirection
inline constexpr char kWallSide[] = "wallSide";   // A kernel::WallSide. An extrusion with a thickness is a thin wall
inline constexpr char kStart[] = "start";         // An ExtrudeStart. With Offset, `kOffset` is the distance
inline constexpr char kTwistDeg[] = "twistDeg";   // Over the whole path
inline constexpr char kRails[] = "rails";         // How many of referenceFeatureIds, at their end, are guide rails
inline constexpr char kScaleToRail[] = "scaleToRail"; // 1 lets a swept profile grow with the distance to the rail
/// How strongly a loft leaves its ends at a right angle. 0 leaves them free, 1 is natural.
inline constexpr char kStartWeight[] = "startWeight";
inline constexpr char kEndWeight[] = "endWeight";
inline constexpr char kChord[] = "chord";               // 1 makes `kRadius` the width of the rounded face
inline constexpr char kMiddleRadius[] = "middleRadius"; // 0 is none
inline constexpr char kMiddleAt[] = "middleAt";         // In percent of the edge
inline constexpr char kSmooth[] = "smooth";             // 1 gives a rounding without a step in its curvature
inline constexpr char kAllRounds[] = "allRounds";       // 1 adds every edge of the body that points outwards
inline constexpr char kAllFillets[] = "allFillets";     // 1 adds every edge in a corner that goes inwards
/// Further edge sets of a Fillet with a radius of their own. Their edges are at the end of targetEdgeIds, in
/// this order, and the count says how many.
inline constexpr std::array<const char*, 3> kSetEdges{"set2Edges", "set3Edges", "set4Edges"};
inline constexpr std::array<const char*, 3> kSetRadius{"set2Radius", "set3Radius", "set4Radius"};
/// A full round in place of rounded edges. Its targetFaceIds are the faces of the first side, then this many
/// that go away, then `kSideFaces` on the other side.
inline constexpr char kMiddleFaces[] = "middleFaces";
inline constexpr char kSideFaces[] = "sideFaces";
inline constexpr char kAngle2Deg[] = "angle2Deg";       // Behind the parting plane of a Draft
inline constexpr char kFlipped[] = "flipped";     // 1 turns to the other side
inline constexpr char kRadius2[] = "radius2";     // At the end of an edge. 0 is the same radius
inline constexpr char kAxis2[] = "axis2";         // A StandardAxis for the second direction
inline constexpr char kSpacing[] = "spacing";     // 0 spreads copies over the whole path
inline constexpr char kKeep[] = "keep";           // A KeepSide
inline constexpr char kKeepTools[] = "keepTools"; // 1 keeps the bodies that were combined
inline constexpr char kFactor[] = "factor";
inline constexpr char kTurns[] = "turns";
inline constexpr char kLeftHanded[] = "leftHanded";
inline constexpr char kModeled[] = "modeled"; // 1 cuts a thread into the body, 0 only notes it
inline constexpr char kTapped[] = "tapped"; // 1 makes a hole for a screw thread, whose size is `kDiameter`
inline constexpr char kThreadDepth[] = "threadDepth"; // 0 threads the whole hole
inline constexpr char kThreadClass[] = "threadClass"; // The place in generators::ThreadClasses
inline constexpr char kTaperThread[] = "taperThread"; // 1 makes the thread of a hole a pipe thread with a taper
inline constexpr char kScrew[] = "screw"; // The diameter of the screw that a hole is for. 0 for any other hole
inline constexpr char kFastener[] = "fastener"; // A generators::HoleFastener, or -1 for a screw without a seat
inline constexpr char kFit[] = "fit"; // A generators::HoleFit
inline constexpr char kEdgeDistance1[] = "edgeDistance1"; // From the first and second edge that place a hole
inline constexpr char kEdgeDistance2[] = "edgeDistance2";
inline constexpr char kPartLength[] = "partLength"; // Of an edge. 0 is all of it
inline constexpr char kPartStart[] = "partStart";
inline constexpr char kPartFromEnd[] = "partFromEnd"; // 1 counts from the other end
inline constexpr char kThickness2[] = "thickness2"; // Of the walls on the outside, when a shell goes to both sides
/// The last faces of `targetFaceIds` that are not open, but have a wall of their own thickness
inline constexpr char kOtherWalls[] = "otherWalls";
inline constexpr char kOtherThickness[] = "otherThickness";
inline constexpr char kTotal[] = "total"; // 1 makes a spacing the distance from the first copy to the last
inline constexpr char kTotal2[] = "total2"; // For the second direction
inline constexpr char kBothSides[] = "bothSides"; // 1 puts the copies to both sides of the original
inline constexpr char kBothSides2[] = "bothSides2";
inline constexpr char kMethod[] = "method"; // A CoilMethod or a BendMethod
inline constexpr char kStartFade[] = "startFade"; // Degrees over which the rise of a coil fades out
inline constexpr char kStartFlat[] = "startFlat"; // Degrees that it then goes on without any
inline constexpr char kEndFade[] = "endFade";
inline constexpr char kEndFlat[] = "endFlat";
inline constexpr char kRule[] = "rule"; // A FilletRule
inline constexpr char kWhich[] = "which"; // A FilletedBends
inline constexpr char kAlong[] = "along"; // Only straight edges along X, Y or Z, counted from 1. 0 takes all
inline constexpr char kCentered[] = "centered"; // 1 puts the line in the middle of the bend
inline constexpr char kArcLength[] = "arcLength";
inline constexpr char kColor[] = "color"; // 0xRRGGBB
inline constexpr char kOpacity[] = "opacity"; // Of a Decal, in percent
inline constexpr char kRibSketches[] = "ribSketches"; // How many of the sketches of a Grill are for ribs
inline constexpr char kSparSketches[] = "sparSketches";
inline constexpr char kIslandSketches[] = "islandSketches";
inline constexpr char kHeight2[] = "height2"; // Of the spars
inline constexpr char kOffset2[] = "offset2";
inline constexpr char kFrameWidth[] = "frameWidth"; // Around the opening of a grill
inline constexpr char kFrameHeight[] = "frameHeight";
inline constexpr char kEngrave[] = "engrave"; // 1 sinks a profile into the face, 0 raises it
inline constexpr char kAxisLine[] = "axisLine"; // A line of the sketch, or kSketchAxisU or V
inline constexpr char kPosition[] = "position"; // A sheetmetal::BendPosition, or a PlaceOnEdge of a WorkPoint
inline constexpr char kHeightFrom[] = "heightFrom"; // A sheetmetal::HeightFrom
inline constexpr char kHeightExtent[] = "heightExtent"; // 1 ends a flange at the face `toolFaceId`
inline constexpr char kUpright[] = "upright"; // 1 measures the height of a flange square to the sheet
inline constexpr char kStartOffset[] = "startOffset"; // From the ends of an edge
inline constexpr char kEndOffset[] = "endOffset";
inline constexpr char kRelief[] = "relief"; // A sheetmetal::BendReliefType
inline constexpr char kReliefWidth[] = "reliefWidth";
inline constexpr char kReliefDepth[] = "reliefDepth";
inline constexpr char kMiterGap[] = "miterGap";
inline constexpr char kCornerRelief[] = "cornerRelief"; // A sheetmetal::CornerRelief
inline constexpr char kCornerSize[] = "cornerSize";
inline constexpr char kOverlap[] = "overlap"; // How much of the thickness one wall covers of another, up to 1
inline constexpr char kAcrossBends[] = "acrossBends"; // 1 cuts the flat pattern, so that a cut goes over the bends
inline constexpr char kSymmetric[] = "symmetric"; // 1 goes half to each side of the sketch
inline constexpr char kOtherSide[] = "otherSide"; // 1 moves the part on the other side of a fold line
inline constexpr char kGrounded[] = "grounded"; // 1 keeps a component where it is

// Generated parts
inline constexpr char kTurnDeg[] = "turnDeg"; // Around the part's own axis
inline constexpr char kModule[] = "module";
inline constexpr char kTeeth[] = "teeth";
inline constexpr char kTeeth2[] = "teeth2"; // Of the second gear
inline constexpr char kPressureAngleDeg[] = "pressureAngleDeg";
inline constexpr char kHelixAngleDeg[] = "helixAngleDeg";
inline constexpr char kShift[] = "shift";
inline constexpr char kShift2[] = "shift2";
inline constexpr char kBacklash[] = "backlash";
inline constexpr char kShaftAngleDeg[] = "shaftAngleDeg";
inline constexpr char kWormDiameter[] = "wormDiameter";
inline constexpr char kRim[] = "rim";
inline constexpr char kMake[] = "make"; // A GearsMade
inline constexpr char kBore[] = "bore";
inline constexpr char kHubDiameter[] = "hubDiameter";
inline constexpr char kHubLength[] = "hubLength";
inline constexpr char kKeyway[] = "keyway";
inline constexpr char kBore2[] = "bore2";
inline constexpr char kHubDiameter2[] = "hubDiameter2";
inline constexpr char kHubLength2[] = "hubLength2";
inline constexpr char kKeyway2[] = "keyway2";
inline constexpr char kChamfer[] = "chamfer";
inline constexpr char kFillet[] = "fillet";
inline constexpr char kKeys[] = "keys"; // 1 also makes the keys that lie in the keyways
/// The sections of a shaft. `kCount` says how many of them are used.
inline constexpr int kMostSections = 10;
inline constexpr const char* kSectionDiameter[kMostSections] = {
    "diameter1", "diameter2", "diameter3", "diameter4", "diameter5",
    "diameter6", "diameter7", "diameter8", "diameter9", "diameter10"};
inline constexpr const char* kSectionEndDiameter[kMostSections] = {
    "endDiameter1", "endDiameter2", "endDiameter3", "endDiameter4", "endDiameter5",
    "endDiameter6", "endDiameter7", "endDiameter8", "endDiameter9", "endDiameter10"};
inline constexpr const char* kSectionLength[kMostSections] = {
    "length1", "length2", "length3", "length4", "length5", "length6", "length7", "length8", "length9", "length10"};
inline constexpr const char* kSectionKey[kMostSections] = {
    "key1", "key2", "key3", "key4", "key5", "key6", "key7", "key8", "key9", "key10"};
inline constexpr char kEnds[] = "ends"; // A generators::SpringEnds
inline constexpr char kMaterial[] = "material"; // A generators::SpringMaterial
inline constexpr char kWire[] = "wire";
inline constexpr char kOuterDiameter[] = "outerDiameter";
inline constexpr char kInnerDiameter[] = "innerDiameter";
inline constexpr char kLegLength[] = "legLength";
inline constexpr char kEnd[] = "end"; // A BoltEnd
inline constexpr char kHeadWasher[] = "headWasher";
inline constexpr char kNutWasher[] = "nutWasher";
inline constexpr char kGrade[] = "grade"; // A generators::BoltClass
inline constexpr char kEngagement[] = "engagement"; // Of the thread in the last body. 0 follows the size

// Frames. `kKind` is the generators::ProfileFamily of a Frame, and `kSize` the place in its list.
inline constexpr char kSize[] = "size";
inline constexpr char kCorner[] = "corner"; // A generators::FrameCorner
inline constexpr char kAlignU[] = "alignU"; // -1, 0 or 1
inline constexpr char kAlignV[] = "alignV";
inline constexpr char kMargin[] = "margin";
inline constexpr char kShorten[] = "shorten"; // 1 takes the thickness of an EndCap off the member
inline constexpr char kLeg[] = "leg";         // Of a Gusset or a weld, along each of its faces
inline constexpr char kLeg2[] = "leg2";     // In a weld, 0 takes the first one
inline constexpr char kNotch[] = "notch"; // Cut off the inner corner, for the weld

// Pipes and cable harnesses. `kKind` is the PipeKind of a Pipe, and `kSize` the place in its list.
inline constexpr char kFlanges[] = "flanges"; // 1 puts flanges on the open ends
inline constexpr char kPipeEnd[] = "pipeEnd"; // A PipeEnd, when there are no flanges
inline constexpr char kEndSize[] = "endSize"; // Of the reducers, a place in the list
inline constexpr char kBranchSize[] = "branchSize"; // 0 is the size of the main pipe, 1 the first in the list
inline constexpr char kTees[] = "tees";             // 1 puts tees where branches leave
inline constexpr char kShortElbows[] = "shortElbows";
/// The level pipes fall this much, in %. `kAxis` points up, and with `kFlipped` everything drains to
/// the first place, or the start of the main line, instead of the last.
inline constexpr char kSlope[] = "slope";
inline constexpr char kSleeves[] = "sleeves"; // 1 crimps sleeves around the ends of a hose. Its `kRadius` is the least
inline constexpr char kSlack[] = "slack";
/// Of a route between the places in targetFaceIds, which can lie on different bodies.
inline constexpr char kRouteStyle[] = "routeStyle";   // A generators::RouteStyle
inline constexpr char kStraightEnd[] = "straightEnd"; // Straight length before the first bend. 0 finds one
inline constexpr char kInsertion[] = "insertion";     // How far the ends reach into the places
/// The wires of a harness. `kCount` says how many of them are used. Ends count from 0, in the
/// order of generators::HarnessEnds.
inline constexpr int kMostWires = 24;
inline constexpr const char* kWireFrom[kMostWires] = {
    "wireFrom1", "wireFrom2", "wireFrom3", "wireFrom4", "wireFrom5", "wireFrom6", "wireFrom7", "wireFrom8",
    "wireFrom9", "wireFrom10", "wireFrom11", "wireFrom12", "wireFrom13", "wireFrom14", "wireFrom15",
    "wireFrom16", "wireFrom17", "wireFrom18", "wireFrom19", "wireFrom20", "wireFrom21", "wireFrom22",
    "wireFrom23", "wireFrom24"};
inline constexpr const char* kWireTo[kMostWires] = {
    "wireTo1", "wireTo2", "wireTo3", "wireTo4", "wireTo5", "wireTo6", "wireTo7", "wireTo8", "wireTo9",
    "wireTo10", "wireTo11", "wireTo12", "wireTo13", "wireTo14", "wireTo15", "wireTo16", "wireTo17",
    "wireTo18", "wireTo19", "wireTo20", "wireTo21", "wireTo22", "wireTo23", "wireTo24"};
inline constexpr const char* kWireArea[kMostWires] = {
    "wireArea1", "wireArea2", "wireArea3", "wireArea4", "wireArea5", "wireArea6", "wireArea7", "wireArea8",
    "wireArea9", "wireArea10", "wireArea11", "wireArea12", "wireArea13", "wireArea14", "wireArea15",
    "wireArea16", "wireArea17", "wireArea18", "wireArea19", "wireArea20", "wireArea21", "wireArea22",
    "wireArea23", "wireArea24"};

/// The generators::ConnectorKind at each end of the route. `kPitch` is that of their contacts.
inline constexpr int kMostConnectors = 12;
inline constexpr const char* kConnector[kMostConnectors] = {
    "connector1", "connector2", "connector3", "connector4",  "connector5",  "connector6",
    "connector7", "connector8", "connector9", "connector10", "connector11", "connector12"};

// Mold halves. `kAxis` and `kFlipped` say which way the cavity half opens.
inline constexpr char kSideMargin[] = "sideMargin";
inline constexpr char kCavityMargin[] = "cavityMargin";
inline constexpr char kCoreMargin[] = "coreMargin";
inline constexpr char kShrinkage[] = "shrinkage"; // In percent
inline constexpr char kWallsToCore[] = "wallsToCore";
inline constexpr char kOpening[] = "opening"; // How far the halves are drawn apart
inline constexpr char kSlideMargin[] = "slideMargin"; // Around the openings in `targetFaceIds`
inline constexpr char kRunnerDiameter[] = "runnerDiameter"; // Of the runner along the sketches in `referenceFeatureIds`
inline constexpr char kGateDiameter[] = "gateDiameter";
inline constexpr char kGateLength[] = "gateLength";
inline constexpr char kNozzle[] = "nozzle";
/// Several cavities: `kCountX` columns and `kCountY` rows of parts.
inline constexpr char kColumnGap[] = "columnGap";
inline constexpr char kRowGap[] = "rowGap";
inline constexpr char kTurned[] = "turned"; // 1 turns every second column around
/// Bores for cooling. `kAxis` is the way the mold opens, and with `kFlipped` the part lies on its
/// lower side. `kAxis2` is the way of the bores.
inline constexpr char kWall[] = "wall";       // Steel between a bore and the part
inline constexpr char kFitting[] = "fitting"; // A CoolingFitting
/// Ejector pins. `kAxis` is the way the mold opens, and with `kFlipped` the cavity half opens downwards.
inline constexpr char kBehind[] = "behind"; // How far they stand out behind the core
inline constexpr char kGuide[] = "guide";   // Length of the close fit
inline constexpr char kClearance[] = "clearance";
/// Of CutParts without a sketch: how many of `toolBodyIds`, the last ones, do the cutting and stay as they are.
/// `kClearance` is the space around them.
inline constexpr char kCuttingParts[] = "cuttingParts";
inline constexpr char kAsBuilt[] = "asBuilt";   // 1 joins the parts where they are. Only toolBody has a face
inline constexpr char kDriven[] = "driven";     // 1 holds a joint at its offset and angle
inline constexpr char kSlideLimited[] = "slideLimited"; // 1 keeps a joint between slideMin and slideMax
inline constexpr char kSlideMin[] = "slideMin";
inline constexpr char kSlideMax[] = "slideMax";
inline constexpr char kFirstCount[] = "firstCount"; // Teeth of the gear at the first joint
inline constexpr char kSecondCount[] = "secondCount";
inline constexpr char kTurnLimited[] = "turnLimited"; // The same for its angle, in degrees
inline constexpr char kTurnMin[] = "turnMin";
inline constexpr char kTurnMax[] = "turnMax";
// Rocket parts
inline constexpr char kShapeParameter[] = "shapeParameter"; // As in rocketry::BodySection
inline constexpr char kShoulderLength[] = "shoulderLength"; // Of a nose, or in front of a transition
inline constexpr char kShoulderLength2[] = "shoulderLength2"; // Behind a transition
inline constexpr char kFitWall[] = "fitWall"; // Wall of the tubes that the shoulders slide into
inline constexpr char kDiameterEnd[] = "diameterEnd";
inline constexpr char kMass[] = "mass"; // In grams. 0 takes the weight of the material
inline constexpr char kRootChord[] = "rootChord";
inline constexpr char kTipChord[] = "tipChord";
inline constexpr char kSweep[] = "sweep"; // From the front of the root back to the front of the tip
inline constexpr char kSpan[] = "span";
inline constexpr char kEdge[] = "edge"; // A rocketry::FinCrossSection
inline constexpr char kRingThickness[] = "ringThickness";
inline constexpr char kDensity[] = "density"; // In kg/m³. 0 takes that of the material
inline constexpr char kRingMaterial[] = "ringMaterial";
inline constexpr char kNewStage[] = "newStage"; // 1 when this tube and all behind it drop off in flight
inline constexpr char kStaysOn[] = "staysOn"; // 1 when the rockets beside the rocket are pods that never drop off
inline constexpr char kMotorTubes[] = "motorTubes"; // Equal tubes side by side, 1 to 7
inline constexpr char kOverhang[] = "overhang"; // How far the motor sticks out of its mount
inline constexpr char kCanopy[] = "canopy"; // Diameter of an open parachute
inline constexpr char kDragCoefficient[] = "dragCoefficient";
inline constexpr char kBaseThickness[] = "baseThickness"; // Of a rail button, at the tube
inline constexpr char kRimThickness[] = "rimThickness";   // Of a rail button, outside
inline constexpr char kOpensAt[] = "opensAt"; // A rocketry::ParachuteOpening
inline constexpr char kOpenHeight[] = "openHeight"; // In meters above the launch site, where a parachute opens on the way down
inline constexpr char kOpenDelay[] = "openDelay"; // Seconds

// Plastic parts. The `kDiameter` and `kBore` of a Boss are for the screw head, `kDiameterEnd`, `kBore2`
// and `kDepth` for its thread. `kCount`, `kThickness`, `kLength` and `kStartOffset` are for its ribs.
inline constexpr char kSeat[] = "seat";       // A kernel::ScrewSeat
inline constexpr char kCollar[] = "collar";   // Height of the ring that centers one boss in the other. 0 is none
inline constexpr char kReach[] = "reach";     // Of an arm, from the parting plane to where it holds
inline constexpr char kLanding[] = "landing"; // The flat top of a hook, which is `kDepth` high
inline constexpr char kEntryDeg[] = "entryDeg";
inline constexpr char kHoldDeg[] = "holdDeg"; // 90 never opens by itself
inline constexpr char kClosed[] = "closed";       // 1 covers the cut of a mesh
inline constexpr char kDetail[] = "detail";       // Size of the triangles or largest error. 0 finds one
inline constexpr char kKeepEdges[] = "keepEdges"; // 1 keeps the sharp edges of a mesh
inline constexpr char kPattern[] = "pattern";     // A meshedit::TexturePattern
inline constexpr char kShare[] = "share";         // How much of its spacing a bump of a texture takes, up to 1
inline constexpr char kShare2[] = "share2";       // The same at the other end
inline constexpr char kSpread[] = "spread";       // A meshedit::LatticeSpread, or how late the size of a FacePattern changes
inline constexpr char kOpenFaces[] = "openFaces"; // How many of targetFaceIds, at their end, get no skin
inline constexpr char kGrowth[] = "growth";       // A kernel::PatternGrowth
inline constexpr char kMakes[] = "makes";         // A kernel::PatternResult
inline constexpr char kCutObjects[] = "cutObjects"; // 1 also places objects that the border of the face cuts
inline constexpr char kPasses[] = "passes";       // How often a mesh is smoothed
inline constexpr char kOutside[] = "outside"; // 1 puts a Lip without edges along the outside of its rim
inline constexpr char kHollow[] = "hollow";
// Which faces an EditFaces changes besides the chosen ones.
inline constexpr char kFollowPlane[] = "followPlane";   // 1 takes faces in the same plane
inline constexpr char kFollowAxis[] = "followAxis";     // 1 takes round faces around the same axis
inline constexpr char kFollowParallel[] = "followParallel"; // 1 takes parallel faces
inline constexpr char kFollowSize[] = "followSize";     // 1 takes round faces with the same radius
inline constexpr char kFollowSmooth[] = "followSmooth"; // 1 takes faces that go on without a corner
inline constexpr char kMirrored[] = "mirrored";         // 1 to 3 change the mirror images in X, Y or Z the other way

// A GlueJoint. `kThickness` is the thickness of the layer.
inline constexpr char kShearStrength[] = "shearStrength"; // In MPa. 0 is not known
inline constexpr char kSurplus[] = "surplus";             // Of glue, in %

// A Weld. `kDepth`, `kAngleDeg` and the values of the root are those of a groove, `kWidth` and `kHeight` of a bead on
// top of the parts, `kThickness` of a layer. `kPitch` and `kCount` are for its pieces, and `kCorner` is a kernel::WeldCorner.
inline constexpr char kThroat[] = "throat"; // 1 makes `kLeg` the throat of the weld
inline constexpr char kBulge[] = "bulge";   // How far its face stands out
inline constexpr char kMostGap[] = "mostGap";
inline constexpr char kAllAround[] = "allAround";
inline constexpr char kPieceLength[] = "pieceLength"; // 0 welds all along
inline constexpr char kStaggered[] = "staggered";
inline constexpr char kRootGap[] = "rootGap";
inline constexpr char kRootFace[] = "rootFace";
inline constexpr char kRootRadius[] = "rootRadius";
inline constexpr char kSymbol[] = "symbol"; // 0 hides the weld symbol until the user moves or shows it
inline constexpr char kCutsParts[] = "cutsParts"; // 0 leaves the parts as they are

inline constexpr char kClearAbove[] = "clearAbove"; // 1 takes away what the body has over a Rest

// Curves in space.
inline constexpr char kHelixBy[] = "helixBy";       // A HelixBy
inline constexpr char kProjection[] = "projection"; // A kernel::CurveProjection
inline constexpr char kCrossing[] = "crossing";     // A CrossingOf

// Mold bases. A width of 0 takes the smallest common size that fits.
inline constexpr char kClampPlate[] = "clampPlate";
inline constexpr char kSupportPlate[] = "supportPlate";
inline constexpr char kRetainerPlate[] = "retainerPlate";
inline constexpr char kEjectorPlate[] = "ejectorPlate";
inline constexpr char kStroke[] = "stroke";
inline constexpr char kLocatingRing[] = "locatingRing";

} // namespace param

/// Every parameter name that `type` reads. A name outside this list has no effect on the feature.
[[nodiscard]] const std::vector<std::string_view>& AllowedParameters(FeatureType type);

/// What a feature does to the list of bodies.
enum class BodyEffect {
    None,     // Adds nothing to see, such as a work plane
    Changes,  // Changes its target body
    Creates,  // Creates a body, or replaces its target body when it has one
    AddsNew,  // Always creates a body, even when it starts from a target body
};
[[nodiscard]] BodyEffect BodyEffectOf(FeatureType type);

/// A Constraint that links joints, such as gears, and has no bodies of its own.
[[nodiscard]] bool IsLinkOfJoints(const FeatureNode& feature);
/// A Constraint for any number of parts, which are its tool bodies: a rigid group or a contact set.
[[nodiscard]] bool IsSetOfParts(const FeatureNode& feature);

/// What a Constraint has in place of a face ID when it holds on to a joint origin. `ofPart` is for
/// one that is in the file of the placed part, where it has this feature ID.
[[nodiscard]] std::string JointOriginId(const std::string& bodyId, const std::string& featureId, bool ofPart = false);

/// The axis that the "axisLine" parameter names: an axis or a line of the sketch.
[[nodiscard]] kernel::Result<kernel::Axis3> SketchAxis(const FeatureNode& f, const FeatureNode& sketch);

[[nodiscard]] bool IsKnownParameter(FeatureType type, std::string_view name);

} // namespace spark3d::document
