#include "command_rights.hpp"

#include "commands.hpp"
#include "folder_roles.hpp"
#include "wire.hpp"

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

namespace spark3d::services::pdm {

using json = nlohmann::json;
using Commands = std::set<std::string>;

namespace {

/// In place of the path of a file that the user may not see
constexpr const char* kHiddenPath = "(no access)";

Id Number(const json& request, const char* name) { return request.value(name, Id{0}); }
std::vector<Id> Files(const json& request) { return request.value("files", std::vector<Id>{}); }

std::vector<Id> FoldersOfCommit(const Vault& vault, const Commit& commit) {
    std::vector<Id> files;
    std::vector<Id> folders;
    for (const auto& item : commit.items) {
        if (item.file != 0) {
            files.push_back(item.file);
        } else {
            folders.push_back(vault.FolderAt(item.path));
        }
    }
    std::ranges::copy(vault.FoldersOf(VaultPart::File, files), std::back_inserter(folders));
    return folders;
}

/// Where taking a branch over changes something in the main version
std::vector<Id> FoldersOfTakeOver(const Vault& vault, Id branch) {
    std::vector<Id> files;
    std::vector<Id> folders;
    for (const auto& item : vault.FilesOfBranch(branch)) {
        if (item.origin == 0) {
            folders.push_back(vault.FolderAt(item.path));
        } else if (item.change != BranchChange::Same) {
            files.push_back(item.origin);
        }
    }
    std::ranges::copy(vault.FoldersOf(VaultPart::File, files), std::back_inserter(folders));
    return folders;
}

/// Runs one command for one user, for whom some folders are different.
class Guarded {
public:
    Guarded(Vault& vault, const Vault::User& user, const FolderRoles& roles) : vault_(vault), user_(user), roles_(roles) {}

    std::optional<json> Run(const std::string& command, json request) const {
        static const Commands kSomeOfThese{"files", "notes", "pictures"}; // Hidden files are left out of these questions.
        if (kSomeOfThese.contains(command)) {
            auto files = Files(request);
            std::erase_if(files, [this](Id file) { return IsHidden(file); });
            request["files"] = files;
        }
        const Vault::User by{user_.name, RoleFor(command, request)};
        if (command == "start-branch" || command == "add-to-branch") {
            NeedAll(json(vault_.FetchList(Files(request))));
        }
        auto answer = RunCommand(vault_, by, command, request);
        if (answer) {
            Hide(command, *answer);
        }
        return answer;
    }

private:
    /// The lowest one in the folders of the command
    [[nodiscard]] Role RoleFor(const std::string& command, const json& request) const {
        const auto folders = FoldersOfCommand(vault_, command, request);
        if (folders.empty()) {
            return vault_.HighestRole(user_);
        }
        const int lowest = Lowest(folders);
        if (lowest == kNoAccess && command != "files-in") { // Its folder can lead to one that the user may see.
            throw VaultError("You have no access to this folder of the vault. Ask an administrator.");
        }
        return static_cast<Role>(std::max(lowest, 0));
    }
    [[nodiscard]] int Lowest(const std::vector<Id>& folders) const {
        int lowest = static_cast<int>(Role::Administrator);
        for (const Id folder : folders) {
            lowest = std::min(lowest, roles_.In(folder));
        }
        return lowest;
    }
    [[nodiscard]] int RoleAt(VaultPart part, Id id) const { return Lowest(vault_.FoldersOf(part, {id})); }
    [[nodiscard]] bool IsHidden(Id file) const { return RoleAt(VaultPart::File, file) == kNoAccess; }

