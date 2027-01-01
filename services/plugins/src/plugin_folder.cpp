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

constexpr std::uint64_t kLargestAddon = 256ULL * 1024ULL * 1024ULL; // All files together, and the ZIP file
constexpr std::size_t kMostFiles = 5000;
constexpr const char* kTooLarge = "This add-on has too many files, or more than 256 MB";

fs::path FromUtf8(const std::string& name) {
    return fs::path(std::u8string(name.begin(), name.end()));
}
std::string ToUtf8(const fs::path& path) {
    const auto name = path.generic_u8string();
    return std::string(name.begin(), name.end());
}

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

/// Checks that the program for this system is among the files. That for another one can be missing, because a build on
/// one system makes only its own.
kernel::Result<Plugin> WithFiles(Plugin plugin) {
    const std::string& program = plugin.Program();
    if (!program.empty() && std::none_of(plugin.files.begin(), plugin.files.end(), [&](const auto& file) { return file.name == program; })) {
        return kernel::Result<Plugin>::Failure(program + " is missing, the program for this system");
    }
    return kernel::Result<Plugin>::Success(std::move(plugin));
}

/// Adds the content of all files in the folder, except hidden ones such as those of Git.
kernel::Result<Plugin> TakeFolder(Plugin plugin, const fs::path& folder) {
    using Out = kernel::Result<Plugin>;
    std::uint64_t room = kLargestAddon;
    std::error_code error;
    for (fs::recursive_directory_iterator each(folder, error), end; !error && each != end; each.increment(error)) {
        std::error_code unknown;
        const auto kind = each->symlink_status(unknown);
        const std::string name = ToUtf8(each->path().lexically_relative(folder));
        if (ToUtf8(each->path().filename()).starts_with('.')) {
            if (fs::is_directory(kind)) {
                each.disable_recursion_pending();
            }
            continue;
        }
        if (fs::is_directory(kind)) {
            continue;
        }
        auto content = IsInnerFile(name) ? ReadWhole(each->path(), kLargestAddon) : std::nullopt;
        if (!content) {
            return Out::Failure(name + " is a link, too large or has a name that not every system can write");
        }
        if (content->size() > room || plugin.files.size() == kMostFiles) {
            return Out::Failure(kTooLarge);
        }
        room -= content->size();
        plugin.files.push_back({name, std::move(*content)});
    }
    return error ? Out::Failure("The folder of the add-on cannot be read") : WithFiles(std::move(plugin));
}

kernel::Result<Plugin> TakeZip(Plugin plugin, const package::Reader& zip) {
    using Out = kernel::Result<Plugin>;
    for (const auto& name : zip.Names()) {
        if (name.ends_with('/')) {
            continue; // A folder
        }
        auto content = IsInnerFile(name) ? zip.Read(name) : std::nullopt;
        if (!content) {
            return Out::Failure(name + " is damaged, or has a name that not every system can write");
        }
        if (plugin.files.size() == kMostFiles) {
            return Out::Failure(kTooLarge);
        }
        plugin.files.push_back({name, std::move(*content)});
    }
    return WithFiles(std::move(plugin));
}

kernel::Result<Plugin> OpenZip(const fs::path& file) {
    const auto bytes = ReadWhole(file, kLargestAddon);
    const auto zip = bytes ? package::Reader::Open(*bytes) : std::nullopt;
    if (!zip || zip->UnpackedSize() > kLargestAddon) {
        return kernel::Result<Plugin>::Failure("This is not a ZIP file of an add-on, or it is too large");
    }
    if (!zip->Has(kManifestFile)) {
        return kernel::Result<Plugin>::Failure("The ZIP file has no addon.json at its top. Unpack it and choose the folder with that file");
    }
    auto plugin = ReadPlugin([&zip](const std::string& name, std::size_t most) {
        auto content = zip->Read(name);
        return content && content->size() <= most ? std::move(content) : std::nullopt;
    });
    return plugin && plugin.value.HasProgram() ? TakeZip(std::move(plugin.value), *zip) : plugin;
}

/// Writes all that belongs to the plugin into an empty folder.
bool WriteFiles(const Plugin& plugin, const fs::path& folder) {
    if (plugin.HasProgram()) {
        return !plugin.files.empty() && std::all_of(plugin.files.begin(), plugin.files.end(), [&](const PackedFile& file) {
            const fs::path place = folder / FromUtf8(file.name);
            std::error_code error;
            fs::create_directories(place.parent_path(), error);
            const bool isWritten = IsInnerFile(file.name) && !error && WriteWhole(place, file.content);
            if (isWritten && file.name == plugin.Program()) { // A ZIP file does not say what can be started.
                fs::permissions(place, fs::perms::owner_exec, fs::perm_options::add, error);
            }
            return isWritten;
        });
    }
    return WriteWhole(folder / kManifestFile, plugin.manifest) &&
           std::all_of(plugin.commands.begin(), plugin.commands.end(), [&folder](const Command& command) {
               return WriteWhole(folder / command.scriptFile, command.script) &&
                      (command.iconFile.empty() || WriteWhole(folder / command.iconFile, command.icon));
           });
}

/// Moves the folder away before it is deleted. Windows refuses that while a program in it is running, and then all
/// of it stays, where deleting file by file would leave half of it.
bool TakeAway(const fs::path& place, const fs::path& old) {
    std::error_code error;
    fs::remove_all(old, error);
    fs::rename(place, old, error);
    return !error;
}

} // namespace

kernel::Result<Plugin> OpenPlugin(const fs::path& place) {
    std::error_code error;
    if (!fs::is_directory(place, error)) {
        return OpenZip(place);
    }
    auto plugin = OpenFolder(place);
    return plugin && plugin.value.HasProgram() ? TakeFolder(std::move(plugin.value), place) : plugin;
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
        return Done::Failure("The add-on has no valid ID");
    }
    // The dot keeps an unfinished copy out of All().
    const fs::path fresh = folder_ / ("." + plugin.id + ".new");
    const fs::path place = folder_ / plugin.id;
    const fs::path old = folder_ / ("." + plugin.id + ".old");
    std::error_code error;
    fs::remove_all(fresh, error);
    fs::create_directories(fresh, error);
    const bool isWritten = !error && WriteFiles(plugin, fresh);
    const bool isFree = isWritten && (!fs::exists(place, error) || TakeAway(place, old));
    if (isFree) {
        fs::rename(fresh, place, error);
    }
    std::error_code ignored;
    if (!isFree || error) {
        fs::remove_all(fresh, ignored);
        if (isFree) {
            fs::rename(old, place, ignored); // Back to the one that was there
        }
        return Done::Failure(isWritten ? "The add-on that is there already is in use. Close Spark Designer and try again"
                                       : "The add-on could not be copied into the folder of Spark Designer");
    }
    fs::remove_all(old, ignored);
    return Done::Success(true);
}

Done PluginFolder::Remove(const std::string& id) const {
    const fs::path old = folder_ / ("." + id + ".old");
    if (!IsId(id) || !TakeAway(folder_ / id, old)) {
        return Done::Failure("The add-on could not be removed. Close Spark Designer and try again");
    }
    std::error_code ignored;
    fs::remove_all(old, ignored); // What stays is hidden, and goes the next time.
    return Done::Success(true);
}

fs::path PluginFolder::ProgramOf(const Plugin& plugin) const {
    return folder_ / plugin.id / FromUtf8(plugin.Program());
}

} // namespace spark3d::services::plugins
