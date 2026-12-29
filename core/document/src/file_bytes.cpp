#include "file_bytes.hpp"

#include "spark3d/document/component.hpp"

#include <cstddef>
#include <fstream>
#include <system_error>
#include <utility>

namespace spark3d::document {

kernel::Result<std::string> ReadBytes(const std::filesystem::path& path) {
    using Out = kernel::Result<std::string>;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Out::Failure("Cannot open the file");
    }
    std::string bytes;
    std::string block(std::size_t{1} << 20, '\0');
    while (file.read(block.data(), static_cast<std::streamsize>(block.size())) || file.gcount() > 0) {
        bytes.append(block.data(), static_cast<std::size_t>(file.gcount()));
    }
    return file.bad() ? Out::Failure("Cannot read the file") : Out::Success(std::move(bytes));
}

kernel::Result<bool> WriteBytes(const std::filesystem::path& path, std::string_view bytes, const std::string& what, package::Backup backup) {
    using Out = kernel::Result<bool>;
    const std::string problem = package::WriteSafely(path, bytes, backup);
    return problem.empty() ? Out::Success(true) : Out::Failure("The " + what + " was not saved. " + problem);
}

std::string NameFrom(const std::filesystem::path& folder, const std::string& file) {
    std::error_code failed;
    const auto relative = std::filesystem::proximate(PresentPath(file), folder, failed);
    if (failed) {
        return file;
    }
    const auto name = relative.generic_u8string();
    return {name.begin(), name.end()};
}

} // namespace spark3d::document
