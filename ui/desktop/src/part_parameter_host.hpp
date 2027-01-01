#pragma once

#include "spark3d/ui/desktop/desktop_workspace.hpp"

namespace spark3d::ui::desktop {

/// Gives PartParameterController what it needs from the window with the documents.
class DesktopWorkspace::PartParameterHost {
public:
    static void Build(DesktopWorkspace& workspace);
    /// After a document was closed: gives up the parts that only this one had changed.
    static void DropUnused(DesktopWorkspace& workspace);
};

} // namespace spark3d::ui::desktop
