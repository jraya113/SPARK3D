#pragma once

#include "feature_schema.hpp"

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>

// Private to the commands: the faces and edges of a body as JSON.
namespace spark3d::services::automation {

[[nodiscard]] json BoxToJson(const kernel::BoundingBox& box);

/// The text in this field. Throws when it is missing.
[[nodiscard]] std::string TextOf(const json& arguments, const char* name);
/// The named body, or the only one there is.
[[nodiscard]] std::string BodyOf(const json& arguments, const document::ICommandSession& session);

/// All faces of a body, or with "edge" those that meet at it
[[nodiscard]] json ListFaces(document::ICommandSession& session, const json& arguments);
/// All edges of a body, or with "face" those around it
[[nodiscard]] json ListEdges(document::ICommandSession& session, const json& arguments);
/// `info` as one of the edges of `body`. Its "middle" lies on the edge.
[[nodiscard]] json EdgeToJson(const kernel::EdgeInfo& info, const kernel::Shape& body);

} // namespace spark3d::services::automation
