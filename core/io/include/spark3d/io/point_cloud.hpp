#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

namespace spark3d::io {

/// Points from a 3D scanner, often with a color each.
struct PointCloud {
    kernel::Vec3 origin{}; // The points count from here, because maps have places far away from zero
    std::vector<std::array<float, 3>> points; // mm
    std::vector<std::array<std::uint8_t, 3>> colors; // One for each point, or none
    kernel::BoundingBox bounds{};
    std::uint64_t pointsInFile = 0; // Can be more than are kept
};

struct PointCloudOptions {
    double unit = 1000.0;              // How many mm one unit of the file is. Scanners write meters
    std::size_t mostPoints = 10'000'000; // More are left out evenly
};

/// Reads .xyz, .txt, .csv, .asc, .pts, .ptx, .ply and .las. `goesOn` is asked with the share that is read, and
/// stops the reading with false.
[[nodiscard]] kernel::Result<PointCloud> ReadPointCloud(const std::filesystem::path& path, const PointCloudOptions& options = {},
                                                        const std::function<bool(double)>& goesOn = {});

/// The endings that ReadPointCloud knows, in lower case with the dot.
[[nodiscard]] const std::vector<std::string>& PointCloudEndings();

} // namespace spark3d::io
