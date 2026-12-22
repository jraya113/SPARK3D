#pragma once

#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace spark3d::electronics {

/// A new, empty folder that is deleted with everything in it.
class TemporaryFolder {
public:
    explicit TemporaryFolder(const std::string& prefix) {
        std::error_code ec;
        const std::filesystem::path root = std::filesystem::temp_directory_path(ec);
        std::random_device random;
        for (int attempt = 0; !ec && attempt < 100; ++attempt) {
            const std::filesystem::path candidate = root / (prefix + std::to_string(random()));
            if (std::filesystem::create_directory(candidate, ec)) {
                path_ = candidate;
                return;
            }
        }
    }
    ~TemporaryFolder() {
        if (!path_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path_, ec);
        }
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    /// Empty when the folder could not be created.
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace spark3d::electronics
