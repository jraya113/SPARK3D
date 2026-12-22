#pragma once

#include "spark3d/document/document_types.hpp"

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
inline constexpr char kThickness[] = "thickness";
inline constexpr char kDepth[] = "depth";
inline constexpr char kLength[] = "length";
inline constexpr char kRise[] = "rise";
inline constexpr char kPitch[] = "pitch";
inline constexpr char kDiameter[] = "diameter";
inline constexpr char kThroughAll[] = "throughAll";
inline constexpr char kHeadDiameter[] = "headDiameter";
inline constexpr char kHeadDepth[] = "headDepth";
inline constexpr char kHeadAngleDeg[] = "headAngleDeg";
inline constexpr char kOffsetU[] = "offsetU"; // Position on a face, from its center
inline constexpr char kOffsetV[] = "offsetV";
inline constexpr char kCount[] = "count";
inline constexpr char kCountX[] = "countX";
inline constexpr char kCountY[] = "countY";
inline constexpr char kSpacingX[] = "spacingX";
inline constexpr char kSpacingY[] = "spacingY";
inline constexpr char kBendRadius[] = "bendRadius";
inline constexpr char kKFactor[] = "kFactor";
inline constexpr char kGap[] = "gap";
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
inline constexpr char kTangent[] = "tangent";     // 1 lets a patch go on smoothly from its neighbors
inline constexpr char kGrow[] = "grow";           // A RibDirection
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
inline constexpr char kEngrave[] = "engrave"; // 1 sinks a profile into the face, 0 raises it
inline constexpr char kAxisLine[] = "axisLine"; // A line of the sketch, or kSketchAxisU or V
inline constexpr char kPosition[] = "position"; // A sheetmetal::BendPosition
inline constexpr char kStartOffset[] = "startOffset"; // From the ends of an edge
inline constexpr char kEndOffset[] = "endOffset";
inline constexpr char kRelief[] = "relief"; // A sheetmetal::BendReliefType
inline constexpr char kReliefWidth[] = "reliefWidth";
inline constexpr char kReliefDepth[] = "reliefDepth";
inline constexpr char kMiterGap[] = "miterGap";
inline constexpr char kSymmetric[] = "symmetric"; // 1 goes half to each side of the sketch
inline constexpr char kOtherSide[] = "otherSide"; // 1 moves the part on the other side of a fold line
inline constexpr char kGrounded[] = "grounded"; // 1 keeps a component where it is
inline constexpr char kDriven[] = "driven";     // 1 holds a joint at its offset and angle
inline constexpr char kSlideLimited[] = "slideLimited"; // 1 keeps a joint between slideMin and slideMax
inline constexpr char kSlideMin[] = "slideMin";
inline constexpr char kSlideMax[] = "slideMax";
inline constexpr char kTurnLimited[] = "turnLimited"; // The same for its angle, in degrees
inline constexpr char kTurnMin[] = "turnMin";
inline constexpr char kTurnMax[] = "turnMax";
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

[[nodiscard]] bool IsKnownParameter(FeatureType type, std::string_view name);

} // namespace spark3d::document
