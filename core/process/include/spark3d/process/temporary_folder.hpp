#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace spark3d::process {

/// A new, empty folder that is deleted with everything in it.
class TemporaryFolder {
public:
    /// The name starts with `prefix` and ends with a number that is not in use yet.
    explicit TemporaryFolder(std::string_view prefix);
    ~TemporaryFolder();
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    /// Empty when the folder could not be created.
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace spark3d::process
