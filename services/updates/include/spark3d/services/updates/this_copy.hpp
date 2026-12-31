#pragma once

#include "spark3d/services/updates/release.hpp"

#include <QString>

#include <optional>

namespace spark3d::services::updates {

/// The version that this program was released as. Nothing when somebody built it without the CMake variable
/// SPARK3D_RELEASE, because it can then have changes that no release has.
[[nodiscard]] std::optional<Version> OwnVersion();

/// How the program in this folder came onto the computer
[[nodiscard]] Kind KindOf(const QString& programFolder);

} // namespace spark3d::services::updates
