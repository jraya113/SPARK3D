#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/render/vec.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <vector>

namespace spark3d::render {

/// A picture in linear light. The first row is the top one.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<Vec3f> pixels;

    [[nodiscard]] bool IsEmpty() const { return pixels.empty(); }
    [[nodiscard]] const Vec3f& At(int x, int y) const {
        return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
    }
};

/// A finished picture for a file or the screen: red, green, blue and opacity, one byte each.
struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

/// Reads a Radiance picture (.hdr), the common format for photographed surroundings.
[[nodiscard]] kernel::Result<Image> ReadHdr(std::istream& in);
[[nodiscard]] kernel::Result<Image> ReadHdr(const std::filesystem::path& file);

[[nodiscard]] float SrgbToLinear(float value);
[[nodiscard]] float LinearToSrgb(float value);

} // namespace spark3d::render
