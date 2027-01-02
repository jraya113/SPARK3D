#pragma once

#include "annotation_commands.hpp"
#include "annotation_reports.hpp"
#include "annotation_view_commands.hpp"
#include "drawing_item_commands.hpp"
#include "drawing_sheet_commands.hpp"
#include "drawing_style_commands.hpp"
#include "drawing_symbol_commands.hpp"
#include "drawing_table_commands.hpp"
#include "drawing_view_commands.hpp"
#include "point_cloud_commands.hpp"
#ifdef SPARK3D_HAS_SKETCH
#include "sketch_constraint_commands.hpp"
#include "sketch_shape_commands.hpp"
#endif

#include <QObject>

namespace spark3d::ui::desktop {

/// The commands of the workspace that have classes of their own. Belongs to the workspace.
class WorkspaceCommands final : public QObject {
    Q_OBJECT

public:
    explicit WorkspaceCommands(DesktopWorkspace& workspace);

private:
    DesktopWorkspace& workspace_; // Before those that it is handed to

public:
    AnnotationCommands annotations{workspace_};
    AnnotationViewCommands annotationViews{workspace_};
    AnnotationReports annotationReports{workspace_};
    PointCloudCommands clouds{workspace_};
    DrawingViewCommands views{workspace_};
    DrawingItemCommands items{workspace_};
    DrawingSymbolCommands symbols{workspace_};
    DrawingStyleCommands styles{workspace_};
    DrawingTableCommands tables{workspace_};
    DrawingSheetCommands sheets{workspace_};
#ifdef SPARK3D_HAS_SKETCH
    SketchShapeCommands sketchShapes{workspace_};
    SketchConstraintCommands sketchConstraints{workspace_};
#endif
};

} // namespace spark3d::ui::desktop
