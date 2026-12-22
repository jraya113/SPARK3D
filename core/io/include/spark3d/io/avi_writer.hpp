#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace spark3d::io {

/// Writes a video whose frames are JPEG pictures (Motion JPEG) to an AVI file. Common video players
/// can show it and video programs can convert it, without a video library in SPARK3D.
class AviWriter {
public:
    /// Every frame must have this size. Fails when the file cannot be written.
    static kernel::Result<AviWriter> Create(const std::filesystem::path& file, int width, int height, int framesPerSecond);

    /// Adds one JPEG file as the next frame. Returns what went wrong, or an empty text.
    [[nodiscard]] std::string AddFrame(std::span<const std::uint8_t> jpeg);
    /// Ends the file. Without this call it cannot be played.
    [[nodiscard]] std::string Finish();

private:
    struct IndexEntry {
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };
    void WriteHeader();
    void Write32(std::uint32_t value);
    void Write16(std::uint16_t value);
    void WriteTag(const char* tag);

    std::ofstream file_;
    int width_ = 0;
    int height_ = 0;
    int framesPerSecond_ = 0;
    std::uint64_t written_ = 0;    // Bytes in the list of frames
    std::uint32_t largest_ = 0;    // Bytes of the largest frame
    std::vector<IndexEntry> index_;
};

} // namespace spark3d::io
