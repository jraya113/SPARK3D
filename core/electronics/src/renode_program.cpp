#include "program_search.hpp"

#include "spark3d/electronics/circuit.hpp"

#include <vector>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr const wchar_t* kRenode = L"renode.exe";
#else
constexpr const char* kRenode = "renode";
#endif

/// Looks in a folder and one level below, because an unpacked download has a folder of its own.
fs::path FindIn(const fs::path& folder) {
    std::error_code ec;
    if (!folder.is_absolute() || !fs::is_directory(folder, ec)) {
        return {};
    }
    if (fs::is_regular_file(folder / kRenode, ec)) {
        return folder / kRenode;
    }
    fs::path best;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code missing;
        const fs::path program = it->path() / kRenode;
        if (fs::is_regular_file(program, missing) && program > best) { // The newest version
            best = program;
        }
    }
    return best;
}

} // namespace

bool HasRenode(const fs::path& folder) {
    return !FindIn(folder).empty();
}

fs::path FindRenode(const fs::path& chosen) {
    std::error_code ec;
    if (chosen.is_absolute() && fs::is_regular_file(chosen, ec)) {
        return chosen;
    }
    std::vector<fs::path> folders{chosen};
#ifdef _WIN32
    if (const auto tools = Environment(L"SPARK3D_TOOLCHAINS_DIR"); !tools.empty()) {
        folders.push_back(fs::path(tools) / L"renode" / L"1.17.1");
    }
    for (const auto* root : {L"ProgramFiles", L"LOCALAPPDATA"}) {
        if (const auto place = Environment(root); !place.empty()) {
            folders.push_back(fs::path(place) / L"Renode");
            folders.push_back(fs::path(place) / L"Programs" / L"Renode");
        }
    }
#else
    if (const auto tools = Environment("SPARK3D_TOOLCHAINS_DIR"); !tools.empty()) {
        folders.push_back(fs::path(tools) / "renode" / "1.17.1");
    }
    folders.emplace_back("/opt/renode");
    folders.emplace_back("/Applications/Renode.app/Contents/MacOS");
#endif
    for (const auto& folder : folders) {
        if (auto found = FindIn(folder); !found.empty()) {
            return found;
        }
    }
    return FindOnPath(kRenode);
}

} // namespace spark3d::electronics
