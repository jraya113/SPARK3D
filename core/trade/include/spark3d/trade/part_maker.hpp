#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/trade/outline.hpp"

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::trade {

/// Why something cannot be made, in words for the person. It never leaves this module.
struct TradeError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// Adds ordinary features to a document, at a place of its own: all points and directions count from there.
/// Throws TradeError when a feature does not work.
class PartMaker {
public:
    explicit PartMaker(document::ICommandSession& session, const kernel::Plane3& place = {});

    /// Each of these makes a new body and returns its ID.
    std::string Box(const std::string& name, const kernel::Vec3& corner, const kernel::Vec3& size);
    std::string Extrude(const std::string& name, const kernel::Plane3& plane, const Outline& outline, double height, double taperDeg = 0.0);

    /// These change a body. The outline is pushed along the normal of the plane.
    void Add(const std::string& name, const std::string& body, const kernel::Plane3& plane, const Outline& outline, double height, double taperDeg = 0.0);
    void Cut(const std::string& name, const std::string& body, const kernel::Plane3& plane, const Outline& outline, double height, double taperDeg = 0.0);
    /// Keeps only what lies inside
    void Keep(const std::string& name, const std::string& body, const kernel::Plane3& plane, const Outline& outline, double height);
    /// Adds the shape through outlines that lie one behind the other. Returns the ID of the feature.
    std::string AddLoft(const std::string& name, const std::string& body, const std::vector<std::pair<kernel::Plane3, Outline>>& sections);
    /// Copies of a feature around the round face of the body, evenly on a full circle
    void Repeat(const std::string& name, const std::string& body, const std::string& feature, int count);

    /// Returns the ID of the feature.
    std::string Sketch(const std::string& name, const kernel::Plane3& plane, const Outline& outline);
    /// As it is, with a check that it worked. Returns the ID of the feature.
    std::string Feature(const document::FeatureNode& feature);

    /// The bodies that were made here, in their order
    [[nodiscard]] const std::vector<std::string>& Bodies() const { return bodies_; }
    [[nodiscard]] document::ICommandSession& Session() { return session_; }
    [[nodiscard]] kernel::Plane3 InModel(const kernel::Plane3& plane) const;
    [[nodiscard]] kernel::Vec3 InModel(const kernel::Vec3& point) const;

private:
    std::string Push(const std::string& name, const kernel::Plane3& plane, const Outline& outline, double height, double taperDeg,
                     const std::string& body, kernel::BooleanOp how);
    std::string NewBody();
    [[nodiscard]] kernel::Vec3 Turned(const kernel::Vec3& direction) const;

    document::ICommandSession& session_;
    kernel::Plane3 place_;
    std::vector<std::string> bodies_;
};

/// A plane at a height, seen from above
[[nodiscard]] kernel::Plane3 LevelAt(double z, double x = 0.0, double y = 0.0);

} // namespace spark3d::trade
