#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/sketch_data.hpp"

#include <string>
#include <vector>

namespace spark3d::sketch {

/// What one edit did to a sketch, to name it in Undo.
enum class SketchChange {
    None,
    AddedCurve,
    AddedCurves,
    AddedPoint,
    AddedDimension,
    AddedConstraint,
    AddedText,
    AddedPicture,
    ChangedDimension,
    RemovedDimension,
    RemovedConstraint,
    Removed, // Curves, points, texts or pictures
    Moved,
    Other,
};

[[nodiscard]] SketchChange ChangeBetween(const document::SketchData& before, const document::SketchData& after);

/// How much of the history of a document the steps of one sketch may take.
struct StepLimits {
    int most = 50;        // Half of what the document keeps
    double seconds = 0.7; // For building the model of every step
    double each = 0.0;    // How long one step takes. When it is 0, one more build finds that out.
};

/// Call it right after the document took a finished sketch in one step, with the versions that the sketch
/// went through, the oldest first and without the finished one. Puts the last of them into the history in
/// front of it, so that Undo goes back edit by edit. Older edits stay together in the first step.
///
/// The document ends in the state in which it was. When going through the steps leads to another one, or a
/// step takes too long, the history keeps the one step. Returns how many steps were added. An error means that
/// the document no longer has the finished sketch.
[[nodiscard]] kernel::Result<int> PutStepsInHistory(document::ICommandSession& session, const std::string& sketchId,
                                                    const std::vector<document::SketchData>& versions, const StepLimits& limits = {});

} // namespace spark3d::sketch
