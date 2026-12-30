#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <optional>
#include <vector>

namespace spark3d::sketch {

class SketchEditor;

/// Constraints that cannot all hold. Without any one of them, the others can.
struct SketchConflict {
    document::SketchData sketch;  // As the user wants it, with the conflict in it
    std::vector<int> constraints; // The IDs in it, the newest first
    int cause = 0;                // The constraint of these that the last edit added or changed, or 0
    bool isNew = false;           // The last edit added the cause
};

enum class ConflictFix {
    Remove,
    MakeDriven, // Only of a dimension. It goes on showing the size
};

/// The constraints of the sketch that contradict each other, or nothing when they fit. Those near
/// `cause` count first, because there is often more than one set.
[[nodiscard]] std::vector<int> FindConflictingConstraints(const document::SketchData& sketch, int cause = 0);

/// What stands against the edit that was refused last, or against the sketch itself when it does not
/// solve, as after a change of a parameter or of the model.
[[nodiscard]] std::optional<SketchConflict> FindConflict(const SketchEditor& editor);

/// The sketch of the conflict without one of its constraints. It may still have another conflict.
[[nodiscard]] document::SketchData AfterFix(const SketchConflict& conflict, int constraint, ConflictFix fix);

} // namespace spark3d::sketch
