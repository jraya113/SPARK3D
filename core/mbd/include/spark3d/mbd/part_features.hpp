#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/drawing/view_geometry.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::mbd {

using kernel::Vec2;
using kernel::Vec3;

/// A face or an edge of a body, by the IDs that the document gives them.
struct Reference {
    std::string body;
    std::string item;
    bool edge = false;
    auto operator<=>(const Reference&) const = default;
};

/// What a face or an edge is, as far as sizes and tolerances are concerned.
struct Feature {
    enum class Shape { Plane,
                       Cylinder,
                       Cone,
                       Sphere,
                       Torus,
                       StraightEdge,
                       RoundEdge,
                       Other };
    Shape shape = Shape::Other;
    Vec3 point{};     // On the plane, the axis or the edge, or the center
    Vec3 direction{}; // The outer normal of a plane, or the axis, or the way of a straight edge
    double radius = 0.0;
    double halfAngle = 0.0; // Of a cone, between its axis and its side, in radians
    Vec3 tip{};             // Of a cone, where its sides meet
    double sweep = 0.0;   // Of a cylinder or round edge around its axis, in radians
    bool inside = false;  // Of a round face: the material is around it, as in a hole
    Vec3 middle{};        // A point in the middle of the face or edge, on it
    std::vector<Vec3> outline; // Points along its boundary
    double area = 0.0;

    [[nodiscard]] bool IsRound() const {
        return shape == Shape::Cylinder || shape == Shape::Cone || shape == Shape::Sphere || shape == Shape::Torus || shape == Shape::RoundEdge;
    }
    /// Has an axis that a datum or a tolerance can stand for.
    [[nodiscard]] bool HasAxis() const { return shape == Shape::Cylinder || shape == Shape::Cone || shape == Shape::RoundEdge; }
};

/// Looks up the faces and edges of a document as it is now. It keeps what it has worked out, and does
/// not notice later changes. Not for use by several threads at once.
class PartFeatures {
public:
    explicit PartFeatures(const document::ICommandSession& session);
    ~PartFeatures();
    PartFeatures(const PartFeatures&) = delete;
    PartFeatures& operator=(const PartFeatures&) = delete;

    /// Null when the document no longer has it.
    [[nodiscard]] const Feature* Find(const Reference& reference) const;
    /// The point of the face or edge that is nearest to `at`, or `at` itself when it is gone.
    [[nodiscard]] Vec3 Nearest(const Reference& reference, const Vec3& at) const;
    /// The face or edge itself. Null when the document no longer has it.
    [[nodiscard]] kernel::Shape ShapeOf(const Reference& reference) const;
    [[nodiscard]] const std::vector<Reference>& Faces() const { return faces_; }
    /// Whether two faces belong to one piece. A body holds several when Mirror or a pattern repeats it.
    [[nodiscard]] bool AreOnOnePiece(const Reference& face, const Reference& other) const;
    /// The round hole whose narrowest wall this face is, with its counterbore, countersink and thread. Null for any other.
    [[nodiscard]] const drawing::Hole* HoleAt(const Reference& wall) const;
    /// Around all bodies.
    [[nodiscard]] const kernel::BoundingBox& Box() const { return box_; }
    /// Millimeters in the unit that the document shows.
    [[nodiscard]] double Unit() const { return unit_; }

private:
    struct Body;
    std::map<std::string, std::unique_ptr<Body>> bodies_;
    std::vector<Reference> faces_;
    kernel::BoundingBox box_;
    double unit_ = 1.0;
    mutable std::map<Reference, std::unique_ptr<Feature>> known_;
    mutable std::map<Reference, std::optional<drawing::Hole>> holes_;
};

/// The same axis, and for cylinders also the same radius: the halves of one hole, for example.
[[nodiscard]] bool SameRoundFeature(const Feature& a, const Feature& b);

} // namespace spark3d::mbd
