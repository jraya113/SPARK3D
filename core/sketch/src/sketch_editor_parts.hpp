#pragma once

// What the files of the sketch editor share.

#include "sketch_geometry.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <algorithm>
#include <vector>

namespace spark3d::sketch::detail {

using document::SketchCurve;

inline constexpr double kTolerance = 1.0e-6;
inline constexpr const char* kProjected = "Projected edges, curves from equations and the origin stay where they are";

[[nodiscard]] inline bool IsRound(const SketchCurve& c) {
    return c.kind == SketchCurveKind::Circle || c.kind == SketchCurveKind::Arc;
}

[[nodiscard]] inline bool IsLine(const SketchCurve& c) {
    return c.kind == SketchCurveKind::Line;
}

[[nodiscard]] inline bool Contains(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

} // namespace spark3d::sketch::detail
