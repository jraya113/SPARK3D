#include "workspace_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

namespace spark3d::ui::desktop {

WorkspaceCommands::WorkspaceCommands(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {}

} // namespace spark3d::ui::desktop
