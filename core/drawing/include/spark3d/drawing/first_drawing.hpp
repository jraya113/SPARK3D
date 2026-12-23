#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <cstddef>
#include <vector>

namespace spark3d::drawing {

struct FirstDrawingOptions {
    bool isometric = true;
    bool hiddenLines = true;
    bool sizes = true;     // The dimensions that the views need
    bool holeNotes = true; // Size, depth, thread and count of each kind of hole
    bool partsList = true; // With balloons, for a model of several parts
};

/// What was put on the sheet.
struct FirstDrawing {
    std::vector<int> views; // The front comes first
    int dimensions = 0;
    int notes = 0;
    int balloons = 0;
    bool isCrowded = false; // Some things lie on each other even at the smallest usual scale
};

/// `base` turned so that it shows most of the part: the side with the most holes and edges, or a long round part
/// lying level. An assembly keeps its front.
[[nodiscard]] View BestFront(const Sheet& sheet, const Model& model, const View& base, bool isAssembly);

/// Fills the empty sheet with this index: the best front view, the views beside it that say something new, and what `options`
/// asks for, at the largest usual scale that leaves room for all of it. `base` says what the views show and how.
/// While views are worked out in the background the result is a first guess, so call it again when none waits.
[[nodiscard]] kernel::Result<FirstDrawing> MakeFirstDrawing(Drawing& drawing, std::size_t index, const Model& model, const DocumentInfo& info,
                                                            const View& base, const FirstDrawingOptions& options);

} // namespace spark3d::drawing
