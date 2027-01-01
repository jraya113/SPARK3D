#include "spark3d/document/feature_params.hpp"

#include "print_features.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::document {

namespace {

/// Adds the names that say where a generated part stands.
std::vector<std::string_view> Placed(std::vector<std::string_view> names) {
    names.insert(names.end(), {param::kAxis, param::kOffset, param::kOffsetU, param::kOffsetV, param::kTurnDeg,
                               param::kFlipped});
    return names;
}

} // namespace

const std::vector<std::string_view>& AllowedParameters(FeatureType type) {
    using Names = std::vector<std::string_view>;
    static const Names kNone;

    switch (type) {
    case FeatureType::Box:
    case FeatureType::MoveFace: {
        static const Names kNames{param::kDx, param::kDy, param::kDz};
        return kNames;
    }
    case FeatureType::Cylinder: {
        static const Names kNames{param::kRadius, param::kHeight};
        return kNames;
    }
    case FeatureType::Fillet: {
        static const Names kNames{param::kRadius, param::kRadius2, param::kFlipped, param::kChord,
                                  param::kMiddleRadius, param::kMiddleAt, param::kSmooth, param::kAllRounds,
                                  param::kAllFillets, param::kSetEdges[0], param::kSetEdges[1], param::kSetEdges[2],
                                  param::kSetRadius[0], param::kSetRadius[1], param::kSetRadius[2],
                                  param::kMiddleFaces, param::kSideFaces};
        return kNames;
    }
    case FeatureType::Sphere: {
        static const Names kNames{param::kRadius};
        return kNames;
    }
    case FeatureType::Cone:
    case FeatureType::LoftCircles: {
        static const Names kNames{param::kRadiusBottom, param::kRadiusTop, param::kHeight};
        return kNames;
    }
    case FeatureType::Torus: {
        static const Names kNames{param::kMajorRadius, param::kMinorRadius};
        return kNames;
    }
    case FeatureType::ExtrudeRect: {
        static const Names kNames{param::kWidth, param::kHeight, param::kDistance};
        return kNames;
    }
    case FeatureType::ExtrudeCircle: {
        static const Names kNames{param::kRadius, param::kDistance};
        return kNames;
    }
    case FeatureType::Chamfer: {
        static const Names kNames{param::kDistance,   param::kDistance2, param::kAngleDeg,   param::kFlipped,
                                  param::kPartLength, param::kPartStart, param::kPartFromEnd};
        return kNames;
    }
    case FeatureType::ExtrudePolygon: {
        static const Names kNames{param::kDistance};
        return kNames;
    }
    case FeatureType::RevolveRect: {
        static const Names kNames{param::kWidth, param::kHeight, param::kAngleRadians};
        return kNames;
    }
    case FeatureType::PushPullFace:
    case FeatureType::OffsetFace: {
        static const Names kNames{param::kOffset};
        return kNames;
    }
    case FeatureType::Shell: {
        static const Names kNames{param::kThickness, param::kThickness2, param::kOtherWalls, param::kOtherThickness};
        return kNames;
    }
    case FeatureType::RotateFace: {
        static const Names kNames{param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Hole: {
        static const Names kNames{param::kKind, param::kDiameter, param::kDepth, param::kThroughAll,
                                  param::kHeadDiameter, param::kHeadDepth, param::kHeadAngleDeg,
                                  param::kOffsetU, param::kOffsetV, param::kPointAngleDeg,
                                  param::kFlipped, param::kTapped, param::kPitch,
                                  param::kThreadDepth, param::kModeled, param::kLeftHanded,
                                  param::kThreadClass, param::kTaperThread, param::kScrew,
                                  param::kFastener, param::kFit, param::kEdgeDistance1,
                                  param::kEdgeDistance2, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Thread: {
        static const Names kNames{param::kStandard, param::kPitch, param::kLength,
                                  param::kModeled, param::kLeftHanded, param::kFlipped,
                                  param::kDiameter, param::kThreadClass};
        return kNames;
    }
    case FeatureType::Rib: {
        static const Names kNames{param::kLength, param::kThickness, param::kDepth, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Draft: {
        static const Names kNames{param::kAngleDeg, param::kAxis, param::kKind, param::kPlane,
                                  param::kOffset, param::kAngle2Deg, param::kFlipped};
        return kNames;
    }
    case FeatureType::AlignBody: {
        static const Names kNames{param::kOffset, param::kAngleDeg, param::kFlipped};
        return kNames;
    }
    case FeatureType::Boss: {
        static const Names kNames{param::kKind, param::kFlipped, param::kOffset, param::kDiameter, param::kBore,
                                  param::kSeat, param::kHeadDiameter, param::kHeadDepth, param::kDiameterEnd,
                                  param::kBore2, param::kDepth, param::kTaperDeg, param::kFillet, param::kCollar,
                                  param::kClearance, param::kCount, param::kThickness, param::kLength,
                                  param::kStartOffset, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::SnapFit: {
        static const Names kNames{param::kKind, param::kFlipped, param::kOffset, param::kParallel, param::kAngleDeg,
                                  param::kWidth, param::kThickness, param::kReach, param::kDepth, param::kLanding,
                                  param::kEntryDeg, param::kHoldDeg, param::kClearance, param::kFillet};
        return kNames;
    }
    case FeatureType::Lip: {
        static const Names kNames{param::kKind, param::kOutside, param::kWidth, param::kHeight, param::kTaperDeg, param::kClearance};
        return kNames;
    }
    case FeatureType::MoldedPart: {
        static const Names kNames{param::kThickness};
        return kNames;
    }
    case FeatureType::MoldedElement: {
        static const Names kNames{param::kKind, param::kExtent, param::kDistance, param::kFlipped, param::kThickness,
                                  param::kTaperDeg, param::kKeepTools};
        return kNames;
    }
    case FeatureType::Rest: {
        static const Names kNames{param::kFlipped, param::kOffset, param::kThickness, param::kTaperDeg,
                                  param::kHollow, param::kClearAbove};
        return kNames;
    }
    case FeatureType::Slot: {
        static const Names kNames{param::kKind, param::kWidth, param::kDepth, param::kThroughAll, param::kHeadDiameter,
                                  param::kHeadDepth, param::kFlipped, param::kLength, param::kTurnDeg,
                                  param::kOffsetU, param::kOffsetV};
        return kNames;
    }
    case FeatureType::Grill: {
        static const Names kNames{param::kFlipped, param::kRibSketches, param::kSparSketches, param::kIslandSketches,
                                  param::kThickness, param::kHeight, param::kOffset, param::kThickness2,
                                  param::kHeight2, param::kOffset2, param::kFrameWidth, param::kFrameHeight};
        return kNames;
    }
    case FeatureType::RuleFillet: {
        static const Names kNames{param::kRadius, param::kRule, param::kWhich, param::kAlong};
        return kNames;
    }
    case FeatureType::Sculpt: {
        static const Names kNames{param::kFlipped};
        return kNames;
    }
    case FeatureType::CopyObject: {
        static const Names kNames{param::kSurface};
        return kNames;
    }
    case FeatureType::BendPart: {
        static const Names kNames{param::kMethod, param::kRadius, param::kAngleDeg, param::kArcLength,
                                  param::kAxisLine, param::kFlipped, param::kOtherSide, param::kCentered};
        return kNames;
    }
    case FeatureType::Unwrap: {
        static const Names kNames{param::kOffset};
        return kNames;
    }
    case FeatureType::CompositeLayup: {
        static const Names kNames{param::kAxis, param::kFlipped};
        return kNames;
    }
    case FeatureType::EditFaces: {
        static const Names kNames{param::kKind, param::kOffset, param::kDx, param::kDy, param::kDz,
                                  param::kAngleDeg, param::kAxis, param::kDiameter, param::kCount,
                                  param::kFollowPlane, param::kFollowAxis, param::kFollowParallel, param::kFollowSize, param::kFollowSmooth,
                                  param::kMirrored};
        return kNames;
    }
    case FeatureType::Weld: {
        static const Names kNames{param::kKind, param::kLeg, param::kLeg2, param::kThroat, param::kBulge, param::kCorner, param::kMostGap,
                                  param::kAllAround, param::kBothSides, param::kPieceLength, param::kPitch, param::kCount, param::kStaggered,
                                  param::kDepth, param::kAngleDeg, param::kRootGap, param::kRootFace, param::kRootRadius, param::kCutsParts,
                                  param::kWidth, param::kHeight, param::kThickness, param::kSymbol};
        return kNames;
    }
    case FeatureType::GlueJoint: {
        static const Names kNames{param::kThickness, param::kShearStrength, param::kSurplus};
        return kNames;
    }
    case FeatureType::Finish: {
        static const Names kNames{param::kKind, param::kThickness, param::kColor};
        return kNames;
    }
    case FeatureType::Decal: {
        static const Names kNames{param::kWidth, param::kOffsetU, param::kOffsetV, param::kTurnDeg, param::kFlipped, param::kOpacity};
        return kNames;
    }
    case FeatureType::Sketch3D: {
        static const Names kNames{param::kKind, param::kHelixBy, param::kRadius, param::kPitch, param::kTurns,
                                  param::kHeight, param::kTaperDeg, param::kAngleDeg, param::kOffset,
                                  param::kLeftHanded, param::kFlipped, param::kAxis, param::kProjection,
                                  param::kCrossing, param::kPlane, param::kSmoothness, param::kSmoothness2,
                                  param::kTension, param::kTension2, param::kAtPercent, param::kAtPercent2,
                                  param::kOtherSide, param::kOtherSide2};
        return kNames;
    }
    case FeatureType::Sweep: {
        static const Names kNames{param::kRadius, param::kLength, param::kRise};
        return kNames;
    }
    case FeatureType::PatternRectangular: {
        static const Names kNames{param::kCountX, param::kSpacingX, param::kCountY, param::kSpacingY,
                                  param::kAxis, param::kAxis2, param::kTotal, param::kTotal2,
                                  param::kBothSides, param::kBothSides2};
        return kNames;
    }
    case FeatureType::PatternCircular: {
        static const Names kNames{param::kCount, param::kAngleDeg, param::kAxis, param::kTotal, param::kBothSides};
        return kNames;
    }
    case FeatureType::Mirror: {
        static const Names kNames{param::kPlane};
        return kNames;
    }
    case FeatureType::WorkPlane: {
        static const Names kNames{param::kPlane, param::kOffset, param::kKind, param::kAngleDeg, param::kDistance};
        return kNames;
    }
    case FeatureType::WorkAxis: {
        static const Names kNames{param::kAxis, param::kDx, param::kDy, param::kDz, param::kKind, param::kPlane};
        return kNames;
    }
    case FeatureType::WorkPoint: {
        static const Names kNames{param::kDx, param::kDy, param::kDz, param::kKind, param::kPlane, param::kPosition};
        return kNames;
    }
    case FeatureType::Fastener: {
        static const Names kNames{param::kKind, param::kStandard, param::kDiameter, param::kLength,
                                  param::kOffsetU, param::kOffsetV};
        return kNames;
    }
    case FeatureType::Mate: {
        static const Names kNames{param::kKind, param::kOffset, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::Joint: {
        static const Names kNames{param::kKind, param::kAngleDeg, param::kOffset};
        return kNames;
    }
    case FeatureType::SheetMetalFace: {
        static const Names kNames{param::kWidth, param::kLength, param::kThickness,
                                  param::kBendRadius, param::kKFactor, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalContour: {
        static const Names kNames{param::kThickness, param::kWidth, param::kBendRadius, param::kKFactor,
                                  param::kSide, param::kSymmetric, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalFold: {
        static const Names kNames{param::kAngleDeg, param::kBendRadius, param::kPosition, param::kFlipped,
                                  param::kOtherSide};
        return kNames;
    }
    case FeatureType::SheetMetalRip: {
        static const Names kNames{param::kGap};
        return kNames;
    }
    case FeatureType::SheetMetalCorner: {
        static const Names kNames{param::kKind, param::kGap, param::kOverlap};
        return kNames;
    }
    case FeatureType::SheetMetalJoin: {
        static const Names kNames{param::kKind, param::kBendRadius, param::kRelief, param::kReliefWidth,
                                  param::kReliefDepth};
        return kNames;
    }
    case FeatureType::SheetMetalCut: {
        static const Names kNames{param::kExtent, param::kDepth, param::kAcrossBends};
        return kNames;
    }
    case FeatureType::SheetMetalConvert: {
        static const Names kNames{param::kThickness, param::kBendRadius, param::kKFactor, param::kGap,
                                  param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalPunch: {
        static const Names kNames{param::kKind, param::kLength, param::kWidth, param::kHeight, param::kFlipped,
                                  param::kAngleDeg};
        return kNames;
    }
    case FeatureType::SheetMetalMark: {
        static const Names kNames{param::kAngleDeg, param::kBendRadius, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalRoll: {
        static const Names kNames{param::kAngleDeg, param::kAxisLine, param::kThickness, param::kBendRadius,
                                  param::kKFactor, param::kSide};
        return kNames;
    }
    case FeatureType::SheetMetalLoft: {
        static const Names kNames{param::kThickness, param::kBendRadius, param::kKFactor, param::kCount,
                                  param::kGap, param::kFlipped};
        return kNames;
    }
    case FeatureType::SheetMetalFlange: {
        static const Names kNames{param::kLength, param::kAngleDeg, param::kBendRadius, param::kFlipped,
                                  param::kPosition, param::kExtent, param::kWidth, param::kStartOffset,
                                  param::kEndOffset, param::kRelief, param::kReliefWidth,
                                  param::kReliefDepth, param::kMiterGap, param::kHeightFrom,
                                  param::kHeightExtent, param::kUpright, param::kCornerRelief,
                                  param::kCornerSize};
        return kNames;
    }
    case FeatureType::SheetMetalHem: {
        static const Names kNames{param::kKind, param::kLength, param::kGap, param::kRadius,
                                  param::kAngleDeg, param::kFlipped, param::kPosition, param::kExtent,
                                  param::kWidth, param::kStartOffset, param::kEndOffset, param::kRelief,
                                  param::kReliefWidth, param::kReliefDepth, param::kMiterGap};
        return kNames;
    }
    case FeatureType::LoftSurface: {
        static const Names kNames{param::kRadiusBottom, param::kRadiusTop, param::kHeight};
        return kNames;
    }
    case FeatureType::ExtendSurface: {
        static const Names kNames{param::kDistance};
        return kNames;
    }
    case FeatureType::Untrim: {
        static const Names kNames{param::kOutline};
        return kNames;
    }
    case FeatureType::Unstitch: {
        static const Names kNames{param::kEach};
        return kNames;
    }
    case FeatureType::OffsetSurface:
    case FeatureType::ExtendEdges: {
        static const Names kNames{param::kDistance};
        return kNames;
    }
    case FeatureType::RuledSurface: {
        static const Names kNames{param::kKind, param::kLength, param::kAngleDeg, param::kAxis,
                                  param::kFlipped, param::kOtherSide};
        return kNames;
    }
    case FeatureType::BlendSurface: {
        static const Names kNames{param::kSmoothness, param::kSmoothness2, param::kTension, param::kTension2,
                                  param::kOtherSide, param::kOtherSide2};
        return kNames;
    }
    case FeatureType::MatchSurface: {
        static const Names kNames{param::kSmoothness, param::kReachPercent, param::kNearest, param::kOtherSide};
        return kNames;
    }
    case FeatureType::ControlPoints: {
        static const Names kNames{param::kPointsAcross, param::kPointsAlong, param::kBorders};
        return kNames;
    }
    case FeatureType::HealSurfaces: {
        static const Names kNames{param::kGap, param::kSmallest, param::kHoleSize, param::kMergeFaces};
        return kNames;
    }
    case FeatureType::MeshEdit: {
        static const Names kNames{param::kKind, param::kPlane, param::kOffset, param::kFlipped, param::kClosed, param::kThickness,
                                  param::kOutside, param::kDetail, param::kPasses, param::kKeepEdges, param::kLength,
                                  param::kCount, param::kRadius, param::kKeepTools, param::kPattern, param::kWidth, param::kHeight,
                                  param::kAngleDeg, param::kDepth, param::kSpacing, param::kShare, param::kShare2};
        return kNames;
    }
    case FeatureType::Lattice: {
        static const Names kNames{param::kKind, param::kWidth, param::kLength, param::kHeight, param::kOffsetU, param::kOffsetV,
                                  param::kOffset, param::kAxis, param::kTurnDeg, param::kShare, param::kSpread, param::kShare2,
                                  param::kAxis2, param::kFlipped, param::kDistance, param::kThickness, param::kOpenFaces,
                                  param::kDetail};
        return kNames;
    }
    case FeatureType::FacePattern: {
        static const Names kNames{param::kKind, param::kPattern, param::kGrowth, param::kMakes, param::kDiameter, param::kDiameterEnd,
                                  param::kSpread, param::kSpacing, param::kRowGap, param::kCount, param::kAngleDeg, param::kDepth,
                                  param::kMargin, param::kCutObjects, param::kParallel, param::kOffsetU, param::kOffsetV};
        return kNames;
    }
    case FeatureType::ConnectFaces: {
        static const Names kNames{param::kKind, param::kShare, param::kClearance};
        return kNames;
    }
    case FeatureType::Teardrop:
    case FeatureType::Knurl:
    case FeatureType::Lightening:
    case FeatureType::BoltPocket:
    case FeatureType::TwistLock:
    case FeatureType::EdgeJoint:
    case FeatureType::BodyJoint:
    case FeatureType::PrintHinge:
    case FeatureType::SplitForBed:
    case FeatureType::FitCoupon: return PrintFeatureParameters(type);
    case FeatureType::FreeSurface: {
        static const Names kNames{param::kKind, param::kLimit, param::kExtendBy};
        return kNames;
    }
    case FeatureType::ScanSolid: {
        static const Names kNames{param::kExtendBy, param::kGap};
        return kNames;
    }
    case FeatureType::FittedSurface: {
        static const Names kNames{param::kKind, param::kDiameter, param::kRadius, param::kAngleDeg, param::kOffset, param::kFromU,
                                  param::kToU, param::kFromV, param::kToV, param::kExtendBy, param::kFlipped};
        return kNames;
    }
    case FeatureType::BoundaryPatch: {
        static const Names kNames{param::kTangent};
        return kNames;
    }
    case FeatureType::TrimSurface: {
        static const Names kNames{param::kPlane, param::kFlipped};
        return kNames;
    }
    case FeatureType::ThickenFace: {
        static const Names kNames{param::kThickness, param::kFlipped, param::kSymmetric};
        return kNames;
    }
    case FeatureType::Sketch: {
        static const Names kNames{param::kPlane, param::kOffset, param::kPlaceU, param::kPlaceV, param::kPlaceDeg, param::kAngleDeg};
        return kNames;
    }
    case FeatureType::ExtrudeSketch: {
        static const Names kNames{param::kDistance, param::kSide, param::kDistance2,
                                  param::kExtent, param::kTaperDeg, param::kSurface,
                                  param::kThickness, param::kWallSide, param::kStart, param::kOffset};
        return kNames;
    }
    case FeatureType::RevolveSketch: {
        static const Names kNames{param::kAngleDeg, param::kAxisLine, param::kSurface};
        return kNames;
    }
    case FeatureType::SweepSketch: {
        static const Names kNames{param::kParallel, param::kSurface, param::kTwistDeg, param::kTaperDeg,
                                  param::kRails, param::kScaleToRail, param::kLawStraight};
        return kNames;
    }
    case FeatureType::LoftSketch: {
        static const Names kNames{param::kRuled, param::kSurface, param::kRails, param::kStartWeight, param::kEndWeight};
        return kNames;
    }
    case FeatureType::RibSketch: {
        static const Names kNames{param::kThickness, param::kGrow, param::kFlipped, param::kTaperDeg};
        return kNames;
    }
    case FeatureType::CombineBodies: {
        static const Names kNames{param::kKeepTools};
        return kNames;
    }
    case FeatureType::SplitBody: {
        static const Names kNames{param::kPlane, param::kOffset, param::kKeep};
        return kNames;
    }
    case FeatureType::SplitFace: {
        static const Names kNames{param::kPlane, param::kOffset};
        return kNames;
    }
    case FeatureType::MoveBody: {
        static const Names kNames{param::kDx, param::kDy, param::kDz, param::kAxis, param::kAngleDeg, param::kFreeAxis};
        return kNames;
    }
    case FeatureType::ScaleBody: {
        static const Names kNames{param::kFactor};
        return kNames;
    }
    case FeatureType::PatternFollow: {
        static const Names kNames{param::kCopyNumber};
        return kNames;
    }
    case FeatureType::PatternPath: {
        static const Names kNames{param::kCount, param::kSpacing, param::kParallel};
        return kNames;
    }
    case FeatureType::Coil: {
        static const Names kNames{param::kPitch, param::kTurns, param::kTaperDeg, param::kLeftHanded,
                                  param::kAxisLine, param::kMethod, param::kHeight, param::kStartFade,
                                  param::kStartFlat, param::kEndFade, param::kEndFlat};
        return kNames;
    }
    case FeatureType::Emboss: {
        static const Names kNames{param::kDepth, param::kEngrave, param::kTaperDeg};
        return kNames;
    }
    case FeatureType::Component: {
        static const Names kNames{param::kGrounded};
        return kNames;
    }
    case FeatureType::GearPair: {
        static const Names kNames = Placed({
            param::kKind, param::kMake, param::kModule, param::kTeeth, param::kTeeth2, param::kPressureAngleDeg,
            param::kHelixAngleDeg, param::kWidth, param::kShift, param::kShift2, param::kBacklash,
            param::kShaftAngleDeg, param::kWormDiameter, param::kLength, param::kRim, param::kBore,
            param::kHubDiameter, param::kHubLength, param::kKeyway, param::kBore2, param::kHubDiameter2,
            param::kHubLength2, param::kKeyway2});
        return kNames;
    }
    case FeatureType::BeltDrive: {
        static const Names kNames = Placed({
            param::kKind, param::kSize, param::kDiameter, param::kMatingDiameter, param::kTeeth, param::kTeeth2,
            param::kDistance, param::kStandard, param::kCount, param::kWidth, param::kFlanges, param::kLinks,
            param::kMake, param::kBore, param::kHubDiameter, param::kHubLength, param::kKeyway, param::kBore2,
            param::kHubDiameter2, param::kHubLength2, param::kKeyway2});
        return kNames;
    }
    case FeatureType::Track: {
        static const Names kNames = Placed({param::kKind, param::kMake, param::kPitch, param::kTeeth, param::kTeeth2, param::kDistance, param::kWidth,
                                            param::kThickness, param::kDiameter, param::kClearance, param::kOpening, param::kHeight, param::kBore,
                                            param::kHubDiameter, param::kHubLength, param::kKeyway, param::kBore2, param::kHubDiameter2,
                                            param::kHubLength2, param::kKeyway2});
        return kNames;
    }
    case FeatureType::Cam: {
        static const Names kNames = Placed({
            param::kKind, param::kMethod, param::kRadius, param::kHeight, param::kRiseDeg, param::kHoldDeg,
            param::kFallDeg, param::kRadius2, param::kOffset2, param::kWidth, param::kLength, param::kDepth,
            param::kBore, param::kHubDiameter, param::kHubLength, param::kKeyway});
        return kNames;
    }
    case FeatureType::SplineCut: {
        static const Names kNames{param::kKind, param::kSize, param::kModule, param::kTeeth, param::kLength,
                                  param::kOffset, param::kClearance, param::kFlipped};
        return kNames;
    }
    case FeatureType::ORing: {
        static const Names kNames{param::kKind, param::kThickness, param::kDiameter, param::kOffset, param::kOffsetU,
                                  param::kOffsetV, param::kFlipped};
        return kNames;
    }
    case FeatureType::CutParts: {
        static const Names kNames{param::kSide, param::kDistance, param::kCuttingParts, param::kClearance};
        return kNames;
    }
    case FeatureType::Shaft: {
        static const Names kNames = [] {
            Names names{param::kCount, param::kChamfer, param::kFillet, param::kBore, param::kKeys};
            for (const auto& section : {param::kSectionDiameter, param::kSectionEndDiameter, param::kSectionLength,
                                        param::kSectionKey}) {
                names.insert(names.end(), section, section + param::kMostSections);
            }
            return Placed(std::move(names));
        }();
        return kNames;
    }
    case FeatureType::Spring: {
        static const Names kNames = Placed({
            param::kKind, param::kEnds, param::kMaterial, param::kWire, param::kOuterDiameter, param::kTurns,
            param::kLength, param::kLegLength, param::kLeftHanded, param::kInnerDiameter, param::kThickness,
            param::kHeight});
        return kNames;
    }
    case FeatureType::Bearing: {
        static const Names kNames = Placed({param::kKind, param::kBore});
        return kNames;
    }
    case FeatureType::BoltedJoint: {
        static const Names kNames{param::kKind, param::kDiameter, param::kEnd, param::kLength, param::kEngagement,
                                  param::kHeadWasher, param::kNutWasher, param::kGrade, param::kOffsetU,
                                  param::kOffsetV, param::kFlipped, param::kEdgeDistance1, param::kEdgeDistance2,
                                  param::kModeled};
        return kNames;
    }
    case FeatureType::Frame: {
        static const Names kNames{param::kKind, param::kSize, param::kCorner, param::kTurnDeg, param::kAlignU,
                                  param::kAlignV, param::kGap};
        return kNames;
    }
    case FeatureType::TrimMember: {
        static const Names kNames{param::kKind, param::kGap};
        return kNames;
    }
    case FeatureType::EndCap: {
        static const Names kNames{param::kKind, param::kThickness, param::kMargin, param::kShorten, param::kWidth,
                                  param::kHeight};
        return kNames;
    }
    case FeatureType::Gusset: {
        static const Names kNames{param::kLeg, param::kLeg2, param::kThickness, param::kNotch, param::kChamfer,
                                  param::kOffset, param::kCount};
        return kNames;
    }
    case FeatureType::Pipe: {
        static const Names kNames{param::kKind, param::kSize, param::kOuterDiameter, param::kThickness,
                                  param::kRadius, param::kFlanges, param::kRouteStyle,
                                  param::kStraightEnd, param::kInsertion, param::kPipeEnd, param::kEndSize,
                                  param::kBranchSize, param::kTees, param::kShortElbows, param::kSlope,
                                  param::kAxis, param::kFlipped, param::kLength, param::kSleeves};
        return kNames;
    }
    case FeatureType::Harness: {
        static const Names kNames = [] {
            Names names{param::kCount, param::kThickness, param::kFactor, param::kSlack, param::kRouteStyle,
                        param::kStraightEnd, param::kInsertion, param::kPitch};
            names.insert(names.end(), param::kConnector, param::kConnector + param::kMostConnectors);
            for (const auto& wire : {param::kWireFrom, param::kWireTo, param::kWireArea}) {
                names.insert(names.end(), wire, wire + param::kMostWires);
            }
            return names;
        }();
        return kNames;
    }
    case FeatureType::MoldSplit: {
        static const Names kNames{param::kAxis, param::kFlipped, param::kSideMargin, param::kCavityMargin,
                                  param::kCoreMargin, param::kShrinkage, param::kWallsToCore, param::kOpening,
                                  param::kSlideMargin, param::kRunnerDiameter, param::kGateDiameter,
                                  param::kGateLength, param::kNozzle, param::kCountX, param::kCountY,
                                  param::kColumnGap, param::kRowGap, param::kTurned};
        return kNames;
    }
    case FeatureType::MoldCooling: {
        static const Names kNames{param::kAxis, param::kFlipped, param::kAxis2, param::kCount, param::kDiameter,
                                  param::kWall, param::kFitting};
        return kNames;
    }
    case FeatureType::EjectorPins: {
        static const Names kNames{param::kAxis, param::kFlipped, param::kCount, param::kDiameter, param::kBehind,
                                  param::kGuide, param::kClearance};
        return kNames;
    }
    case FeatureType::MoldBase: {
        static const Names kNames{param::kAxis, param::kFlipped, param::kWidth, param::kLength, param::kTurned,
                                  param::kClampPlate, param::kOverhang, param::kSupportPlate, param::kRetainerPlate,
                                  param::kEjectorPlate, param::kStroke, param::kLocatingRing};
        return kNames;
    }
    case FeatureType::Constraint: {
        static const Names kNames{param::kKind, param::kOffset, param::kAngleDeg, param::kFlipped, param::kDriven,
                                  param::kSlideLimited, param::kSlideMin, param::kSlideMax,
                                  param::kTurnLimited, param::kTurnMin, param::kTurnMax,
                                  param::kFirstCount, param::kSecondCount, param::kPitch, param::kAsBuilt};
        return kNames;
    }
    case FeatureType::JointOrigin: {
        static const Names kNames{param::kDx, param::kDy, param::kDz, param::kAngleDeg, param::kFlipped};
        return kNames;
    }
    case FeatureType::RocketNose: {
        static const Names kNames{param::kKind, param::kShapeParameter, param::kDiameter, param::kLength,
                                  param::kThickness, param::kShoulderLength,
                                  param::kFitWall, param::kMaterial, param::kDensity, param::kMass,
                                  param::kCount, param::kOffset, param::kGap, param::kTurnDeg, param::kStaysOn};
        return kNames;
    }
    case FeatureType::RocketTube: {
        static const Names kNames{param::kDiameter, param::kLength, param::kThickness, param::kMaterial, param::kDensity, param::kMass, param::kNewStage};
        return kNames;
    }
    case FeatureType::RocketTransition: {
        static const Names kNames{param::kKind, param::kShapeParameter, param::kDiameter, param::kDiameterEnd,
                                  param::kLength, param::kThickness,
                                  param::kShoulderLength, param::kShoulderLength2,
                                  param::kFitWall, param::kMaterial, param::kDensity, param::kMass, param::kNewStage};
        return kNames;
    }
    case FeatureType::RocketFins: {
        static const Names kNames{param::kKind, param::kCount, param::kRootChord, param::kTipChord, param::kSweep,
                                  param::kSpan, param::kThickness, param::kEdge,
                                  param::kOffset, param::kTurnDeg, param::kMaterial,
                                  param::kDensity, param::kMass};
        return kNames;
    }
    case FeatureType::RocketMotorMount: {
        static const Names kNames{param::kLength, param::kInnerDiameter, param::kThickness, param::kOffset,
                                  param::kOverhang, param::kCount,
                                  param::kRingThickness, param::kMaterial,
                                  param::kRingMaterial, param::kMass, param::kMotorTubes};
        return kNames;
    }
    case FeatureType::RocketLug: {
        static const Names kNames{param::kLength, param::kInnerDiameter, param::kThickness, param::kOffset,
                                  param::kTurnDeg, param::kMaterial, param::kDensity, param::kMass,
                                  param::kKind, param::kCount, param::kSpacing, param::kOuterDiameter,
                                  param::kHeight, param::kBaseThickness, param::kRimThickness};
        return kNames;
    }
    case FeatureType::RocketLoad: {
        static const Names kNames{param::kKind, param::kMass, param::kLength, param::kOffset, param::kCanopy,
                                  param::kDragCoefficient, param::kOpensAt, param::kOpenHeight, param::kOpenDelay};
        return kNames;
    }
    case FeatureType::SheetMetalUnfold:
    case FeatureType::SheetMetalSide:
    case FeatureType::SheetMetalRefold:
    case FeatureType::PatternSketch:
    case FeatureType::StitchSurfaces:
    case FeatureType::ReplaceFace:
    case FeatureType::ReverseNormal:
    case FeatureType::Boolean:
    case FeatureType::DeleteFaces:
    case FeatureType::ImportedBody:
    case FeatureType::Freeform:
    case FeatureType::Derive:
    case FeatureType::DerivedParameters:
    case FeatureType::Mark:
        return kNone;
    }
    return kNone;
}

bool IsLinkOfJoints(const FeatureNode& feature) {
    const auto kind = feature.parameters.find(param::kKind);
    return feature.type == FeatureType::Constraint && kind != feature.parameters.end() &&
           assembly::IsLink(static_cast<ConstraintKind>(static_cast<int>(kind->second)));
}

bool IsSetOfParts(const FeatureNode& feature) {
    const auto kind = feature.parameters.find(param::kKind);
    return feature.type == FeatureType::Constraint && kind != feature.parameters.end() &&
           assembly::IsSet(static_cast<ConstraintKind>(static_cast<int>(kind->second)));
}

std::string JointOriginId(const std::string& bodyId, const std::string& featureId, bool ofPart) {
    return ofPart ? bodyId + "/part-origin/" + featureId : bodyId + "/" + featureId + "/origin";
}

bool IsKnownParameter(FeatureType type, std::string_view name) {
    const auto& names = AllowedParameters(type);
    return std::find(names.begin(), names.end(), name) != names.end();
}

BodyEffect BodyEffectOf(FeatureType type) {
    switch (type) {
    case FeatureType::Fillet:
    case FeatureType::Chamfer:
    case FeatureType::PushPullFace:
    case FeatureType::Shell:
    case FeatureType::DeleteFaces:
    case FeatureType::OffsetFace:
    case FeatureType::MoveFace:
    case FeatureType::RotateFace:
    case FeatureType::EditFaces:
    case FeatureType::MoldCooling:
    case FeatureType::Hole:
    case FeatureType::Thread:
    case FeatureType::Rib:
    case FeatureType::Draft:
    case FeatureType::PatternRectangular:
    case FeatureType::PatternCircular:
    case FeatureType::Mirror:
    case FeatureType::Mate:
    case FeatureType::Joint:
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem:
    case FeatureType::TrimSurface:
    case FeatureType::RibSketch:
    case FeatureType::CombineBodies:
    case FeatureType::MeshEdit:
    case FeatureType::MoveBody:
    case FeatureType::ScaleBody:
    case FeatureType::PatternSketch:
    case FeatureType::PatternPath:
    case FeatureType::PatternFollow:
    case FeatureType::Emboss:
    case FeatureType::TrimMember:
    case FeatureType::SheetMetalFold:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCorner:
    case FeatureType::SheetMetalConvert:
    case FeatureType::SheetMetalUnfold:
    case FeatureType::SheetMetalRefold:
    case FeatureType::SheetMetalPunch:
    case FeatureType::SheetMetalJoin:
    case FeatureType::SheetMetalCut:
    case FeatureType::ExtendEdges:
    case FeatureType::Untrim:
    case FeatureType::ReverseNormal:
    case FeatureType::ReplaceFace:
    case FeatureType::ControlPoints:
    case FeatureType::MatchSurface:
    case FeatureType::SplitFace:
    case FeatureType::AlignBody:
    case FeatureType::Boss:
    case FeatureType::SnapFit:
    case FeatureType::Lip:
    case FeatureType::Rest:
    case FeatureType::MoldedPart:
    case FeatureType::MoldedElement:
    case FeatureType::Slot:
    case FeatureType::Grill:
    case FeatureType::RuleFillet:
    case FeatureType::BendPart:
    case FeatureType::Mark:
    case FeatureType::SplineCut:
    case FeatureType::CutParts:
    case FeatureType::Lattice:
    case FeatureType::FacePattern:
    case FeatureType::Teardrop:
    case FeatureType::Knurl:
    case FeatureType::Lightening:
    case FeatureType::BoltPocket:
    case FeatureType::TwistLock:
    case FeatureType::EdgeJoint:
    case FeatureType::BodyJoint:
    case FeatureType::SplitForBed:
        return BodyEffect::Changes;
    case FeatureType::WorkPlane:
    case FeatureType::WorkAxis:
    case FeatureType::WorkPoint:
    case FeatureType::Sketch:
    case FeatureType::Sketch3D:
    case FeatureType::Constraint:
    case FeatureType::JointOrigin:
    case FeatureType::RocketLoad:
    case FeatureType::DerivedParameters:
    case FeatureType::SheetMetalSide:
    case FeatureType::SheetMetalMark:
    case FeatureType::Finish:
    case FeatureType::GlueJoint:
    case FeatureType::Decal:
        return BodyEffect::None;
    case FeatureType::Fastener:
    case FeatureType::BlendSurface:
    case FeatureType::BoundaryPatch:
    case FeatureType::ExtendSurface:
    case FeatureType::HealSurfaces:
    case FeatureType::StitchSurfaces:
    case FeatureType::ThickenFace:
    case FeatureType::CompositeLayup:
    case FeatureType::OffsetSurface:
    case FeatureType::RuledSurface:
    case FeatureType::SplitBody:
    case FeatureType::Unstitch:
    case FeatureType::GearPair:
    case FeatureType::BeltDrive:
    case FeatureType::Track:
    case FeatureType::Cam:
    case FeatureType::ORing:
    case FeatureType::Shaft:
    case FeatureType::Spring:
    case FeatureType::Bearing:
    case FeatureType::BoltedJoint:
    case FeatureType::EndCap:
    case FeatureType::Gusset:
    case FeatureType::RocketNose:
    case FeatureType::RocketTube:
    case FeatureType::RocketTransition:
    case FeatureType::RocketFins:
    case FeatureType::RocketMotorMount:
    case FeatureType::RocketLug:
    case FeatureType::MoldSplit:
    case FeatureType::Derive:
    case FeatureType::EjectorPins:
    case FeatureType::MoldBase:
    case FeatureType::CopyObject:
    case FeatureType::Unwrap:
    case FeatureType::PrintHinge:
    case FeatureType::Weld:
    case FeatureType::FitCoupon:
        return BodyEffect::AddsNew;
    case FeatureType::Box:
    case FeatureType::Cylinder:
    case FeatureType::Sphere:
    case FeatureType::Cone:
    case FeatureType::Torus:
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon:
    case FeatureType::RevolveRect:
    case FeatureType::LoftCircles:
    case FeatureType::Boolean:
    case FeatureType::Sweep:
    case FeatureType::SheetMetalFace:
    case FeatureType::LoftSurface:
    case FeatureType::ImportedBody:
    case FeatureType::ExtrudeSketch:
    case FeatureType::RevolveSketch:
    case FeatureType::SweepSketch:
    case FeatureType::LoftSketch:
    case FeatureType::Coil:
    case FeatureType::Sculpt:
    case FeatureType::Component:
    case FeatureType::Freeform:
    case FeatureType::Frame:
    case FeatureType::Pipe:
    case FeatureType::Harness:
    case FeatureType::ConnectFaces:
    case FeatureType::FittedSurface:
    case FeatureType::ScanSolid:
    case FeatureType::FreeSurface:
    case FeatureType::SheetMetalContour:
    case FeatureType::SheetMetalRoll:
    case FeatureType::SheetMetalLoft:
        return BodyEffect::Creates;
    }
    return BodyEffect::Creates;
}

} // namespace spark3d::document
