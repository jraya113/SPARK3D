#pragma once

#include "spark3d/recognition/feature_recognition.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::recognition {

/// The steps of a part that another program saved, as features.
struct RebuiltHistory {
    /// The features up to the first step that could not be rebuilt. They have IDs, and they all work
    /// on the same body.
    std::vector<document::FeatureNode> features;
    int steps = 0;      // How many steps of the file shape the body
    int rebuilt = 0;    // How many of them are in `features`
    int suppressed = 0; // Steps that the file has switched off, or that change nothing. They are left out
    /// True when all steps were rebuilt and the body is the same as the one in the file.
    bool complete = false;
    Comparison comparison; // Only filled in when all steps were rebuilt
    std::string problemStep; // The name of the step where it stopped, or empty
    std::string problem;     // Why it is not complete
};

/// Rebuilds the steps that cadmpeg found in a native file, given as its JSON text (CADIR), and
/// compares the result with the solid that the file holds. Fails when there are no steps at all.
[[nodiscard]] kernel::Result<RebuiltHistory> RebuildHistory(
    std::string_view cadir, const kernel::Shape& original, const RecognitionOptions& options = {});

} // namespace spark3d::recognition
