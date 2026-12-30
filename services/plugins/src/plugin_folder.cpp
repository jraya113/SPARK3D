#include "spark3d/services/plugins/plugin_folder.hpp"

#include "spark3d/package/package.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace spark3d::services::plugins {

namespace {

namespace fs = std::filesystem;
using Done = kernel::Result<bool>;

constexpr std::uint64_t kLargestZip = 64ULL * 1024ULL * 1024ULL;

/// Nothing when the file is no normal one, which includes links, or is larger than `most`.
std::optional<std::string> ReadWhole(const fs::path& file, std::uint64_t most) {
    std::error_code error;
    if (!fs::is_regular_file(fs::symlink_status(file, error)) || error) {
        return std::nullopt;
    }
    const auto size = fs::file_size(file, error);
    if (error || size > most) {
        return std::nullopt;
    }
    std::string content(static_cast<std::size_t>(size), '\0');
    std::ifstream in(file, std::ios::binary);
    if (!in.read(content.data(), static_cast<std::streamsize>(content.size()))) {
        return std::nullopt;
    }
    return content;
}

bool WriteWhole(const fs::path& file, const std::string& content) {
    std::ofstream out(file, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    return !out.fail();
}

kernel::Result<Plugin> OpenFolder(const fs::path& folder) {
    return ReadPlugin([&folder](const std::string& name, std::size_t most) { return ReadWhole(folder / name, most); });
}

kernel::Result<Plugin> OpenZip(const fs::path& file) {
    const auto bytes = ReadWhole(file, kLargestZip);
    const auto zip = bytes ? package::Reader::Open(*bytes) : std::nullopt;
    if (!zip || zip->UnpackedSize() > kLargestZip) {
        return kernel::Result<Plugin>::Failure("This is not a ZIP file of a plugin");
    }
    if (!zip->Has("plugin.json")) {
        return kernel::Result<Plugin>::Failure("The ZIP file has no plugin.json at its top. Unpack it and choose the folder with that file");
    }
    return ReadPlugin([&zip](const std::string& name, std::size_t most) {
        auto content = zip->Read(name);
        return content && content->size() <= most ? std::move(content) : std::nullopt;
    });
}

} // namespace

kernel::Result<Plugin> OpenPlugin(const fs::path& place) {
    std::error_code error;
    return fs::is_directory(place, error) ? OpenFolder(place) : OpenZip(place);
}

std::vector<PluginFolder::Entry> PluginFolder::All() const {
    std::vector<Entry> all;
    std::error_code error;
    for (fs::directory_iterator each(folder_, error), end; !error && each != end; each.increment(error)) {
        const auto name = each->path().filename().u8string();
        const std::string id(name.begin(), name.end());
        std::error_code unknown;
        if (!IsId(id) || !fs::is_directory(each->symlink_status(unknown))) {
            continue;
        }
        auto plugin = OpenFolder(each->path());
        if (plugin && plugin.value.id != id) {
            plugin = kernel::Result<Plugin>::Failure("Its folder has another name than its ID");
        }
        all.push_back({id, std::move(plugin)});
    }
    std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
    return all;
}

Done PluginFolder::Add(const Plugin& plugin) const {
    if (!IsId(plugin.id)) {
        return Done::Failure("The plugin has no valid ID");
    }
    // The dot keeps an unfinished copy out of All().
    const fs::path fresh = folder_ / ("." + plugin.id + ".new");
    const fs::path place = folder_ / plugin.id;
    std::error_code error;
    fs::remove_all(fresh, error);
    fs::create_directories(fresh, error);
    bool isWritten = !error && WriteWhole(fresh / "plugin.json", plugin.manifest);
    for (const auto& command : plugin.commands) {
        isWritten = isWritten && WriteWhole(fresh / command.scriptFile, command.script) &&
                    (command.iconFile.empty() || WriteWhole(fresh / command.iconFile, command.icon));
    }
    if (isWritten) {
        fs::remove_all(place, error);
        fs::rename(fresh, place, error);
    }
    if (!isWritten || error) {
        std::error_code ignored;
        fs::remove_all(fresh, ignored);
        return Done::Failure("The plugin could not be copied into the folder of SPARK3D");
    }
    return Done::Success(true);
}

Done PluginFolder::Remove(const std::string& id) const {
    std::error_code error;
    if (!IsId(id) || fs::remove_all(folder_ / id, error) == 0 || error) {
        return Done::Failure("The plugin could not be removed");
    }
    return Done::Success(true);
}

} // namespace spark3d::services::plugins
