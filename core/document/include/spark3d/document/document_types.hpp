#pragma once

#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/freeform/cage.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/section_match.hpp"
#include "spark3d/kernel/surface_points.hpp"
#include "spark3d/kernel/sweep_law.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::generators {
struct HarnessPlan;
}
namespace spark3d::meshedit {
struct HeightMap;
}

namespace spark3d::document {

enum class FeatureType {
    Box,
    Cylinder,
    Sphere,
    Cone,
    Torus,
    ExtrudeRect,
    ExtrudeCircle,
    ExtrudePolygon,
    RevolveRect,
    LoftCircles,
    Boolean,
    Fillet,
    Chamfer,
    PushPullFace,
    Shell,
    DeleteFaces,
    OffsetFace,
    MoveFace,
    RotateFace,
    Hole,
    Thread,
    Rib,
    Draft,
    Sweep,
    PatternRectangular,
    PatternCircular,
    Mirror,
    WorkPlane,
    WorkAxis,
    WorkPoint,
    Fastener,
    Mate,
    Joint,
    SheetMetalFace,
    SheetMetalFlange,
    SheetMetalHem,
    BoundaryPatch,
    LoftSurface,
    ExtendSurface,
    TrimSurface,
    StitchSurfaces,
    ThickenFace,
    ImportedBody, // Geometry from another program, kept as it was read
    Sketch,
    ExtrudeSketch,
    RevolveSketch,
    SweepSketch,
    LoftSketch,
    RibSketch,
    CombineBodies,
    SplitBody,
    MoveBody,
    ScaleBody,
    PatternSketch,
    PatternPath,
    Coil,
    Emboss,
    Component, // Another document, placed in this one
    GearPair,  // Two gears in mesh, or one of them
    Shaft,
    Spring,
    Bearing,
    BoltedJoint, // Bolts with their holes, nuts and washers
    Frame,       // Standard sections along the lines of sketches or the edges of a body
    TrimMember,  // Ends a member of a frame at a face, or fits it around another body
    EndCap,
    Gusset,
    /// Pipes with elbows and flanges, or a bent tube, along lines or edges. targetFaceIds are the flat
    /// faces and round edges, of any bodies, that a Pipe or Harness connects.
    Pipe,
    Harness, // A bundle of wires along lines or edges
    MoldSplit, // The two halves of a mold around a body
    MoldCooling, // Bores for cooling water in one piece of a mold
    /// Pins through the core of a mold, targetBodyId, that push the part out. toolBodyId is the cavity
    /// half, for pins that find their places. Otherwise a sketch says where they go.
    EjectorPins,
    /// The plates, guides and screws around the core, targetBodyId, and the cavity, toolBodyId. The
    /// EjectorPins in referenceFeatureId, or none, get their holes.
    MoldBase,
    /// Holds a face or edge of one component, `targetFaceId` on targetBodyId, to one of another
    /// component or body, `toolFaceId` on toolBodyId. Both may name an edge. The document moves the
    /// components so that all constraints hold together. The kinds that link joints have the joints
    /// in referenceFeatureIds and no faces.
    Constraint,
    SheetMetalContour,
    SheetMetalFold,
    SheetMetalRip,
    SheetMetalCorner,
    SheetMetalConvert,
    SheetMetalUnfold,
    SheetMetalRefold,
    SheetMetalPunch,
    SheetMetalRoll,
    SheetMetalLoft,
    Freeform, // A smooth body, or a sheet, that a cage of points pulls into shape
    OffsetSurface,
    RuledSurface,
    ExtendEdges, // Of a surface body, while ExtendSurface makes a new one from a flat face
    ReplaceFace, // toolBodyId is the surface that shapes the new face
    // Parts of a model rocket. All but the nose name the body that they join as toolBodyId.
    RocketNose,
    RocketTube,
    RocketTransition,
    RocketFins,
    RocketMotorMount,
    RocketLug,
    RocketLoad, // A parachute or another weight inside. It makes no body
    Derive,     // A body of another file. It follows that file
    DerivedParameters, // Parameters of another file. They follow that file
    /// A place for joints on a body: on a face or an edge, or halfway to a second one on the same
    /// body, and moved and turned from there. The document keeps `plane` there.
    JointOrigin,
    SplitFace,  // Divides targetFaceIds at a plane, a flat face or the lines of a sketch
    AlignBody,  // Moves the target body so that its targetFaceId meets toolFaceId, which stays in place
    /// Joins the first of targetEdgeIds with the edge `toolFaceId` on toolBodyId, which can be the
    /// same sheet. Another sheet becomes part of the target body.
    SheetMetalJoin,
    SheetMetalCut, // Cuts a sketch out of a sheet, also across its bends
    // Plastic parts. Each can shape a second body, toolBodyId, that fits onto the target body.
    Boss,    // Screw posts at the points of a sketch in the parting plane. The screw head is in the target body
    SnapFit, // Springy arms on the target body, at the points of a sketch in the parting plane
    Lip,     // A raised strip along targetEdgeIds, or around the opening of the flat rim targetFaceId
    Rest,    // A flat landing, areas of a sketch, on a wall that is not flat
    // These two change only the flat pattern of the target body.
    SheetMetalSide, // Shows the side of `targetFaceId`
    SheetMetalMark, // The lines of a sketch on `targetFaceId`, for whoever forms the sheet
    Slot,       // Along the lines of a sketch, or in the middle of a flat face
    /// An opening through a wall, `areas` of the sketch in referenceFeatureId, with ribs, spars and islands
    /// from the sketches in referenceFeatureIds, in this order. Three parameters count them.
    Grill,
    RuleFillet, // Rounds every edge that fits a FilletRule, also those that come later
    Sculpt,     // Fills or cuts the space that the surfaces in toolBodyIds and work planes enclose
    CopyObject, // A body, or some faces of it, as a body of its own
    BendPart,   // Bends a body around a line of a sketch
    Unwrap,     // Some faces, laid flat
    Mark,       // Draws the lines of a sketch on faces, for a laser or a pen
    Finish,     // Says how faces are treated, or all of a body. It changes no shape
    Sketch3D, // Curves in space. The parameter "kind" is a SpaceSource
    BlendSurface,   // From targetEdgeIds to toolEdgeIds on toolBodyId, which can be the same body
    MatchSurface,   // Bends the face at the first of targetEdgeIds to the first of toolEdgeIds on toolBodyId
    HealSurfaces, // Repairs toolBodyIds, usually imported ones, and joins them to one body
    /// Copies of a placed part, targetBodyId, at the places of a pattern inside of another one. sourceId
    /// is the ID that the pattern has in the file of toolBodyId.
    PatternFollow,
    ControlPoints, // Bends targetFaceId with the points of a net over it. See kernel/surface_points.hpp
    Untrim,   // Fills openings in a surface, or gives it back its outline
    Unstitch, // Takes faces off a body as surfaces
    ReverseNormal,
    /// Turns the target body into a molded part: walls, open at `targetFaceIds`, and MoldedElements that
    /// each have their role in it, whatever their order.
    MoldedPart,
    MoldedElement, // Adds one to the target body, from a sketch or the body toolBodyId. Its kind is a kernel::MoldedRole
    GlueJoint, // Faces of the target body that are glued to toolBodyId. `text` names the glue. It changes no shape
    /// Layers of cloth or tape on `targetFaceIds`, as a body of their own. FeatureNode::layup lists them, and
    /// their boundaries are the sketches in `referenceFeatureIds`.
    CompositeLayup,
    Decal,          // A picture on the first of targetFaceIds, which may reach onto the others. It changes no shape
    BeltDrive, // Two pulleys with their belts, or two sprockets with their chain
    Cam,       // A disc, plate or drum that moves a follower
    SplineCut, // The teeth of a splined shaft on a round face, or those of its hub in a hole
    ORing,     // A groove on a round or flat face, with its ring as a new body
    /// Cuts a sketch out of targetBodyId and toolBodyIds together, as after welding. Placed parts keep their files.
    /// Without a sketch, the last kCuttingParts of toolBodyIds are cut out of the others, and stay.
    CutParts,
    /// Changes `targetFaceIds` of a finished body, and lets the faces around them follow. `kKind` is a FaceEdit,
    /// see face_edits.hpp.
    EditFaces,
    MeshEdit, // Changes a mesh. The parameter "kind" is a MeshOperation
    /// Fills the target body with a lattice, which makes a mesh of it. The kind is a meshedit::LatticeCell.
    /// `targetFaceIds` has the faces with another share of material, and then those that get no skin.
    Lattice,
    FacePattern, // Objects that change in size over `targetFaceId`. The kind is a kernel::PatternObject
    /// A new body between `targetFaceIds`, which can lie on different bodies. It goes around those in
    /// `toolBodyIds`. The kind is a connect::ConnectStyle.
    ConnectFaces,
    FittedSurface, // A flat or round surface at `plane`, usually fitted to a scan. The kind is a kernel::FittedSurface::Kind
    ScanSolid, // The solid that the surfaces `toolBodyIds` enclose. The mesh `toolBodyId` says where the inside is, and stays
    /// A smooth surface over the triangles of the mesh `toolBodyId` that `text` names. It runs into the surfaces `toolBodyIds`.
    /// The kind is a scan::Meeting.
    FreeSurface,
    // For parts that come out of a 3D printer, see print_features.hpp of the kernel
    Teardrop,    // Gives holes that lie flat in the printer a roof. Without `targetFaceIds`, all of them
    Knurl,       // A grip around the round face `targetFaceId`
    Lightening,  // Windows in the flat face `targetFaceId`. The kind is a kernel::WindowShape
    BoltPocket,  // At the points of a sketch, room for bolts whose heads slide in from the side
    TwistLock,   // Posts with lugs at the points of a sketch, and their sockets in toolBodyId
    EdgeJoint,   // Along the lines of a sketch, and its other half in toolBodyId. The kind is a kernel::JointShape
    BodyJoint,   // Where the target body and toolBodyId meet. The kind is a kernel::BodyJointKind
    PrintHinge,  // Two new bodies that print in one go
    SplitForBed, // Cuts the target body into pieces that fit a printer
    FitCoupon,   // A new plate with holes or pegs in steps around a size
    /// A new body that welds `targetFaceIds` to toolFaceId on toolBodyId. The kind is a WeldKind. A groove is cut into
    /// both parts, and placed parts keep their files. `text` names the filler, and spots and seams lie on a sketch.
    Weld,
    Track, // Two wheels with a track of links around them, with pads for the ground. See generators/tracks.hpp
};

/// Values of the `choice` parameters. They are stored as numbers in saved documents, so append
/// new entries and never reorder them.
enum class StandardPlane {
    YZ,
    XZ,
    XY,
    Free, // Sketches only: FeatureNode::plane says where it lies
};
enum class StandardAxis { X, Y, Z };
enum class TeardropKind { Point, Flat };
enum class KnurlKind { Diamond, Straight };
enum class TwistLockKind { Post, Socket }; // Of a TwistLock without a tool body
enum class CouponKind { Holes, Pegs };
/// How a work plane is placed. Offset, Angle, Midway and Tangent start from a face or a plane.
enum class WorkPlaneKind { Offset, Angle, Midway, ThreePoints, TwoEdges, Tangent, AlongPath };
enum class WorkAxisKind { Standard, Edge, TwoPoints, TwoPlanes };
enum class WorkPointKind { Coordinates, OnEdge, EdgesMeet, CircleCenter, LineAndPlane };
enum class PlaceOnEdge { Start, Middle, End };
using ConstraintKind = assembly::ConstraintKind; // Of a Constraint. The next two are for bodies of one document
enum class MateKind { Mate, Flush, Angle };
enum class JointKind { Rigid, Rotational, Slider, Cylindrical };
enum class CoolingFitting { None, G18, G14, G38, G12 }; // Pipe threads for the hoses of a mold
enum class ThreadStandard { IsoMetric, AnsiUnified };
/// BothSides halves the distance, TwoDistances has one for each side.
enum class ExtrudeSide { AlongNormal, AgainstNormal, BothSides, TwoDistances };
/// ToNext and ThroughAll look at the target body, ToFace at toolFaceId on toolBodyId.
enum class ExtrudeExtent { Distance, ThroughAll, ToNext, ToFace };
/// Offset starts at a distance from the sketch, Face at the flat face in targetFaceIds, on any body.
enum class SpaceSource { Drawn, Helix, Projected, Crossing, Bridge }; // Where the curves of a Sketch3D come from
enum class HelixBy { PitchAndTurns, PitchAndHeight, TurnsAndHeight };
enum class CrossingOf { BodyAndPlane, TwoBodies, TwoSketches }; // Two sketches cross as if both were extruded
enum class ExtrudeStart { Sketch, Offset, Face };
/// What a Draft turns the faces around: the lowest plane of the body along `axis`, or a chosen plane.
/// With BothSides, they get smaller on both sides of it.
enum class DraftKind { FromBase, FromPlane, BothSides };
enum class BossKind { Head, Thread }; // Of a Boss on one body only
enum class SnapKind { Hook, Loop };
enum class MoldedExtent { Through, Distance }; // How far a MoldedElement goes from its sketch
enum class LipKind { Lip, Groove }; // A Lip with a second body has the groove there
/// What a MeshEdit does. EraseAndFill, Bridge and Texture work at FeatureNode::places.
enum class MeshOperation { Combine, Cut, Shell, Smooth, Remesh, Reduce, Repair, Rebuild, EraseAndFill, Bridge, FromSolid, Texture };
enum class KeepSide { Both, Front, Back }; // Front is where the normal of the plane points
enum class RuledKind { Normal, Tangent, AlongAxis }; // Which way a RuledSurface leaves its edges
enum class GearsMade { Both, First, Second };
enum class FinOutline { Trapezoid, Elliptical, Free }; // Free has its corners in `polygon`
/// In the order of drawing::WeldKind.
enum class WeldKind { Fillet,
                      Square,
                      V,
                      Bevel,
                      U,
                      J,
                      FlareV,
                      FlareBevel,
                      Plug,
                      Spot,
                      Seam,
                      Back,
                      Surfacing,
                      Edge };
enum class RocketGuideKind { Lug,
                             Buttons }; // What holds a rocket to its launch rod or rail
enum class RocketLoadKind { Parachute, Electronics, Ballast, Other };
enum class BoltEnd { Nut, ThreadedHole }; // In the last body
enum class TrimKind { ToFace, AroundBody };
enum class CapShape { Section, Rectangle };
enum class PipeKind { Tube, En, Asme, Hose }; // Bent tube, welded pipe of a standard, or a hose
enum class PipeEnd { Open, Caps, Reducers };  // Of a welded pipe without flanges
enum class CoilMethod { PitchTurns, TurnsHeight, PitchHeight, Spiral }; // What gives the length of a coil
/// A kind of hole after those of kernel::HoleType: a flat recess for a head, from whose bottom the
/// depth of the hole counts.
inline constexpr int kSpotfaceHole = 4;
enum class RibDirection { WithinSketch, NormalToSketch };
enum class SlotKind { Plain, Stepped, TSlot }; // Wide at the top, or at the bottom
enum class FilletRule { WholeBody, Faces, Features }; // Whose edges a RuleFillet rounds
enum class FilletedBends { All, Outward, Inward };
enum class BendMethod { RadiusAngle, RadiusLength, LengthAngle }; // What gives the size of a BendPart
enum class FinishKind { Paint, PowderCoating, Anodizing, Plating, Galvanizing, HeatTreatment, Polishing, Blasting, Other };

/// Values of the "axisLine" parameter that stand for the axes of the sketch itself. Any other
/// value is the ID of a line in the sketch.
inline constexpr int kSketchAxisU = 0;
inline constexpr int kSketchAxisV = -1;

struct ComponentPart; // In component.hpp
struct Layup;         // In layup.hpp

/// A picture that belongs to the document.
struct PictureFile {
    std::string name{}; // Of the file that it came from, without its folder
    std::string data{}; // The bytes of a PNG or JPEG file
    double aspect = 1.0; // Height by width
};

/// The name of a face or edge that a feature made, and what it belongs to, so that it keeps the name in another size.
struct MadeName {
    std::string id;
    std::vector<std::string> from; // Sorted: what a face comes from, or the IDs of the faces at an edge
    bool isEdge = false;
    friend bool operator==(const MadeName&, const MadeName&) = default;
};

struct FeatureNode {
    std::string id;
    std::string name;
    FeatureType type = FeatureType::Box;
    std::string outputBodyId;
    std::string targetBodyId;
    std::string toolBodyId;
    std::vector<std::string> toolBodyIds; // Further bodies used by a feature with many inputs. A Component takes their place
    std::string toolFaceId;               // Face on toolBodyId
    std::string referenceFeatureId;       // Work plane, work axis or sketch used by this feature
    /// The path sketch of a SweepSketch, the section sketches of a LoftSketch in order, both with the
    /// sketches of their guide rails at the end (the parameter "rails" counts them), or the features that
    /// a pattern or mirror repeats. Without any, those repeat the whole body.
    std::vector<std::string> referenceFeatureIds;
    /// The areas of the sketch `referenceFeatureId` that the feature uses. Without any, all of it.
    std::vector<AreaRef> areas;
    std::vector<std::string> targetEdgeIds; // On targetBodyId, but on toolBodyId for a sweep path
    std::vector<std::string> targetFaceIds;
    std::vector<std::string> toolEdgeIds; // On toolBodyId
    std::string targetFaceId;
    kernel::BooleanOp booleanOp = kernel::BooleanOp::Fuse;
    kernel::Vec3 origin{};
    kernel::Vec3 direction{0.0, 0.0, 1.0};
    kernel::Plane3 plane{};
    std::vector<kernel::Vec2> polygon;
    /// The copies that a pattern leaves out, as PatternCopy counts them.
    std::vector<int> skippedCopies;
    std::vector<kernel::PointMove> pointMoves{}; // Of ControlPoints
    std::vector<kernel::Vec3> places{};          // Of MeshEdit: where on the mesh it works
    std::vector<kernel::LawPoint> law{};         // Of SweepSketch: size and twist along the path
    std::vector<kernel::MatchedPlaces> matchedPlaces{}; // Of LoftSketch: points of the sections that belong together
    std::map<std::string, double> parameters;
    /// Formulas for some of `parameters`, by parameter name. The document keeps the values up to date.
    std::map<std::string, std::string> formulas;
    /// The offsets on `targetFaceId` count from the center of what earlier holes left of the face, as they did
    /// in documents of version 1. That center moves when the part changes size, so new features count from
    /// the center inside the outer border.
    bool placedFromArea = false;
    /// An extrusion in both directions is made as two halves, as older versions did. They can leave a line on round
    /// faces, but the faces keep the IDs that later features of an older document use.
    bool inTwoHalves = false;
    /// The faces of a wall or an offset get their names in the order in which the library lists them, as in older
    /// versions. So the later features of an older document stay on their faces, see kernel/face_order.hpp.
    bool inLibraryOrder = false;
    bool suppressed = false;
    /// The feature whose suppression took this one along, because this one needs it.
    std::string suppressedWith;
    /// A Component that is left out only to open a large assembly sooner. It is suppressed as well.
    bool notLoaded = false;
    // The document sets the next two. A command ignores what a caller puts there.
    bool rolledBack = false; // Lies after the End of Part marker
    std::string error;       // Why the last rebuild had to leave this feature out
    /// OCCT BREP text of an ImportedBody. Shared, so that undo steps do not copy it.
    std::shared_ptr<const std::string> importedBrep;
    /// The picture of a texture on a mesh, as heights.
    std::shared_ptr<const meshedit::HeightMap> heights{};
    /// The points of a Freeform body, where they are in the model.
    std::shared_ptr<const freeform::Cage> cage;
    /// The contents of a Sketch. The document keeps `plane` at the place the sketch lies on.
    std::shared_ptr<const SketchData> sketch;
    /// The contents of a drawn Sketch3D.
    std::shared_ptr<const SpaceSketch> space{};
    /// The curves of a Sketch3D, whatever they come from. The document sets them.
    kernel::Shape curves{};
    /// The wires, connectors and pins of a Harness. Without it, the parameters say which ends the wires connect.
    std::shared_ptr<const generators::HarnessPlan> harness;
    /// The file of a Component, absolute and with "/". A saved document holds it relative to its own
    /// folder. A standard part has a key of generators::LibraryKey here instead. `component` is what
    /// was read or built from it, and `plane` is where its origin lies.
    std::string componentFile;
    std::shared_ptr<const ComponentPart> component;
    /// Which configuration of that file. Empty takes the one that was active when the file was saved.
    std::string componentConfiguration{};
    /// What that file was like when the document was saved, see package::ContentAt. Only for a file of its own: the
    /// document is another one once it uses a changed part, but not before.
    std::string componentContent{};
    /// Where a copy of that content is when `component` comes from there, because the file changed since then or is gone.
    /// Only while the document is open, see linked_copies.hpp.
    std::string componentCopy{};
    /// What a Derive or a derived Sketch takes from the file: the ID that the body or sketch has there.
    std::string sourceId{};
    /// Of DerivedParameters: the names in this document, with the names in the file.
    std::map<std::string, std::string> derivedParameters{};
    /// How the parts of a rigid group or an as-built joint were placed when it was made. For a group,
    /// where the others are, seen from the first one. For a joint, where it is on the target body.
    /// The document fills this in when it is empty. For a pattern, where it brings the origin and the
    /// axes of the model, copy by copy. A Mirror of features has one for each of them: the move that
    /// brings a round hole to its other side. Its normal is zero for a feature that is not round.
    std::vector<kernel::Plane3> frames{};
    /// What a feature called the faces and edges that it made. The document fills this in, see wall_names.hpp and
    /// face_origins.hpp.
    std::vector<MadeName> madeNames{};
    /// What the user wrote about a Finish, such as "RAL 9005, matte".
    std::string text{};
    /// The layers of a CompositeLayup.
    std::shared_ptr<const Layup> layup{};
    /// Of a Decal. Shared, so that undo steps do not copy it.
    std::shared_ptr<const PictureFile> picture{};

