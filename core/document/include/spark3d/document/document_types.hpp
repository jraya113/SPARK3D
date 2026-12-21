#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <map>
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
};

struct FeatureNode {
    std::string id;
    std::string name;
    FeatureType type = FeatureType::Box;
    std::string outputBodyId;
    std::string targetBodyId;
    std::string toolBodyId;
    std::vector<std::string> targetEdgeIds;
    std::string targetFaceId;
    kernel::BooleanOp booleanOp = kernel::BooleanOp::Fuse;
    kernel::Vec3 origin{};
    kernel::Vec3 direction{0.0, 0.0, 1.0};
    kernel::Plane3 plane{};
    std::vector<kernel::Vec2> polygon;
    std::map<std::string, double> parameters;
    bool suppressed = false;
};

struct BodySummary {
    std::string id;
    std::string name;
    int faceCount = 0;
    int edgeCount = 0;
    double volume = 0.0;
    kernel::BoundingBox bounds{};
};

struct FaceRef {
    std::string id;          // Stable ID, e.g. "body_1/face/0"
    int currentIndex = -1;   // Current OCCT TopExp index
    kernel::FaceInfo info{};
};

struct EdgeRef {
    std::string id;          // Stable ID, e.g. "body_1/edge/0"
    int currentIndex = -1;   // Current OCCT TopExp index
    kernel::EdgeInfo info{};
};

struct CommandResult {
    bool ok = false;
    bool rolledBack = false;
    std::string commandName;
    std::string error;
    std::vector<std::string> affectedBodyIds;
    std::vector<std::string> affectedFeatureIds;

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
