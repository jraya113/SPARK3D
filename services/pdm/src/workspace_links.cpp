#include "spark3d/services/pdm/workspace.hpp"

#include "part_counts.hpp"
#include "spark3d/package/file_links.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "workspace_files.hpp"

#include <algorithm>
#include <system_error>

/// Copies of models that name a part by a name or a folder that it no longer has in the vault. The contents of a version
/// never change there, so the names are corrected here, and the copy still counts as unchanged.
namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using namespace files;

namespace {

std::string NormalKey(const std::string& link) {
    return KeyOf(Utf8(FromUtf8(link).lexically_normal()));
}

void Change(const fs::path& file, const std::string& name, const package::NewLink& change) {
    SetWritable(file, true);
    if (const auto problem = package::ChangeFileLinks(file, change); !problem.empty()) {
        throw VaultError(name + " names its parts as they were called before, and this cannot be corrected. " + problem);
    }
}

} // namespace

Workspace::Fetched Workspace::Rename(Id file, const std::string& name) {
    client_.RenameFile(file, name);
    Refresh();
    return entries_.contains(file) ? Get({file}) : Fetched();
}

Workspace::Fetched Workspace::Move(Id file, Id folder) {
    client_.MoveFile(file, folder);
    Refresh();
    return entries_.contains(file) ? Get({file}) : Fetched();
}

void Workspace::CorrectLinks(const fs::path& file, const FetchItem& item) {
    Change(file, item.path, [&item](const std::string& link) {
        const auto old = std::ranges::find_if(item.links, [&](const OldLink& each) { return NormalKey(each.name) == NormalKey(link); });
        return old == item.links.end() ? link : LinkFrom(item.path, old->path);
    });
}

void Workspace::CorrectCopy(const FetchItem& item, Fetched& result) {
    const fs::path file = PathOf(item.path);
    if (item.links.empty() || HashOf(file) != item.content) {
        return; // It was corrected when it came.
    }
    CorrectLinks(file, item);
    NoteCorrected(entries_.at(item.file), file);
    if (std::ranges::find(result.changed, file) == result.changed.end()) {
        result.changed.push_back(file);
    }
}

void Workspace::NoteCorrected(Entry& entry, const fs::path& file) {
    entry.marked = HashOf(file);
    entry.seenContent.clear();
    SetWritable(file, entry.checkedOut);
}

void Workspace::NeedNoOpenUsers(const std::vector<FetchItem>& list) {
    std::set<std::string> moving;
    for (const auto& item : list) {
        if (const auto entry = entries_.find(item.file); entry != entries_.end() && entry->second.path != item.path) {
            moving.insert(KeyOf(entry->second.path));
        }
    }
    for (const auto& file : protected_) {
        std::error_code failed;
        if (moving.empty() || !IsInside(file, root_) || !fs::exists(file, failed)) {
            continue;
        }
        const std::string model = Utf8(file.lexically_relative(root_));
        for (const auto& use : ReadFacts(file).uses) {
            if (const auto part = PathFrom(model, use); part && moving.contains(KeyOf(*part))) {
                throw VaultError(model + " is open with changes that are not saved, and " + *part + " has another name or folder in the vault now. "
                                 "Save " + model + " first.");
            }
        }
    }
}

void Workspace::NeedSamePlace(const std::string& model, const std::string& part) {
    const auto entry = std::ranges::find_if(entries_, [&](const auto& each) { return KeyOf(each.second.path) == KeyOf(part); });
    if (entry == entries_.end()) {
        return;
    }
    for (const auto& file : client_.Files({entry->first})) {
        if (!file.deleted && KeyOf(file.path) != KeyOf(part)) {
            throw VaultError(part + " is called " + file.path + " in the vault now. Choose Get Latest for it first, so that " + model + " finds it.");
        }
    }
}

void Workspace::FollowMoves(Fetched& result) {
    std::map<std::string, std::string> moves; // Paths in the vault, from the key of the old one
    std::map<std::string, std::string> before; // The old paths, by the new ones
    for (const auto& [from, to] : result.moved) {
        const std::string old = Utf8(from.lexically_relative(root_));
        const std::string now = Utf8(to.lexically_relative(root_));
        moves.emplace(KeyOf(old), now);
        before.emplace(now, old);
    }
    if (moves.empty()) {
        return;
    }
    std::set<Id> models;
    for (const auto& [id, entry] : entries_) {
        if (before.contains(entry.path)) {
            models.insert(id);
            for (const auto& user : client_.Details(id).usedIn) {
                models.insert(user.file);
            }
        } else if (entry.checkedOut) {
            models.insert(id); // The vault does not know yet what it uses now.
        }
    }
    for (const Id id : models) {
        const auto found = entries_.find(id);
        const fs::path file = found == entries_.end() ? fs::path() : PathOf(found->second.path);
        std::error_code failed;
        if (file.empty() || !fs::exists(file, failed) ||
            (package::OwnFileAt(file) == package::OwnFile::None && !package::IsInstructionAt(file)) ||
            std::ranges::find(result.changed, file) != result.changed.end()) { // What just came is right already.
            continue;
        }
        auto& entry = found->second;
        const auto own = before.find(entry.path);
        const std::string& old = own == before.end() ? entry.path : own->second;
        const bool isAsInVault = ContentOf(file, &entry) == entry.content;
        const std::string hash = HashOf(file);
        Change(file, entry.path, [&](const std::string& link) {
            const auto part = PathFrom(old, link);
            const auto moved = part ? moves.find(KeyOf(*part)) : moves.end();
            return moved != moves.end() ? LinkFrom(entry.path, moved->second) : part && own != before.end() ? LinkFrom(entry.path, *part) : link;
        });
        SetWritable(file, entry.checkedOut);
        if (HashOf(file) == hash) {
            continue;
        }
        if (isAsInVault) {
            NoteCorrected(entry, file);
        }
        result.changed.push_back(file);
    }
}

} // namespace spark3d::services::pdm