    /// Shared contents count as equal only when they are the same in memory. Compares every field, because a rebuild
    /// goes by it, see rebuild_checkpoints.hpp.
    friend bool operator==(const FeatureNode&, const FeatureNode&) = default;
};

/// True for a feature that takes its contents from another file and follows it.
[[nodiscard]] inline bool IsDerived(const FeatureNode& f) {
    return f.type == FeatureType::Derive || f.type == FeatureType::DerivedParameters ||
           (f.type == FeatureType::Sketch && !f.sourceId.empty());
}

/// The number of a copy in FeatureNode::skippedCopies. The original is 0, and most patterns count on
/// from there. In a rectangular pattern, the row is counted too, so that a longer row leaves out the
/// same copies as before.
[[nodiscard]] constexpr int PatternCopy(int column, int row = 0) {
    return column + 10000 * row;
}

/// True when the feature takes part in the model as it is now.
[[nodiscard]] inline bool IsActive(const FeatureNode& f) {
    return !f.suppressed && !f.rolledBack && f.error.empty();
}

struct BodySummary {
    std::string id;
    std::string name;
    int faceCount = 0;
    int edgeCount = 0;
    double volume = 0.0;
    kernel::BoundingBox bounds{};
};

enum class TopoRole {
    Generated,
    Modified,
    Split,
};

struct FaceRef {
    std::string id;               // Persistent ID: "body_1/face/0" for a face of the first feature,
                                  // "body_1/face/<feature ID>/0" for one that a later feature made
    std::string parentId;         // Parent ID when Split (e.g. "body_1/face/0" -> "body_1/face/0.s0")
    std::string sourceFeatureId;  // Feature ID that last generated/modified/split this face
    TopoRole role = TopoRole::Generated;
    int currentIndex = -1;        // Current OCCT TopExp index
    kernel::FaceInfo info{};
};

struct EdgeRef {
    std::string id;               // Persistent ID, formed like FaceRef::id
    std::string parentId;         // Parent ID when Split
    std::string sourceFeatureId;  // Feature ID that last generated/modified/split this edge
    TopoRole role = TopoRole::Generated;
    int currentIndex = -1;        // Current OCCT TopExp index
    kernel::EdgeInfo info{};
};

struct BoundaryGroupBinding {
    std::string groupName;
    std::string bodyId;
    std::vector<std::string> faceIds;
};

/// What a feature would do to the model. Nothing in the document changes.
struct FeaturePreview {
    struct Body {
        std::string id;
        kernel::Shape shape;
    };
    /// What a feature adds to a body, takes away from it, or keeps of it.
    struct Change {
        kernel::BooleanOp op = kernel::BooleanOp::Fuse;
        kernel::Shape shape;
    };
    std::vector<Body> bodies; // New and changed ones
    std::vector<std::string> removedBodyIds;
    std::optional<kernel::Plane3> jointOrigin{}; // Where a new one would lie
    FeatureType type = FeatureType::Box;
    std::optional<kernel::Plane3> place{}; // Of a work feature. An axis runs along the normal
    std::vector<Change> changes{}; // Empty when that is not known
    std::vector<std::vector<kernel::Vec3>> lines{}; // Of a Sketch3D
};

/// What a command does when a later feature can no longer be rebuilt.
enum class LaterFailures {
    Refuse, // Fail, and leave the document as it was
    Keep,   // Go on without that feature. It stays in the history, marked with its error
};

struct CommandResult {
    bool ok = false;
    bool rolledBack = false;
    std::string commandName;
    std::string error;
    std::vector<std::string> affectedBodyIds;
    std::vector<std::string> affectedFeatureIds;
    /// Faces of boundary groups that this command removed, as "group: face ID". A load or
    /// support on such a face no longer acts on the body.
    std::vector<std::string> lostReferences;
    /// Features that worked before this command and cannot be rebuilt after it. When the command
    /// succeeded they stay in the history, marked with their error.
    std::vector<std::string> failedFeatureIds;
    /// What the rules of the document say about this command.
    std::vector<std::string> notes;

    [[nodiscard]] explicit operator bool() const noexcept { return ok; }

    static CommandResult Success(
        std::string name,
        std::vector<std::string> bodies = {},
        std::vector<std::string> features = {}) {
        CommandResult r;
        r.ok = true;
        r.rolledBack = false;
        r.commandName = std::move(name);
        r.affectedBodyIds = std::move(bodies);
        r.affectedFeatureIds = std::move(features);
        return r;
    }

    static CommandResult Failure(std::string name, std::string msg, bool wasRolledBack = true) {
        CommandResult r;
        r.ok = false;
        r.rolledBack = wasRolledBack;
        r.commandName = std::move(name);
        r.error = std::move(msg);
        return r;
    }
};

} // namespace spark3d::document
