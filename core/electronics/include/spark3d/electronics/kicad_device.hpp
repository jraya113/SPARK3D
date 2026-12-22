#pragma once

#include "spark3d/electronics/device.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::electronics {

struct DevicePart {
    std::string name; // The reference of a component, or "Board"
    kernel::Shape shape;
};

struct DeviceModel {
    Device device;
    std::vector<DevicePart> parts; // The board comes first
    /// Components with pins that have no 3D model in KiCad.
    std::vector<std::string> withoutShape;
};

/// Makes a device from a KiCad board. Runs KiCad, which can take a minute for a large board, and
/// can be called from any thread. An empty program path uses the installed KiCad.
[[nodiscard]] kernel::Result<DeviceModel> ImportKicadDevice(
    const std::filesystem::path& board, const std::filesystem::path& program = {});

} // namespace spark3d::electronics
