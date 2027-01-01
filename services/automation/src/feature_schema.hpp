#pragma once

#include "spark3d/document/command_session.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>
#include <string>
#include <vector>

namespace spark3d::services::automation {

using json = nlohmann::json;

/// A mistake in what the caller asked for. The text goes to the caller.
struct ApiError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// Every kind of feature in a few words. With "types", what these kinds do, what they can refer to and their parameters.
[[nodiscard]] json DescribeFeatureTypes(const json& arguments);
/// The kind with this name, in upper or lower case. Throws when there is none.
[[nodiscard]] document::FeatureType TypeIn(const std::string& name);

/// A feature in the form that a command takes, so that it can be added again. `withGeometry` puts
/// in the contents of a sketch.
[[nodiscard]] json FeatureToJson(const document::FeatureNode& feature, bool withGeometry);

/// Changes `feature` by the given fields. Without a type yet, `fields` must have one.
void ApplyFields(document::FeatureNode& feature, const json& fields, const document::ICommandSession& session);

[[nodiscard]] std::string FindBody(const std::string& name, const document::ICommandSession& session);
[[nodiscard]] std::string FindFeature(const std::string& name, const document::ICommandSession& session);
/// Finds a face by its ID or its side, such as "top".
[[nodiscard]] std::string FindFace(const std::string& body, const std::string& name, const document::ICommandSession& session);

/// A number, or a formula with its present value.
struct NumberOrFormula {
    double value = 0.0;
    std::string formula;
};
[[nodiscard]] NumberOrFormula ReadNumber(const json& value, const std::string& what, const document::ICommandSession& session);

/// Draws the contents of a sketch from a list of shapes, with their sizes as dimensions.
[[nodiscard]] document::SketchData DrawShapes(const json& shapes, const kernel::Plane3& plane, const document::ICommandSession& session);

[[nodiscard]] json ToJson(const kernel::Vec3& v);
/// Reads [x, y, z]. `what` names it in the error.
[[nodiscard]] kernel::Vec3 VectorIn(const json& value, const std::string& what);
/// The plane that a command names by "plane" and "offset", or by "normal" and "origin".
[[nodiscard]] kernel::Plane3 PlaneFrom(const json& arguments);
[[nodiscard]] json FrameToJson(const kernel::Plane3& plane);
/// A point in space in the coordinates of a plane.
[[nodiscard]] kernel::Vec2 OnPlane(const kernel::Vec3& p, const kernel::Plane3& plane);
/// Without the noise of the last digits.
[[nodiscard]] double Tidy(double value);

} // namespace spark3d::services::automation
