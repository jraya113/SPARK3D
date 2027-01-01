#include "spark3d/electronics/kicad_libraries.hpp"

#include "kicad_library_names.hpp"
#include "kicad_library_table.hpp"
#include "program_search.hpp"

#include "spark3d/package/safe_file.hpp"
#include "spark3d/process/process_runner.hpp"
#include "spark3d/process/program_folders.hpp"

#include <algorithm>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <system_error>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

constexpr const char* kVersion = "10.0"; // KiCad's folder for settings is named after it.
constexpr std::string_view kOwnLine = "Spark Designer";
constexpr std::string_view kEarlierLine = "Spark Designer"; // Its name before, which a new line replaces
constexpr std::string_view kTable = "Table";
constexpr int kDeepest = 8;
constexpr int kMostEntries = 100000; // Somebody can choose a whole disk.

std::mutex folderLock;  // A board is read in a thread of its own.
fs::path libraryFolder; // The one that the user chose

struct ShippedMaker {
    const char* folder;
    const char* prefix; // KiCad's own manager for add-ons puts it in front, and the symbols name their footprints with it.
};
constexpr ShippedMaker kMakers[] = {{"sparkfun", ""}, {"espressif", "PCM_"}};

/// With slashes, as KiCad writes paths on every system
std::string PathText(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

bool IsLibrary(const fs::directory_entry& entry, KicadLibraryKind kind) {
    std::error_code ec;
    const auto ending = entry.path().extension();
    if (kind == KicadLibraryKind::Footprints) {
        return ending == ".pretty" && entry.is_directory(ec);
    }
    return (ending == ".kicad_sym" && entry.is_regular_file(ec)) || (ending == ".kicad_symdir" && entry.is_directory(ec));
}

bool IsClosed(const fs::path& folder) {
    const auto ending = folder.extension();
    return ending == ".pretty" || ending == ".kicad_symdir" || process::PathToUtf8(folder.filename()).starts_with('.');
}

std::optional<std::string> ReadText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return in.bad() ? std::nullopt : std::optional(std::move(text));
}

/// Gives what went wrong, or nothing. A file that is right already is not touched.
std::string WriteText(const fs::path& file, const std::string& text) {
    if (ReadText(file) == text) {
        return {};
    }
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    return ec ? "The folder " + process::PathToUtf8(file.parent_path()) + " could not be made" : package::WriteSafely(file, text);
}

/// What a new list of KiCad starts with: the line for the libraries that come with KiCad, as its own first start writes it
std::string FirstTable(KicadLibraryKind kind) {
    const std::string stock = std::string("${KICAD10_TEMPLATE_DIR}/") + LibraryTableName(kind);
    return LibraryTableText(kind, {LibraryLine("KiCad", kTable, stock, "KiCad Default Libraries")});
}

class Lister {
public:
    Lister(const KicadLibraryPlaces& places, KicadLibraryKind kind)
        : places_(places), kind_(kind), file_(places.settings / LibraryTableName(kind)), ownFile_(places.tables / LibraryTableName(kind)) {}

    /// Gives what went wrong, or nothing.
    std::string Run(KicadLibraryReport& report) {
        std::error_code ec;
        const bool isThere = fs::exists(file_, ec);
        const auto read = isThere ? ReadText(file_) : std::optional(FirstTable(kind_));
        const auto table = read ? ReadLibraryTable(*read, kind_) : std::nullopt;
        if (!read || !table) {
            return "KiCad's list of libraries cannot be read, so it stays as it is: " + process::PathToUtf8(file_);
        }
        const auto* own = Learn(*table);
        if (!own && taken_.contains(kOwnLine)) {
            return "KiCad has another library with the name Spark Designer. Give it another name in KiCad";
        }
        AddShipped();
        AddFolder(report);
        if (lines_.empty()) {
            return own ? WriteText(file_, Without(*read, *own)) : std::string();
        }
        if (auto error = WriteText(ownFile_, LibraryTableText(kind_, lines_)); !error.empty()) {
            return error;
        }
        return WriteText(file_, With(*read, *table, own));
    }

private:
    /// Notes the names that are taken. Gives the line that names SPARK3D's list, or null.
    const LibraryRow* Learn(const LibraryTable& table) {
        const LibraryRow* own = nullptr;
        for (const auto& row : table.rows) {
            if ((row.name == kOwnLine || row.name == kEarlierLine) && row.type == kTable) {
                own = &row;
            } else {
                taken_.emplace(row.name, row.uri);
            }
        }
        return own;
    }

    bool Add(const std::string& name, const fs::path& path) {
        const auto uri = PathText(path);
        if (const auto other = taken_.find(name); other != taken_.end()) {
            return other->second == uri; // The user may have added the same library in KiCad.
        }
        if (IsNameOfKicad(kind_, name)) {
            return false;
        }
        taken_.emplace(name, uri);
        lines_.push_back(LibraryLine(name, "KiCad", uri, ""));
        return true;
    }

    void AddShipped() {
        if (places_.shipped.empty()) {
            return;
        }
        for (const auto& maker : kMakers) {
            for (const auto& library : FindKicadLibraries(places_.shipped / maker.folder, kind_)) {
                Add(maker.prefix + library.name, library.path);
            }
        }
    }

