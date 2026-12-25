#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// Read access to one body of the model while a feature is evaluated.
struct MoldedState; // See molded_features.hpp

struct BodyView {
    const kernel::Shape* shape = nullptr;
    const std::vector<FaceRef>* faces = nullptr;
    const std::vector<EdgeRef>* edges = nullptr;
    sheetmetal::OpenBendsPtr openBends{}; // The bends of a sheet that lie flat for now
    std::shared_ptr<const MoldedState> molded{}; // Of a MoldedPart
};

/// One change that a feature made to a body: what it joined or cut away.
struct ToolStep {
    kernel::BooleanOp op = kernel::BooleanOp::Fuse;
    kernel::Shape tool;
};

struct FeatureContext {
    std::function<BodyView(std::string_view bodyId)> findBody; // Null shape when there is none
    std::span<const FeatureNode> earlierFeatures;              // In history order
    /// The changes that an earlier feature made, for the features that repeat them.
    std::function<kernel::Result<std::vector<ToolStep>>(const std::string& featureId)> stepsOf;
    SpaceSolveFunction solveSpace{}; // For a 3D sketch with constraints
    kernel::Shape placed{};          // Of a component, when it was made ahead with others
    bool targetIsComponent = false; // Copies of it stay bodies of their own
};

/// A further body that a feature makes or changes, next to its main one.
struct OtherBody {
    std::string id;
    std::string name; // Of a new body
    kernel::Shape shape;
    std::optional<kernel::TopologyHistory> history; // For a body that was there before
};

struct FeatureOutcome {
    kernel::Shape shape; // Null when the feature leaves every body as it is
    std::vector<std::string> removedBodyIds;
    bool onlyMoved = false; // The same faces and edges in the same order, at another place
    /// Where the faces and edges of the target body went. Empty when that is not known.
    std::optional<kernel::TopologyHistory> history;
    std::optional<kernel::Plane3> plane; // Where a sketch or a work feature lies
    kernel::Shape curves{};              // Of a Sketch3D
    std::shared_ptr<const SpaceSketch> space{}; // Its contents, when an edge took some of its points along
    /// The new target body of a feature that also makes another body, which is then `shape`.
    kernel::Shape changedTarget{};
    /// What the feature did, when it knows that better than a comparison of the bodies would.
    std::vector<ToolStep> steps{};
    /// Copies of the target body, which stays as it is. Their faces and edges have the same order.
    /// Null for a copy that is left out.
    std::vector<kernel::Shape> copies{};
    /// IDs for the faces and edges of a new body, by index. They follow the ID of the body.
    const std::vector<std::string>* faceIds = nullptr;
    const std::vector<std::string>* edgeIds = nullptr;
    std::vector<std::string> newFaceIds{}, newEdgeIds{}; // The same for a feature that makes them itself
    std::vector<OtherBody> others{};
    std::vector<kernel::Plane3> frames{}; // For FeatureNode::frames. Of a pattern: where the copies are
    std::string bodyName{}; // Of `shape`, when it is new. Empty takes the name of the feature
    /// The bends of the target body that lie flat from now on, or null in it for none.
    std::optional<sheetmetal::OpenBendsPtr> openBends{};
    std::shared_ptr<const MoldedState> molded{}; // Of the target body, when a MoldedPart made it
};

/// True for the features evaluated here rather than in DocumentSession itself.
[[nodiscard]] bool IsShapeOperation(FeatureType type);

/// Computes what a feature makes of the current bodies, without changing them. Fails when the
/// feature would have no effect, so a command never reports success for nothing.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateShapeOperation(
    const FeatureNode& feature, const FeatureContext& context);

/// The same plane with its origin as close to the world origin as possible, so that a sketch stays
/// where it was drawn when the face around it changes size. Up in the sketch is up in the model.
[[nodiscard]] kernel::Plane3 SketchPlane(const kernel::Plane3& plane);

/// Where a hole or bolt on a flat face of `body` starts: at the offsets, or where the edges put it.
[[nodiscard]] kernel::Result<kernel::Vec3> PlaceHole(const FeatureNode& f, const BodyView& body, const kernel::Plane3& face);

/// Center, normal and a fixed in-plane X direction of a planar face.
[[nodiscard]] kernel::Plane3 PlaneOfFace(const kernel::FaceInfo& face);
/// The same for what stands at an offset on the face. Its origin does not move when a hole is cut.
/// `fromArea` is FeatureNode::placedFromArea.
[[nodiscard]] kernel::Plane3 PlacePlaneOf(const kernel::FaceInfo& face, bool fromArea = false);

} // namespace spark3d::document
