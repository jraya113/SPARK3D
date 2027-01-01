#pragma once

#include "spark3d/document/model_checks.hpp"

#include <QString>

#include <filesystem>
#include <functional>
#include <vector>

namespace spark3d::ui::desktop {

/// Something that should be looked at before a file is released.
struct ReleaseFinding {
    QString text;
    bool isError = true; // Otherwise only a warning
};

/// Checks each document in the file: models against `rules`, for parts that overlap and for sketches that were left open, and
/// drawings for views without their files and for sheets without anything on them. Files of other programs have no findings.
/// With `released`, the folder of the file and all that it is made of, everything comes from there, as for the files that are
/// made at the release. Can run on any thread, takes long for large models, and stops early once `goesOn` says false.
[[nodiscard]] std::vector<ReleaseFinding> CheckForRelease(const std::filesystem::path& file, const std::vector<document::ModelCheck>& rules,
                                                          const std::function<bool()>& goesOn, const std::filesystem::path& released = {});

} // namespace spark3d::ui::desktop
