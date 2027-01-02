#pragma once

#include "step_tolerance_details.hpp"

#include "spark3d/io/io_types.hpp"

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::io {

/// Adds to a file of Open CASCADE what that cannot write: views, details of tolerances, the words of texts, and the number
/// and revision of a part. The pictures of the annotations have marks with their places in `document`, see `WithMark`.
[[nodiscard]] std::string CompleteStepFile(std::string text, const AssemblyDocument& document);

/// A file that Open CASCADE can read completely, and what it would not tell.
struct PreparedStepFile {
    std::string text;                         // The pictures have marks with their numbers.
    std::map<int, ToleranceInFile> tolerances; // By their numbers
    std::vector<StepView> views;              // With the numbers of the pictures
};
/// Nothing for a file that has no annotations. It is read as it is.
[[nodiscard]] std::optional<PreparedStepFile> PrepareStepFile(std::string text);

} // namespace spark3d::io
