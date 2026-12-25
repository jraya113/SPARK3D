#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/recognition/feature_recognition.hpp"

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::recognition {

/// The step that made a body from the surfaces of a scan, or empty.
[[nodiscard]] std::string ScanSolidOf(const document::ICommandSession& session, std::string_view bodyId);

struct ScanRecognition {
    Recognition found;
    double slack = 0.0;                           // How far sizes were allowed to change, in mm
    std::vector<std::string> replacedFeatureIds{}; // The steps that `found` takes the place of, the solid first
    /// How far the new part is from the scan, in mm, at 98 of 100 points. Below 0 when it is unknown.
    double fromScan = -1.0;
};

struct ScanRecognitionOptions {
    std::vector<double> roundTo{1.0, 0.5, 0.25, 0.1, 0.05, 0.01};
    double secondsAtMost = 40.0;
    const std::atomic<bool>* cancelled = nullptr; // Set it to true to stop. The search then fails
};

/// Runs RecognizeFeatures on a solid that was made from a scan, without changing the document. The measured
/// sizes become round ones, as far as the errors of the scan allow. The rounded edges that Make Solid added belong to it.
[[nodiscard]] kernel::Result<ScanRecognition> RecognizeScan(const document::ICommandSession& session, std::string_view scanSolidId,
                                                            const ScanRecognitionOptions& options = {});

/// Puts the features in the place of the solid, and removes the surfaces that nothing needs any more. The scan
/// stays. On an error `session` may be half changed, so work on a copy.
[[nodiscard]] document::CommandResult UseScanFeatures(document::ICommandSession& session, const ScanRecognition& recognition);

} // namespace spark3d::recognition
