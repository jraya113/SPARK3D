#pragma once

// The steps of Compose, which draws a sheet.

#include "spark3d/drawing/sheet_graphics.hpp"

#include <vector>

namespace spark3d::drawing {

// In draw_views.cpp
/// The lines, hatches and label of a view.
void DrawView(const Sheet& sheet, const View& view, const ViewGeometry& geometry, DimensionStandard standard, SheetGraphics& out);
/// Shows in the parent view where a section or detail view comes from.
void DrawOrigin(const Drawing& drawing, const View& parent, const View& view, SheetGraphics& out);

// In draw_dimensions.cpp
void DrawDimension(const View& view, const ViewGeometry& geometry, const Dimension& dimension, SheetGraphics& out);

// In line_gaps.cpp
/// Makes gaps where the extension lines of dimensions that want it cross the lines of others.
void ClearCrossings(const Sheet& sheet, std::vector<Stroke>& strokes);

} // namespace spark3d::drawing
