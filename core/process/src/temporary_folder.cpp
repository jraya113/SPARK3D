#include "spark3d/process/temporary_folder.hpp"

#include <random>
#include <system_error>

namespace spark3d::process {

namespace fs = std::filesystem;

TemporaryFolder::TemporaryFolder(std::string_view prefix) {
    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec);
    std::random_device random;
    for (int attempt = 0; !ec && attempt < 100; ++attempt) {
        const fs::path candidate = root / (std::string(prefix) + std::to_string(random()));
        if (fs::create_directory(candidate, ec)) {
            path_ = candidate;
            return;
        }
    }
}

TemporaryFolder::~TemporaryFolder() {
    if (!path_.empty()) {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
}

} // namespace spark3d::process
