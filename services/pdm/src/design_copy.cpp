#include "spark3d/services/pdm/design_copy.hpp"

#include "part_counts.hpp"
#include "spark3d/package/file_links.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#include "workspace_files.hpp"

#include <QString>
#include <QTemporaryDir>

#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using namespace files;

namespace {

bool IsDrawing(const DesignFile& file) {
    return file.type == kDrawingType || file.type == kPresentationType;
}

DesignFile* FindIn(Design& design, Id file) {
    const auto found = std::ranges::find(design, file, [](const DesignFile& each) { return each.file.file; });
    return found == design.end() ? nullptr : &*found;
}

/// Of "Pump/parts/bolt.SPARK": "Pump/parts/", "bolt" and ".SPARK"
struct PathPieces {
    std::string folder;
    std::string stem;
    std::string ending;
};
PathPieces PiecesOf(const std::string& path) {
    const auto start = path.rfind('/') + 1; // 0 without any
    const auto end = path.rfind('.');
    const auto length = end == std::string::npos || end <= start ? std::string::npos : end - start;
    return {path.substr(0, start), path.substr(start, length), length == std::string::npos ? std::string() : path.substr(end)};
}

/// Below the copied assemblies and drawings, nothing is copied that none of them uses.
void DropUnused(Design& design, const std::set<Id>& tops) {
    for (bool isChanged = true; isChanged;) {
        isChanged = false;
        std::set<Id> used;
        for (const auto& file : design) {
            if (file.isCopied && !IsDrawing(file)) {
                used.insert(file.uses.begin(), file.uses.end());
            }
        }
        for (auto& file : design) {
            const bool isNeeded = IsDrawing(file) ? std::ranges::any_of(file.uses, [&](Id use) { return FindIn(design, use) && FindIn(design, use)->isCopied; })
                                                  : used.contains(file.file.file) || tops.contains(file.file.file);
            if (file.isCopied && !isNeeded) {
                file.isCopied = false;
                isChanged = true;
            }
        }
    }
}

void AddUsers(Design& design, Id file) {
    for (auto& user : design) {
        if (!user.isCopied && !IsDrawing(user) && std::ranges::find(user.uses, file) != user.uses.end()) {
            user.isCopied = true;
            AddUsers(design, user.file.file);
        }
    }
}

/// The copy in `file`, which was at `from` in the vault, will be at `to`.
void MakeIndependent(const fs::path& file, const std::string& from, const std::string& to, const std::map<std::string, std::string>& copies) {
    if (package::OwnFileAt(file) == package::OwnFile::None && !package::IsInstructionAt(file)) {
        return;
    }
    const auto copyOf = [&](const std::string& link) {
        const auto part = PathFrom(from, link);
        const auto copy = part ? copies.find(KeyOf(*part)) : copies.end();
        return copy == copies.end() ? std::nullopt : std::optional(copy->second);
    };
    auto problem = package::MakeNewDesign(file, [&](const std::string& link) { return copyOf(link).has_value(); });
    if (problem.empty()) {
        problem = package::ChangeFileLinks(file, [&](const std::string& link) {
            const auto part = PathFrom(from, link);
            return part ? LinkFrom(to, copyOf(link).value_or(*part)) : link;
        });
    }
    if (!problem.empty()) {
        throw VaultError(from + " cannot be copied. " + problem);
    }
}

} // namespace

void NameCopies(Design& design, const CopyNames& names) {
    const std::string home = design.empty() ? std::string() : PiecesOf(design.front().file.path).folder;
    const std::string target = names.folder.empty() ? std::string() : names.folder + "/";
    std::set<std::string> taken;
    for (auto& file : design) {
        const auto pieces = PiecesOf(file.file.path);
        std::string stem = pieces.stem;
        if (!names.find.empty()) {
            stem = QString::fromStdString(stem).replace(QString::fromStdString(names.find), QString::fromStdString(names.replace), Qt::CaseInsensitive).toStdString();
        }
        const std::string folder = target + (pieces.folder.starts_with(home) ? pieces.folder.substr(home.size()) : std::string());
        file.path = folder + stem + pieces.ending;
        for (int number = 2; file.isCopied && !taken.insert(KeyOf(file.path)).second; ++number) {
            file.path = folder + stem + " " + std::to_string(number) + pieces.ending;
        }
    }
}

void ChooseCopy(Design& design, Id file, bool isCopied) {
    auto* chosen = FindIn(design, file);
    if (!chosen) {
        return;
    }
    std::set<Id> tops; // Those that nothing above them asks for
    std::set<Id> parts;
    for (const auto& each : design) {
        if (!IsDrawing(each)) {
            parts.insert(each.uses.begin(), each.uses.end());
        }
    }
    for (const auto& each : design) {
        if (!parts.contains(each.file.file)) {
            tops.insert(each.file.file);
        }
    }
    chosen->isCopied = isCopied;
    if (!isCopied) {
        DropUnused(design, tops);
        return;
    }
    if (IsDrawing(*chosen)) { // A new drawing of the old part would be another drawing for the same part.
        for (const Id use : std::vector<Id>(chosen->uses)) {
            if (auto* part = FindIn(design, use)) {
                part->isCopied = true;
                AddUsers(design, use);
            }
        }
        return;
    }
    AddUsers(design, file);
}

std::vector<std::string> CopyDesign(VaultClient& client, Workspace& files, const Design& design, const std::string& comment,
                                    const std::function<void(const std::string& file, int number, int count)>& progress) {
    std::map<std::string, std::string> copies; // New paths, by the keys of the old ones
    std::vector<std::string> paths;
    std::set<Id> shared;
    std::set<Id> used;
    for (const auto& file : design) {
        if (file.isCopied) {
            static_cast<void>(PathParts(file.path)); // Checks the names
            copies.emplace(KeyOf(file.file.path), file.path);
            paths.push_back(file.path);
            used.insert(file.uses.begin(), file.uses.end());
        } else {
            shared.insert(file.file.file);
        }
    }
    if (paths.empty()) {
        throw VaultError("Choose at least one file to copy.");
    }
    if (const auto there = client.FilesAt(paths); !there.empty()) {
        throw VaultError(there.front().path + " is in the vault already. Choose another folder or other names.");
    }
    std::erase_if(shared, [&](Id file) { return !used.contains(file); });
    if (!shared.empty()) {
        static_cast<void>(files.Get({shared.begin(), shared.end()})); // The copies need them here too.
    }
    const QTemporaryDir folder;
    if (!folder.isValid()) {
        throw VaultError("There is no place for temporary files. " + folder.errorString().toStdString());
    }
    const fs::path place(folder.path().toStdU16String());
    std::vector<Workspace::NewFile> plan;
    for (const auto& file : design) {
        if (!file.isCopied) {
            continue;
        }
        if (progress) {
            progress(file.file.path, static_cast<int>(plan.size()) + 1, static_cast<int>(paths.size()));
        }
        const fs::path copy = files.CopyTo(file.file, place);
        MakeIndependent(copy, file.file.path, file.path, copies);
        plan.push_back({copy, file.path, false});
    }
    files.Add(plan, comment, false);
    return paths;
}

} // namespace spark3d::services::pdm
