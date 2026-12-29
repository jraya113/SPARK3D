#pragma once

#include <cstdint>
#include <filesystem>

// Working out which lines of a large model are hidden takes long. This keeps what was found in a folder of this computer,
// so that a drawing which is opened again, or whose other models changed, has its views at once. They are found by the
// content of the bodies that a view shows, so what is there never gets out of date, and drawing files stay small.
namespace spark3d::drawing {

/// From now on, views are kept in this folder and read from there. The ones that were not used for the longest time are
/// deleted when they take more than `mostBytes`. An empty path ends it.
void KeepViewsIn(const std::filesystem::path& folder, std::uintmax_t mostBytes = 256ULL * 1024 * 1024);

/// Since the program was started
struct ViewCounts {
    int computed = 0;
    int read = 0;
};
[[nodiscard]] ViewCounts CountViews();

} // namespace spark3d::drawing