    /// Refuses files that belong together when one of them is hidden.
    void NeedAll(const json& files) const {
        for (const auto& item : files) {
            const auto& file = item.at("file");
            if (IsHidden(file.is_object() ? file.at("id").get<Id>() : file.get<Id>())) {
                throw VaultError("This needs files in folders that you have no access to. Ask an administrator.");
            }
        }
    }
    template <typename Test>
    static void Remove(json& list, const Test& test) {
        json rest = json::array();
        for (auto& item : list) {
            if (!test(item)) {
                rest.push_back(std::move(item));
            }
        }
        list = std::move(rest);
    }
    /// Keeps the lines, so that the numbers stay right, without saying what they are.
    void Mask(json& lines) const {
        for (auto& line : lines) {
            const Id file = line.at("file").get<Id>();
            if (file != 0 && IsHidden(file)) {
                line["path"] = kHiddenPath;
                if (line.contains("properties")) {
                    line["properties"] = json(Properties{});
                }
            }
        }
    }
    void MarkFolders(json& folders) const {
        std::set<Id> shown;
        for (const auto& folder : folders) {
            if (roles_.In(folder.at("id").get<Id>()) != kNoAccess) {
                shown.insert(folder.at("id").get<Id>());
            }
        }
        for (bool more = true; more;) { // Those on the way to one that is shown
            more = false;
            for (const auto& folder : folders) {
                more = (shown.contains(folder.at("id").get<Id>()) && shown.insert(folder.at("parent").get<Id>()).second) || more;
            }
        }
        Remove(folders, [&shown](const json& folder) { return !shown.contains(folder.at("id").get<Id>()); });
        for (auto& folder : folders) {
            folder["role"] = roles_.In(folder.at("id").get<Id>());
        }
    }
    [[nodiscard]] bool IsForOthers(const json& line) const {
        const auto task = line.get<Task>();
        const int role = task.order != 0 ? RoleAt(VaultPart::Order, task.order) : RoleAt(VaultPart::File, task.file);
        const bool approves = task.kind == Task::Kind::ApproveOrder || task.kind == Task::Kind::ReleaseOrder || task.kind == Task::Kind::ApproveFile;
        return role < static_cast<int>(approves ? Role::Approver : Role::Viewer);
    }
    void Hide(const std::string& command, json& answer) const {
        static const Commands kFileLists{"files-in", "files-at", "search", "checked-out", "deleted"};
        if (command == "folders") {
            MarkFolders(answer);
        } else if (kFileLists.contains(command) || command == "branches") {
            Remove(answer, [this](const json& item) { return roles_.In(item.at("folder").get<Id>()) == kNoAccess; });
        } else if (command == "archive") {
            Remove(answer, [this](const json& item) { return roles_.In(item.at("folder").get<Id>()) == kNoAccess; });
        } else if (command == "shapes") {
            Remove(answer, [this](const json& item) { return IsHidden(item.at("file").get<Id>()); });
        } else if (command == "orders") {
            Remove(answer, [this](const json& item) { return RoleAt(VaultPart::Order, item.at("id").get<Id>()) == kNoAccess; });
        } else if (command == "tasks") {
            Remove(answer, [this](const json& item) { return IsForOthers(item); });
        } else if (command == "fetch-list" || command == "design") {
            NeedAll(answer);
        } else if (command == "parts-list" || command == "where-used") {
            Mask(answer.at("items"));
        } else if (command == "order") {
            Mask(answer.at("impact"));
        } else if (command == "details") {
            Mask(answer.at("uses"));
            Mask(answer.at("usedIn"));
        } else if (command == "changes") { // One without a file can name anything.
            Remove(answer.at("changes"), [this](const json& item) {
                const Id file = item.at("file").get<Id>();
                return file != 0 ? IsHidden(file) : user_.role != Role::Administrator;
            });
        } else if (command == "storage") {
            for (auto& problem : answer.at("problems")) {
                problem["path"] = kHiddenPath; // Only administrators see all of them.
            }
        }
    }

    Vault& vault_;
    Vault::User user_;
    const FolderRoles& roles_;
};

} // namespace

std::vector<Id> FoldersOfCommand(const Vault& vault, const std::string& command, const json& request) {
    static const Commands kFolder{"files-in", "add-folder", "rename-folder", "delete-folder", "set-archived"};
    static const Commands kFile{"details", "parts-list", "where-used", "follow", "rename-file", "move-file", "restore-file", "roll-back", "add-note", "store-release-files"};
    static const Commands kFiles{"fetch-list",   "design",       "delete-files", "check-out",     "undo-check-out", "set-state", "set-stage",
                                 "revise",       "start-branch", "add-to-order"};
    static const Commands kOrder{"order", "rewrite-order", "add-to-order", "take-from-order", "keep-old-version", "move-order"};
    static const Commands kBranch{"branch-files", "add-to-branch", "drop-branch"};
    std::vector<Id> folders;
    const auto add = [&folders](const std::vector<Id>& more) { folders.insert(folders.end(), more.begin(), more.end()); };
    if (kFolder.contains(command) || command == "move-file") {
        folders.push_back(Number(request, "folder"));
    }
    if (kFile.contains(command)) {
        add(vault.FoldersOf(VaultPart::File, {Number(request, "file")}));
    }
    if (kFiles.contains(command)) {
        add(vault.FoldersOf(VaultPart::File, Files(request)));
    }
    if (kOrder.contains(command)) {
        add(vault.FoldersOf(VaultPart::Order, {Number(request, "order")}));
    }
    if (kBranch.contains(command)) {
        add(vault.FoldersOf(VaultPart::Branch, {Number(request, "branch")}));
    }
    if (command == "take-over") {
        add(FoldersOfTakeOver(vault, Number(request, "branch")));
    } else if (command == "finish-note") {
        add(vault.FoldersOf(VaultPart::Note, {Number(request, "note")}));
    } else if (command == "commit") {
        add(FoldersOfCommit(vault, request.get<Commit>()));
    }
    return folders;
}

std::optional<json> RunWithRights(Vault& vault, const Vault::User& user, const std::string& command, const json& request) {
    const auto roles = vault.RolesOf(user);
    return roles.IsNeeded() ? Guarded(vault, user, roles).Run(command, request) : RunCommand(vault, user, command, request);
}

} // namespace spark3d::services::pdm
