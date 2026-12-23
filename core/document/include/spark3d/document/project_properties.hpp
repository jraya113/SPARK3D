#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <string_view>

namespace spark3d::document {

/// The record of a session that holds what a document says about itself.
inline constexpr std::string_view kProjectRecord = "project";

struct ProjectProperties {
    std::string partNumber; // Empty: the name of the file
    std::string revision;
    std::string title;
    std::string description;
    std::string comments;

    bool operator==(const ProjectProperties&) const = default;
};

/// From the text of the record. An unreadable one counts as empty.
[[nodiscard]] ProjectProperties ParseProjectProperties(std::string_view text);
/// One step for Undo.
CommandResult StoreProjectProperties(ICommandSession& session, const ProjectProperties& properties);

} // namespace spark3d::document
