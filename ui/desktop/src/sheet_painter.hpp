#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <QColor>
#include <QRectF>
#include <QString>
#include <QTransform>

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

/// Puts a sheet on paper of another size, all in mm from the upper left corner of the paper: at its true size in
/// the middle when the paper is large enough, or else as large as the printer can reach. PaintSheet goes on from there.
[[nodiscard]] QTransform OnPaper(const drawing::SheetGraphics& sheet, const QRectF& paper, const QRectF& printable);

/// Writes sheets to a PDF file with one page for each.
[[nodiscard]] kernel::Result<bool> WriteSheetsPdf(const std::vector<drawing::SheetGraphics>& sheets,
                                                  const QString& file, const QString& title);

} // namespace spark3d::ui::desktop
