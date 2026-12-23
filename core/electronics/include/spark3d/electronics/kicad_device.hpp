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
    kernel::Vec2 middle{}; // Of the board outline, in the model
};

/// Makes a device from a KiCad board. Runs KiCad, which can take a minute for a large board, and
/// can be called from any thread. An empty program path uses the installed KiCad.
[[nodiscard]] kernel::Result<DeviceModel> ImportKicadDevice(
    const std::filesystem::path& board, const std::filesystem::path& program = {});

/// The same for a board that was imported before as `before`, with the middle of its outline at
/// `middle`. What did not change on the board gets the same place in the model again.
[[nodiscard]] kernel::Result<DeviceModel> ImportKicadDevice(
    const std::filesystem::path& board, const std::filesystem::path& program, const Device& before, const kernel::Vec2& middle);

} // namespace spark3d::electronics
