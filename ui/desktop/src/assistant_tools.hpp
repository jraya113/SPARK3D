#pragma once

#include "assistant_connection.hpp"

#include <cstdint>
#include <memory>
#include <vector>

class QJsonObject;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Gives AI programs, and the chat inside SPARK3D, the same tools for the document of a workspace.
class AssistantTools {
public:
    /// A connection that belongs to the workspace and is still off.
    [[nodiscard]] static AssistantConnection* Connect(DesktopWorkspace& workspace);

private:
    /// The document with a change that the window does not show yet.
    struct ChangedDocument {
        std::unique_ptr<document::ICommandSession> copy;
        std::uint64_t before = 0; // What the change was made to
    };

    /// The tools that start documents, place parts in assemblies and import files.
    [[nodiscard]] static std::vector<services::mcp::ExtraTool> PartTools(DesktopWorkspace& workspace, const AssistantConnection::Host& host);
    [[nodiscard]] static services::mcp::ToolAnswer NewDocument(DesktopWorkspace& workspace, const QJsonObject& input);
    [[nodiscard]] static services::mcp::ToolAnswer PlacePart(DesktopWorkspace& workspace, const QJsonObject& input);
    [[nodiscard]] static services::mcp::ToolAnswer ImportFile(DesktopWorkspace& workspace, const QJsonObject& input, ChangedDocument& changed);
};

} // namespace spark3d::ui::desktop
