#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <QColor>
#include <QString>

#include <functional>
#include <vector>

class QPainter;

namespace spark3d::ui::desktop {

/// How a sheet looks. A PDF file has everything in black.
struct SheetLook {
    QColor lines = Qt::black;      // The model
    QColor annotation = Qt::black; // Dimensions, notes, center lines and hatching
    double thinnest = 0.0;         // mm, so that thin lines do not vanish on the screen
    /// Another color for what belongs to this owner. An invalid color changes nothing.
    std::function<QColor(int owner)> highlight;
};

/// Draws a sheet. The painter works in millimetres from the upper left corner of the paper.
void PaintSheet(QPainter& painter, const drawing::SheetGraphics& sheet, const SheetLook& look);

/// Writes sheets to a PDF file with one page for each.
[[nodiscard]] kernel::Result<bool> WriteSheetsPdf(const std::vector<drawing::SheetGraphics>& sheets,
                                                  const QString& file, const QString& title);

} // namespace spark3d::ui::desktop
