#pragma once

#include "feature_schema.hpp"

#include "spark3d/document/command_session.hpp"

// Private to the commands: parts that take the same room, as they are or while a joint moves.
namespace spark3d::services::automation {

/// The overlaps between the bodies. With "joint", at every step of its motion, and the document stays as it is.
[[nodiscard]] json CheckCollisions(document::ICommandSession& session, const json& arguments);

} // namespace spark3d::services::automation
