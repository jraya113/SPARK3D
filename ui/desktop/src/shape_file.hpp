#pragma once

#include <QStringList>

#include <filesystem>
#include <string>

namespace spark3d::ui::desktop {

inline constexpr const char* kNoShape = "shape1 none"; // For a file that cannot be compared, such as an assembly

/// The kinds of files that have exact shapes, in small letters.
[[nodiscard]] QStringList ShapeFileEndings();
/// Describes the shape in a file for recognition::SignatureFrom, or gives kNoShape. Runs on any thread and reads nothing
/// but this file.
[[nodiscard]] std::string DescribeShapeFile(const std::filesystem::path& path);

} // namespace spark3d::ui::desktop
