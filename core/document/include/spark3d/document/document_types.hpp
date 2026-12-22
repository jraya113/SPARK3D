#pragma once

#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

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
};

/// Values of the `choice` parameters. They are stored as numbers in saved documents, so append
/// new entries and never reorder them.
enum class StandardPlane { YZ, XZ, XY };
enum class StandardAxis { X, Y, Z };
enum class MateKind { Mate, Flush, Angle };
enum class JointKind { Rigid, Rotational, Slider, Cylindrical };
enum class ThreadStandard { IsoMetric, AnsiUnified };
enum class ExtrudeSide { AlongNormal, AgainstNormal, BothSides };

/// Values of the "axisLine" parameter that stand for the axes of the sketch itself. Any other
/// value is the ID of a line in the sketch.
inline constexpr int kSketchAxisU = 0;
inline constexpr int kSketchAxisV = -1;

struct FeatureNode {
    std::string id;
    std::string name;
    FeatureType type = FeatureType::Box;
    std::string outputBodyId;
    std::string targetBodyId;
    std::string toolBodyId;
    std::vector<std::string> toolBodyIds; // Further bodies used by a feature with many inputs
    std::string toolFaceId;               // Face on toolBodyId
    std::string referenceFeatureId;       // Work plane, work axis or sketch used by this feature
    std::vector<std::string> targetEdgeIds;
    std::vector<std::string> targetFaceIds;
    std::string targetFaceId;
    kernel::BooleanOp booleanOp = kernel::BooleanOp::Fuse;
    kernel::Vec3 origin{};
    kernel::Vec3 direction{0.0, 0.0, 1.0};
    kernel::Plane3 plane{};
    std::vector<kernel::Vec2> polygon;
    std::map<std::string, double> parameters;
    bool suppressed = false;
    /// OCCT BREP text of an ImportedBody. Shared, so that undo steps do not copy it.
    std::shared_ptr<const std::string> importedBrep;
    /// The contents of a Sketch. The document keeps `plane` at the place the sketch lies on.
    std::shared_ptr<const SketchData> sketch;
};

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
