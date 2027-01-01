#pragma once

#include "assistant_connection.hpp"

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Gives AI programs, and the chat inside SPARK3D, the same tools for the document of a workspace.
class AssistantTools {
public:
    /// A connection that belongs to the workspace and is still off.
    [[nodiscard]] static AssistantConnection* Connect(DesktopWorkspace& workspace);
};

} // namespace spark3d::ui::desktop
