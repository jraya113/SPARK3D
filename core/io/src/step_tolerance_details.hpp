#pragma once

#include "step_text.hpp"

#include "spark3d/io/step_annotation.hpp"

#include <map>
#include <optional>
#include <vector>

namespace spark3d::io {

/// Where an annotation is in a written file. 0 for what it does not have.
struct WrittenAnnotation {
    int callout = 0; // Its picture
    int plane = 0;
    int thing = 0; // The size, tolerance or datum, or a place on the part
    int model = 0; // That holds all pictures
};

/// Adds what Open CASCADE cannot write: further rows, a zone for each length or area, zones that stand out of the part
/// or lie more on one side, All Around, and All Over. Also takes out the angle of 0 that it gives to every round zone.
void AddToleranceDetails(StepFileText& file, const std::vector<StepAnnotation>& annotations, const std::vector<WrittenAnnotation>& written);

/// What Open CASCADE cannot read of a tolerance.
struct ToleranceInFile {
    bool allAround = false;
    std::optional<StepUnitArea> each;
    std::optional<double> outside;
    int upper = 0; // The row above it in its frame
    bool hasOwnSign = false;
    bool isMadeUp = false; // Only there so that Open CASCADE reads a datum
};
/// By the numbers of the tolerances. Takes out of the file what would keep Open CASCADE from reading them at all.
[[nodiscard]] std::map<int, ToleranceInFile> TakeToleranceDetails(StepFileText& file);

} // namespace spark3d::io
