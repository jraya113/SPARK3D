#pragma once

#include "drawing_item_commands.hpp"
#include "drawing_sheet_commands.hpp"
#include "drawing_style_commands.hpp"
#include "drawing_symbol_commands.hpp"
#include "drawing_table_commands.hpp"
#include "drawing_view_commands.hpp"

#include <QObject>

namespace spark3d::ui::desktop {

/// The commands of the workspace that have classes of their own. Belongs to the workspace.
class WorkspaceCommands final : public QObject {
    Q_OBJECT

public:
    explicit WorkspaceCommands(DesktopWorkspace& workspace);

    DrawingViewCommands views;
    DrawingItemCommands items;
    DrawingSymbolCommands symbols;
    DrawingStyleCommands styles;
    DrawingTableCommands tables;
    DrawingSheetCommands sheets;
};

} // namespace spark3d::ui::desktop