    void AddFolder(KicadLibraryReport& report) {
        if (places_.folder.empty()) {
            return;
        }
        auto& count = kind_ == KicadLibraryKind::Symbols ? report.symbols : report.footprints;
        for (const auto& library : FindKicadLibraries(places_.folder, kind_)) {
            if (Add(library.name, library.path)) {
                ++count;
            } else {
                report.taken.push_back(process::PathToUtf8(library.path.filename()));
            }
        }
    }

    [[nodiscard]] std::string With(const std::string& text, const LibraryTable& table, const LibraryRow* own) const {
        const auto uri = PathText(ownFile_);
        if (own && own->name == kOwnLine && own->uri == uri) {
            return text; // Also when the user has switched the line off in KiCad.
        }
        const auto line = LibraryLine(kOwnLine, kTable, uri, "Libraries from Spark Designer");
        if (own) {
            return text.substr(0, own->begin) + line + text.substr(own->end);
        }
        return text.substr(0, table.end) + "  " + line + "\n" + text.substr(table.end);
    }

    [[nodiscard]] static std::string Without(const std::string& text, const LibraryRow& own) {
        const auto before = text.find_last_not_of(" \t\r\n", own.begin - 1);
        return text.substr(0, before + 1) + text.substr(own.end);
    }

    const KicadLibraryPlaces& places_;
    KicadLibraryKind kind_;
    fs::path file_;
    fs::path ownFile_;
    std::map<std::string, std::string, std::less<>> taken_; // The address of each name
    std::vector<std::string> lines_;
};

} // namespace

std::vector<KicadLibrary> FindKicadLibraries(const fs::path& folder, KicadLibraryKind kind) {
    std::vector<KicadLibrary> found;
    std::error_code ec;
    fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    for (int count = 0; !ec && it != fs::recursive_directory_iterator() && count < kMostEntries; it.increment(ec), ++count) {
        if (IsClosed(it->path()) || it.depth() >= kDeepest) {
            it.disable_recursion_pending();
        }
        if (IsLibrary(*it, kind) && !process::PathToUtf8(it->path().filename()).starts_with('.')) {
            found.push_back({process::PathToUtf8(it->path().stem()), it->path()});
        }
    }
    // The system gives no order, and the first of two libraries with one name counts.
    std::sort(found.begin(), found.end(), [](const KicadLibrary& a, const KicadLibrary& b) {
        return a.name != b.name ? a.name < b.name : a.path < b.path;
    });
    return found;
}

kernel::Result<KicadLibraryReport> ListKicadLibraries(const KicadLibraryPlaces& places) {
    using Res = kernel::Result<KicadLibraryReport>;
    if (places.settings.empty()) {
        return Res::Failure("KiCad's folder for settings was not found");
    }
    KicadLibraryReport report;
    for (const auto kind : {KicadLibraryKind::Symbols, KicadLibraryKind::Footprints}) {
        if (const auto error = Lister(places, kind).Run(report); !error.empty()) {
            return Res::Failure(error);
        }
    }
    return Res::Success(std::move(report));
}

fs::path KicadSettingsFolder() {
#ifdef _WIN32
    const fs::path chosen = Environment(L"KICAD_CONFIG_HOME");
    const fs::path home = Environment(L"APPDATA");
#else
    const fs::path chosen = Environment("KICAD_CONFIG_HOME");
    fs::path home = Environment("XDG_CONFIG_HOME");
    if (!home.is_absolute()) {
        home = Environment("HOME");
        home = home.empty() ? home : home / ".config";
    }
#endif
    if (!chosen.empty()) {
        return chosen / kVersion;
    }
    return home.empty() ? home : home / "kicad" / kVersion;
}

bool HasLibraryLists(const fs::path& cli) {
    const auto toolchains = process::ToolchainsFolder();
    const auto inside = toolchains.empty() ? fs::path() : cli.lexically_relative(toolchains);
    std::error_code ec;
    return (!inside.empty() && *inside.begin() != "..") || fs::is_directory(KicadSettingsFolder(), ec);
}

fs::path ShippedKicadLibraries() {
    const auto toolchains = process::ToolchainsFolder();
    const auto folder = toolchains / "kicad-libraries";
    std::error_code ec;
    return !toolchains.empty() && fs::is_directory(folder, ec) ? folder : fs::path();
}

void SetKicadLibraryFolder(const fs::path& folder) {
    const std::lock_guard lock(folderLock);
    libraryFolder = folder;
}

std::vector<std::pair<std::string, std::string>> KicadLibraryVariables() {
    std::vector<std::pair<std::string, std::string>> variables;
    if (const auto shipped = ShippedKicadLibraries(); !shipped.empty()) {
        variables.emplace_back("SPARK3D_KICAD_LIBRARIES", PathText(shipped));
#ifdef _WIN32
        const bool isSet = !Environment(L"SPARKFUN_KICAD_LIBRARY").empty();
#else
        const bool isSet = !Environment("SPARKFUN_KICAD_LIBRARY").empty();
#endif
        if (!isSet) {
            variables.emplace_back("SPARKFUN_KICAD_LIBRARY", PathText(shipped / "sparkfun"));
        }
    }
    const std::lock_guard lock(folderLock);
    if (!libraryFolder.empty()) {
        variables.emplace_back("SPARK3D_LIBRARY_FOLDER", PathText(libraryFolder));
    }
    return variables;
}

} // namespace spark3d::electronics
