#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <QObject>

#include <optional>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The sheets of a drawing, their paper and their templates.
class DrawingSheetCommands final : public QObject {
    Q_OBJECT

public:
    explicit DrawingSheetCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    void OnNewSheet();
    void OnDeleteSheet();
    void OnSheetSetup();
    void OnEditSheet();
    /// Nothing was asked about the drawing yet, and nothing is on it.
    [[nodiscard]] bool IsDrawingUntouched() const;
    std::optional<drawing::Drawing> AskForPaper(bool asksForUnit);
    /// Asks for the paper and makes the drawing new. False when the user cancels.
    bool StartDrawing();
    /// The sheet of a new document: the standard one, or from the template that the user chose for it.
    [[nodiscard]] drawing::Drawing FreshDrawing() const;
    void OnOpenTemplate();
    void OnSaveTemplate();
    void OnTitleBlock();

private:
    friend class SheetPanel; // The panel of a sheet of a drawing
    void EditSheet(bool withDrawing);
    /// The template that the user starts new drawings with, or nothing.
    [[nodiscard]] std::optional<drawing::Drawing> StartTemplate() const;

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
