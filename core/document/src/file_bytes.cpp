#include "file_bytes.hpp"

#include "spark3d/document/component.hpp"

#include <array>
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

kernel::Result<bool> SaveEntries(
    const std::filesystem::path& path, package::Kind kind, const std::vector<package::Entry>& entries, const std::string& what,
    std::vector<package::PackedEntry> packed) {
    using Out = kernel::Result<bool>;
    std::string problem = package::PlaceOf(path).IsMain() ? std::string() : NeedPackage(package::FileOf(path));
    if (problem.empty()) {
        problem = package::SaveAt(path, kind, entries, std::move(packed));
    }
    return problem.empty() ? Out::Success(true) : Out::Failure("The " + what + " was not saved. " + problem);
}

kernel::Result<OpenedFile> OpenEntries(const std::filesystem::path& path, std::string_view mainEntry, const std::string& what) {
    using Out = kernel::Result<OpenedFile>;
    std::array<char, 4> start{};
    std::ifstream file(package::FileOf(path), std::ios::binary);
    if (!file) {
        return Out::Failure("Cannot open the file");
    }
    file.read(start.data(), start.size());
    if (!package::IsPackage({start.data(), start.size()})) {
        file.close();
        auto bytes = ReadBytes(path);
        if (!bytes) {
            return Out::Failure(bytes.error);
        }
        return package::IsTooDeep(bytes.value) ? Out::Failure("The " + what + " is damaged: its content cannot be read")
                                               : Out::Success({std::move(bytes.value), std::nullopt});
    }
    std::string problem;
    auto entries = package::OpenAt(path, &problem);
    if (!entries) {
        return Out::Failure(problem);
    }
    if (!entries->Has(mainEntry)) {
        return Out::Failure("This file is not a Spark Designer " + what);
    }
    auto text = entries->Read(mainEntry);
    return text ? Out::Success({std::move(*text), std::move(entries)})
                : Out::Failure("The " + what + " is damaged: its content cannot be unpacked");
}

std::string NameFrom(const std::filesystem::path& document, const std::string& file) {
    const auto here = package::PlaceOf(ComponentPath(ComponentFileName(document)));
    const auto there = package::PlaceOf(ComponentPath(ComponentFileName(PresentPath(file))));
    if (here.file == there.file) {
        return "#" + there.inside;
    }
    std::error_code failed;
    const auto relative = std::filesystem::proximate(package::AddressOf(there), here.file.parent_path(), failed);
    if (failed) {
        return file;
    }
    const auto name = relative.generic_u8string();
    return {name.begin(), name.end()};
}

} // namespace spark3d::document
