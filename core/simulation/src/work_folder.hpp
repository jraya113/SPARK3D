#pragma once

#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace spark3d::simulation {

/// A new empty folder that is deleted with everything in it.
class WorkFolder {
public:
    WorkFolder() {
        std::random_device random;
        std::error_code ec;
        const auto root = std::filesystem::temp_directory_path(ec);
        for (int i = 0; i < 10 && path_.empty() && !ec; ++i) {
            const auto candidate = root / ("spark3d-study-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate, ec)) {
                path_ = candidate;
            }
        }
    }
    ~WorkFolder() {
        std::error_code ec;
        if (!path_.empty()) {
            std::filesystem::remove_all(path_, ec);
        }
    }
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace spark3d::simulation
