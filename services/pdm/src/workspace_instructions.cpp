#include "spark3d/services/pdm/workspace.hpp"

#include "part_counts.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "workspace_files.hpp"

#include <algorithm>
#include <system_error>

/// Work instructions of the program Instructor. The vault treats the link to their model like the one of a drawing, but an
/// instruction also works without its model.
namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using namespace files;

namespace {

constexpr int kMostVersions = 50; // To look through for one with the right contents

/// Otherwise no folder can hold both.
bool ShareAFolder(const fs::path& one, const fs::path& other) {
    const fs::path first = one.relative_path();
    const fs::path second = other.relative_path();
    return one.root_name() == other.root_name() && !first.empty() && !second.empty() && *first.begin() == *second.begin();
}

} // namespace

bool Workspace::IsNewHere(const std::string& path) const {
    std::error_code failed;
    return fs::is_regular_file(PathOf(path), failed) &&
           std::ranges::none_of(entries_, [key = KeyOf(path)](const auto& each) { return KeyOf(each.second.path) == key; });
}

bool Workspace::TakesModel(const fs::path& instruction, const fs::path& model) const {
    std::error_code failed;
    const fs::path root = fs::weakly_canonical(root_, failed);
    if (!fs::is_regular_file(model, failed) || IsInside(instruction, root) != IsInside(model, root)) {
        return false;
    }
    return IsInside(model, root) ? IsNewHere(Utf8(model.lexically_relative(root))) : ShareAFolder(instruction, model);
}

bool Workspace::LinkToVault(const fs::path& source, const fs::path& copy, const std::string& path) const {
    const auto link = package::IsInstructionAt(source) ? package::InstructionLinkIn(source) : std::nullopt;
    if (!link) {
        return false;
    }
    std::error_code failed;
    const fs::path root = fs::weakly_canonical(root_, failed);
    const fs::path home = fs::weakly_canonical(source, failed).parent_path();
    const fs::path model = fs::weakly_canonical(home / FromUtf8(link->path), failed);
    if (failed || !IsInside(model, root)) {
        return false;
    }
    const std::string name = LinkFrom(path, Utf8(model.lexically_relative(root)));
    return package::ChangeInstructionLink(copy, [&name](const std::string&) { return name; }).empty();
}

int Workspace::VersionWith(Id file, const std::string& content) {
    if (const auto entry = entries_.find(file); entry != entries_.end() && (entry->second.content == content || entry->second.marked == content)) {
        return entry->second.version;
    }
    int left = kMostVersions;
    for (const auto& version : client_.Details(file).versions) { // Newest first
        if (left-- == 0) {
            break;
        }
        const auto list = client_.FetchList({file}, version.number);
        if (std::ranges::any_of(list, [&](const FetchItem& item) { return item.file == file && item.content == content; })) {
            return version.number;
        }
    }
    return 0;
}

void Workspace::SettleInstructions(Commit& commit, const std::vector<std::pair<fs::path, std::string>>& contents) {
    for (std::size_t i = 0; i < commit.items.size(); ++i) {
        auto& item = commit.items[i];
        if (!package::IsInstruction(item.path) || item.uses.empty()) {
            continue;
        }
        const auto known = client_.FilesAt(item.uses);
        std::erase_if(item.uses, [&](const std::string& use) {
            const auto isIt = [key = KeyOf(use)](const auto& file) { return KeyOf(file.path) == key; };
            return std::ranges::none_of(known, isIt) && std::ranges::none_of(commit.items, isIt);
        });
        std::erase_if(item.counts, [&](const auto& count) { return std::ranges::find(item.uses, count.first) == item.uses.end(); });
        const auto link = item.uses.empty() ? std::nullopt : package::InstructionLinkIn(contents[i].first);
        if (!link || link->sha256.empty()) {
            continue;
        }
        try {
            int version = known.empty() ? 0 : VersionWith(known.front().id, link->sha256);
            const auto model = std::ranges::find(commit.items, link->sha256, &CommitItem::content);
            if (version == 0 && model != commit.items.end() && KeyOf(model->path) == KeyOf(item.uses.front())) {
                version = model->baseVersion + 1; // It goes into the vault right now.
            }
            if (version != 0) {
                item.properties[kMadeFromProperty] = std::to_string(version);
            }
        } catch (const VaultError& error) {
            if (error.What() != VaultError::Kind::Refused) {
                throw; // Such as no connection. Otherwise nobody knows the version, and that is no error.
            }
        }
    }
}

} // namespace spark3d::services::pdm
