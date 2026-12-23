#include "program_search.hpp"

#include "spark3d/electronics/circuit.hpp"

#include <vector>

namespace spark3d::electronics {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr const wchar_t* kRenode = L"renode.exe";
constexpr const wchar_t* kNode = L"node.exe";
constexpr const wchar_t* kPython = L"python.exe";
#else
constexpr const char* kRenode = "renode";
constexpr const char* kNode = "bin/node";
constexpr const char* kPython = "bin/python3";
#endif

/// Looks in a folder and one level below, because an unpacked download has a folder of its own.
fs::path FindIn(const fs::path& folder, const fs::path& name) {
    std::error_code ec;
    if (!folder.is_absolute() || !fs::is_directory(folder, ec)) {
        return {};
    }
    if (fs::is_regular_file(folder / name, ec)) {
        return folder / name;
    }
    fs::path best;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code missing;
        const fs::path program = it->path() / name;
        if (fs::is_regular_file(program, missing) && program > best) { // The newest version
            best = program;
        }
    }
    return best;
}

} // namespace

bool HasRenode(const fs::path& folder) {
    return !FindIn(folder, kRenode).empty();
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
        if (auto found = FindIn(folder, kRenode); !found.empty()) {
            return found;
        }
    }
    return FindOnPath(kRenode);
}

bool HasNode(const fs::path& folder) {
    return !FindIn(folder, kNode).empty();
}

fs::path FindNode(const fs::path& chosen) {
    if (auto found = FindIn(chosen, kNode); !found.empty()) {
        return found;
    }
#ifdef _WIN32
    if (auto found = FindOnPath(kNode); !found.empty()) {
        return found;
    }
    // The installer changes PATH, but only for programs that start afterwards.
    std::vector<fs::path> folders;
    if (const auto place = Environment(L"ProgramFiles"); !place.empty()) {
        folders.push_back(fs::path(place) / L"nodejs");
    }
    if (const auto place = Environment(L"LOCALAPPDATA"); !place.empty()) {
        folders.push_back(fs::path(place) / L"Programs" / L"nodejs");
    }
#else
    if (auto found = FindOnPath("node"); !found.empty()) {
        return found;
    }
    const std::vector<fs::path> folders{"/usr/local", "/opt/homebrew"};
#endif
    for (const auto& folder : folders) {
        std::error_code ec;
        if (fs::is_regular_file(folder / kNode, ec)) {
            return folder / kNode;
        }
    }
    return {};
}

bool HasPython(const fs::path& folder) {
    return !FindIn(folder, kPython).empty();
}

fs::path FindPython(const fs::path& chosen) {
    if (auto found = FindIn(chosen, kPython); !found.empty()) {
        return found;
    }
#ifdef _WIN32
    // The folder "WindowsApps" in PATH can hold a python.exe that only opens the store. So PATH
    // comes last, and that one is left out.
    if (const auto place = Environment(L"LOCALAPPDATA"); !place.empty()) {
        for (const auto* folder : {L"Programs\\Python", L"Python"}) {
            if (auto found = FindIn(fs::path(place) / folder, kPython); !found.empty()) {
                return found;
            }
        }
        // From the store. The folder is there only when it is installed, and the file in it is a kind of link.
        std::error_code ec;
        for (fs::directory_iterator it(fs::path(place) / L"Microsoft" / L"WindowsApps", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code missing;
            if (it->path().filename().wstring().starts_with(L"PythonSoftwareFoundation.Python.3") &&
                fs::exists(fs::symlink_status(it->path() / kPython, missing))) {
                return it->path() / kPython;
            }
        }
    }
    if (const auto place = Environment(L"ProgramFiles"); !place.empty()) {
        if (auto found = FindIn(place, kPython); !found.empty()) {
            return found;
        }
    }
    const auto found = FindOnPath(kPython);
    return found.parent_path().filename() == L"WindowsApps" ? fs::path() : found;
#else
    if (auto found = FindOnPath("python3"); !found.empty()) {
        return found;
    }
    for (const char* folder : {"/usr/local", "/opt/homebrew", "/usr"}) {
        std::error_code ec;
        if (fs::is_regular_file(fs::path(folder) / kPython, ec)) {
            return fs::path(folder) / kPython;
        }
    }
    return {};
#endif
}

} // namespace spark3d::electronics
