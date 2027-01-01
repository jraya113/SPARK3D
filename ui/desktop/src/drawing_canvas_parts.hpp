#pragma once

// What the files of the drawing canvas share.

#include "drawing_canvas.hpp"
#include "spark3d/drawing/arrange.hpp"

#include <cmath>
#include <optional>

namespace spark3d::ui::desktop::detail {

using kernel::Vec2;
using Tool = DrawingCanvas::Tool;

[[nodiscard]] inline Vec2 Minus(const Vec2& a, const Vec2& b) { return {a.u - b.u, a.v - b.v}; }

[[nodiscard]] inline double Length(const Vec2& a) { return std::hypot(a.u, a.v); }

[[nodiscard]] inline bool PlacesSymbol(Tool tool) {
    return tool == Tool::Balloon || tool == Tool::Datum || tool == Tool::SurfaceTexture || tool == Tool::GeometricTolerance || tool == Tool::Weld ||
           tool == Tool::OwnSymbol;
}

[[nodiscard]] inline std::optional<drawing::SetKind> SetOf(Tool tool) {
    switch (tool) {
    case Tool::Baseline: return drawing::SetKind::Baseline;
    case Tool::Chain: return drawing::SetKind::Chain;
    case Tool::Ordinate: return drawing::SetKind::Ordinate;
    default: return std::nullopt;
    }
}

[[nodiscard]] inline std::optional<drawing::CenterKind> CenterOf(Tool tool) {
    switch (tool) {
    case Tool::CenterMark: return drawing::CenterKind::Mark;
    case Tool::CenterLine: return drawing::CenterKind::Line;
    case Tool::HoleCircle: return drawing::CenterKind::Pattern;
    default: return std::nullopt;
    }
}

[[nodiscard]] inline std::optional<drawing::SketchKind> SketchOf(Tool tool) {
    switch (tool) {
    case Tool::SheetLine: return drawing::SketchKind::Line;
    case Tool::SheetRectangle: return drawing::SketchKind::Rectangle;
    case Tool::SheetCircle: return drawing::SketchKind::Circle;
    case Tool::SheetArc: return drawing::SketchKind::Arc;
    case Tool::Cloud: return drawing::SketchKind::Cloud;
    case Tool::RevisionTag: return drawing::SketchKind::Tag;
    default: return std::nullopt;
    }
}

} // namespace spark3d::ui::desktop::detail
