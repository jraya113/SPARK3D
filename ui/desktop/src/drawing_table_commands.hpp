#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <QObject>
#include <QString>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The tables on a sheet, and the drawing of a harness.
class DrawingTableCommands final : public QObject {
    Q_OBJECT

public:
    explicit DrawingTableCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    void OnPartsList();
    void OnWeldTable();
    void OnCutTable();
    void OnHarnessSheet();
    void EditHarnessScale(int id);
    /// Adds a line to the revision table of the sheet, or changes one.
    void OnRevisionTable();
    void OnBendTable();
    void OnVersionsTable();
    void EditPartsList(int id);
    /// Asks for the cells of a table. 0 makes a new one.
    void EditCustomTable(int id);

private:
    friend class TableEditing; // The panel of a table with own texts
    /// A table that follows the model. Selects the one that is there already.
    void AddModelTable(drawing::TableKind kind, const QString& title);

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
