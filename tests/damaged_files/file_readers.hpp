#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Every reader of SPARK3D that takes files from other people, with good files to start from.
namespace spark3d::tests {

struct FileReader {
    std::string_view name;
    std::string_view ending; // Of its files, with the dot
    /// Files that it can read. May write into the folder.
    std::function<std::vector<std::string>(const std::filesystem::path& folder)> samples;
    /// Reads a file with these bytes. A damaged one may give an error, but no exception.
    /// Returns whether the file was accepted.
    std::function<bool(const std::string& bytes, const std::filesystem::path& file)> read;
    bool isSlow = false; // Its work is mostly done by Open CASCADE
    /// For some damaged files, Open CASCADE never comes to an end while it repairs the shape. Nothing can stop it there,
    /// so only the search tries them, which has a time limit.
    bool canHang = false;
};

[[nodiscard]] std::span<const FileReader> FileReaders();

void WriteBytes(const std::filesystem::path& file, std::string_view bytes);
[[nodiscard]] std::string ReadBytes(const std::filesystem::path& file);

} // namespace spark3d::tests
