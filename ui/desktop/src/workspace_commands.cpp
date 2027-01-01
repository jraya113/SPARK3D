#include "workspace_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

namespace spark3d::ui::desktop {

WorkspaceCommands::WorkspaceCommands(DesktopWorkspace& workspace)
    : QObject(&workspace),
      views(workspace),
      items(workspace),
      symbols(workspace),
      styles(workspace),
      tables(workspace),
      sheets(workspace) {}

} // namespace spark3d::ui::desktop
