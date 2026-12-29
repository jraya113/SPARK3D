#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Finds the entries of a ZIP file, in the memory or on the disk, without reading the entries themselves.
namespace spark3d::package {

/// The bytes of a ZIP file. One on the disk is opened for each part that is read and closed again, so that
/// Windows lets others replace it meanwhile.
class ZipSource {
public:
    explicit ZipSource(std::string_view bytes) : bytes_(bytes), size_(bytes.size()) {}
    /// The size is 0 when the file cannot be read.
    explicit ZipSource(std::filesystem::path file);

    [[nodiscard]] std::uint64_t Size() const { return size_; }
    [[nodiscard]] bool IsInMemory() const { return file_.empty(); }
    /// Empty when the file has no such bytes. `room` takes them when they come from the disk.
    [[nodiscard]] std::optional<std::string_view> At(std::uint64_t start, std::uint64_t count, std::string& room) const;

private:
    std::string_view bytes_;
    std::filesystem::path file_;
    std::uint64_t size_ = 0;
};

struct ZipItem {
    std::string name;
    int method = 0; // -1 when it is encrypted
    std::uint32_t crc = 0;
    std::uint64_t size = 0;
    std::uint64_t packedSize = 0;
    std::uint64_t header = 0; // Where it starts
};

inline constexpr int kStored = 0;
inline constexpr int kDeflated = 8;

/// Empty when this is not a whole ZIP file.
[[nodiscard]] std::optional<std::vector<ZipItem>> ReadDirectory(const ZipSource& zip);

/// The packed bytes of an entry. Empty when they are not where the directory says.
[[nodiscard]] std::optional<std::string_view> PackedBytes(const ZipSource& zip, const ZipItem& item, std::string& room);

} // namespace spark3d::package
