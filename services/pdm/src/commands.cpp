#include "spark3d/package/json_numbers.hpp"
#include "commands.hpp"

#include "command_rights.hpp"
#include "wire.hpp"


#include <functional>
#include <map>
#include <set>

namespace spark3d::services::pdm {

using json = nlohmann::json;

namespace {

/// The computer that released files can still be making their PDF, DXF and STEP files.
const std::set<std::string> kFineInArchive{"set-archived", "store-release-files"};

} // namespace

std::optional<json> RunCommand(Vault& vault, const Vault::User& user, const std::string& command, const json& request) {
    if (IsChange(command) && !kFineInArchive.contains(command) && !vault.Archive().empty()) {
        vault.NeedNoArchive(FoldersOfCommand(vault, command, request));
    }
    const auto number = [&request](const char* name) { return request.value(name, Id{0}); };
    const auto text = [&request](const char* name) { return request.value(name, std::string()); };
    const auto files = [&request]() { return request.value("files", std::vector<Id>{}); };
    const auto done = [](auto&& run) {
        run();
        return json::object();
    };
    const std::map<std::string, std::function<json()>> commands{
        {"folders", [&] { return json(vault.Folders()); }},
        {"files-in", [&] { return json(vault.FilesIn(number("folder"))); }},
        {"files", [&] { return json(vault.Files(files())); }},
        {"files-at", [&] { return json(vault.FilesAt(request.value("paths", std::vector<std::string>{}))); }},
        {"search", [&] { return json(vault.Search(text("text"))); }},
        {"checked-out", [&] { return json(vault.CheckedOutFiles()); }},
        {"deleted", [&] { return json(vault.DeletedFiles()); }},
        {"details", [&] { return json(vault.Details(number("file"))); }},
        {"last-change", [&] { return json{{"id", vault.LastChange()}}; }},
        {"changes", [&] { return json(vault.ChangesAfter(number("after"), package::WholeNumber(request, "count", 1000))); }},
        {"fetch-list", [&] { return json(vault.FetchList(files(), package::WholeNumber(request, "version", 0))); }},
        {"design", [&] { return json(vault.DesignOf(files())); }},
        {"parts-list", [&] { return json(vault.PartsList(number("file"), package::WholeNumber(request, "version", 0))); }},
        {"where-used", [&] { return json(vault.WhereUsed(number("file"))); }},
        {"store-counts", [&] { return done([&] { vault.StoreCounts(user, request.value("counts", std::vector<PartCounts>{})); }); }},
        {"follow",
         [&] {
             const int follow = package::WholeNumber(request, "follow", -1);
             if (follow < 0 || follow > static_cast<int>(Follow::Version)) {
                 throw VaultError("There is no such choice of a version.");
             }
             return done([&] { vault.SetFollow(user, number("file"), request.value("parts", std::vector<Id>{}), static_cast<Follow>(follow), package::WholeNumber(request, "version", 0)); });
         }},
        {"storage", [&] { return json(vault.Storage()); }},
        {"check-storage",
         [&] {
             constexpr std::int64_t kAtOnce = 64LL * 1024 * 1024; // Others wait meanwhile.
             return json(vault.CheckContents(user, number("since"), kAtOnce));
         }},
        {"clean-up", [&] { return json(vault.CleanUp(user)); }},
        {"replace-contents", [&] { return done([&] { vault.LogRepair(user, request.value("contents", std::vector<std::string>{})); }); }},
        {"give-up", [&] { return done([&] { vault.GiveUp(user, request.value("ids", std::vector<std::string>{})); }); }},
        {"missing",
         [&] {
             json missing = json::array();
             for (const auto& hash : request.value("contents", std::vector<std::string>{})) {
                 if (vault.HasContent(hash)) {
                     vault.KeepContent(hash);
                 } else {
                     missing.push_back(hash);
                 }
             }
             return missing;
         }},
        {"add-folder", [&] { return json{{"id", vault.AddFolder(user, number("folder"), text("name"))}}; }},
        {"rename-folder", [&] { return done([&] { vault.RenameFolder(user, number("folder"), text("name")); }); }},
        {"delete-folder", [&] { return done([&] { vault.DeleteFolder(user, number("folder")); }); }},
        {"rename-file", [&] { return done([&] { vault.RenameFile(user, number("file"), text("name")); }); }},
        {"move-file", [&] { return done([&] { vault.MoveFile(user, number("file"), number("folder")); }); }},
        {"delete-files", [&] { return done([&] { vault.DeleteFiles(user, files()); }); }},
        {"restore-file", [&] { return done([&] { vault.RestoreFile(user, number("file")); }); }},
        {"check-out", [&] { return done([&] { vault.CheckOut(user, files(), text("computer")); }); }},
        {"undo-check-out", [&] { return done([&] { vault.UndoCheckOut(user, files()); }); }},
        {"commit", [&] { return json(vault.CommitFiles(user, request.get<Commit>())); }},
        {"roll-back", [&] { return done([&] { vault.RollBack(user, number("file"), package::WholeNumber(request, "version", 0), text("comment")); }); }},
        {"set-state",
         [&] {
             const int state = package::WholeNumber(request, "state", -1);
             if (state < 0 || state > static_cast<int>(State::Obsolete)) {
                 throw VaultError("There is no such state.");
             }
             return done([&] { vault.SetState(user, files(), static_cast<State>(state), text("comment")); });
         }},
        {"revise", [&] { return done([&] { vault.Revise(user, files(), text("comment")); }); }},
        {"set-stage", [&] { return done([&] { vault.SetStage(user, files(), text("stage"), text("comment")); }); }},
        {"archive", [&] { return json(vault.Archive()); }},
        {"set-archived", [&] { return done([&] { vault.SetArchived(user, number("folder"), request.value("on", true)); }); }},
        {"notes", [&] { return json(vault.Notes(files())); }},
        {"add-note",
         [&] { return json{{"id", vault.AddNote(user, number("file"), package::WholeNumber(request, "version", 0), text("text"), text("marks"))}}; }},
        {"finish-note", [&] { return done([&] { vault.FinishNote(user, number("note"), request.value("done", true)); }); }},
        {"items", [&] { return json(vault.Items(request.value("numbers", std::vector<std::string>{}))); }},
        {"store-items", [&] { return done([&] { vault.StoreItems(user, request.value("items", std::vector<Item>{})); }); }},
        {"remove-items", [&] { return done([&] { vault.RemoveItems(user, request.value("numbers", std::vector<std::string>{})); }); }},
        {"change-list", [&] { return done([&] { vault.ChangeList(user, text("parent"), request.value("changes", std::vector<ListChange>{})); }); }},
        {"tasks", [&] { return json(vault.TasksOf(user)); }},
        {"branches", [&] { return json(vault.Branches()); }},
        {"branch-files", [&] { return json(vault.FilesOfBranch(number("branch"))); }},
        {"start-branch", [&] { return json{{"id", vault.StartBranch(user, text("name"), files())}}; }},
        {"add-to-branch", [&] { return done([&] { vault.AddToBranch(user, number("branch"), files()); }); }},
        {"take-over",
         [&] {
             const BranchChoice choice{request.value("take", std::vector<Id>{}), request.value("leave", std::vector<Id>{})};
             return done([&] { vault.TakeOver(user, number("branch"), choice, text("comment")); });
         }},
        {"drop-branch", [&] { return done([&] { vault.DropBranch(user, number("branch")); }); }},
        {"orders", [&] { return json(vault.Orders()); }},
        {"order", [&] { return json(vault.Order(number("order"))); }},
        {"add-order", [&] { return json{{"id", vault.AddOrder(user, text("title"), text("reason"))}}; }},
        {"rewrite-order", [&] { return done([&] { vault.RewriteOrder(user, number("order"), text("title"), text("reason")); }); }},
        {"add-to-order",
         [&] {
             const auto action = request.value("obsolete", false) ? OrderAction::MakeObsolete : OrderAction::Release;
             return done([&] { vault.AddToOrder(user, number("order"), files(), action); });
         }},
        {"take-from-order", [&] { return done([&] { vault.TakeFromOrder(user, number("order"), files()); }); }},
        {"keep-old-version", [&] { return done([&] { vault.KeepOldVersion(user, number("order"), files(), text("reason")); }); }},
        {"move-order",
         [&] {
             const int state = package::WholeNumber(request, "state", -1);
             if (state < 0 || state > static_cast<int>(OrderState::Cancelled)) {
                 throw VaultError("There is no such state.");
             }
             return done([&] { vault.MoveOrder(user, number("order"), static_cast<OrderState>(state), text("reason")); });
         }},
        {"share-view", [&] { return json(vault.ShareView(user, text("name"), text("content"), package::WholeNumber(request, "days", 0))); }},
        {"shared-views", [&] { return json(vault.SharedViews(user)); }},
        {"delete-shared-view", [&] { return done([&] { vault.DeleteSharedView(user, number("view")); }); }},
        {"delete-view-comment", [&] { return done([&] { vault.DeleteViewComment(user, number("comment")); }); }},
        {"settings", [&] { return json(vault.Settings()); }},
        {"change-settings", [&] { return done([&] { vault.ChangeSettings(user, request.value("settings", VaultSettings{})); }); }},
        {"annotation-rules", [&] { return json(vault.AnnotationRules()); }},
        {"change-annotation-rules",
         [&] { return done([&] { vault.ChangeAnnotationRules(user, request.value("before", std::vector<std::string>{}), request.value("rules", std::vector<std::string>{})); }); }},
        {"take-numbers", [&] { return json(vault.TakeNumbers(user, package::WholeNumber(request, "count", 1), text("pattern"))); }},
        {"used-numbers", [&] { return json(vault.UsedNumbers(request.value("numbers", std::vector<std::string>{}))); }},
        {"due-releases", [&] { return json(vault.DueReleases(user.name)); }},
        {"store-release-files",
         [&] { return done([&] { vault.StoreReleaseFiles(user, number("file"), request.value("set", ReleaseSet{}), request.value("again", false)); }); }},
        {"pictures", [&] { return json(vault.Pictures(files())); }},
        {"store-pictures", [&] { return done([&] { vault.StorePictures(user, request.value("pictures", std::map<std::string, std::string>{})); }); }},
        {"shapes", [&] { return json(vault.Shapes(request.value("endings", std::vector<std::string>{}))); }},
        {"store-shapes", [&] { return done([&] { vault.StoreShapes(user, request.value("shapes", std::map<std::string, std::string>{})); }); }},
    };
    const auto found = commands.find(command);
    return found == commands.end() ? std::nullopt : std::optional(found->second());
}

bool IsChange(const std::string& command) {
    static const std::set<std::string> kChanges{"add-folder", "rename-folder", "delete-folder", "rename-file", "move-file", "delete-files",
                                                "restore-file", "check-out", "undo-check-out", "commit", "roll-back", "set-state",
                                                "revise", "follow", "give-up", "replace-contents",
                                                "add-order", "rewrite-order", "add-to-order", "take-from-order", "keep-old-version", "move-order",
                                                "start-branch", "take-over", "drop-branch", "add-to-branch",
                                                "change-settings", "take-numbers", "store-release-files", "add-note", "finish-note",
                                                "store-items", "remove-items", "change-list", "set-stage", "set-archived",
                                                "change-annotation-rules"};
    return kChanges.contains(command);
}

int RulesFor(const Vault& vault, const std::string& command, const json& request) {
    constexpr int kBeforeReviews = 6;
    constexpr int kReviews = 7;
    constexpr int kItems = 8;
    constexpr int kOwnStates = 9;
    if (command == "change-annotation-rules") {
        return kRules;
    }
    if (command == "set-stage" || command == "set-archived" || (command == "take-numbers" && !request.value("pattern", std::string()).empty())) {
        return kOwnStates;
    }
    if (command == "store-items" || command == "remove-items" || command == "change-list") {
        return kItems;
    }
    if (command == "add-note" || command == "finish-note") {
        return kReviews;
    }
    if (command == "change-settings") {
        const auto next = request.value("settings", VaultSettings{});
        const auto now = vault.Settings();
        const auto isNewer = [](const VaultSettings& settings) { return !settings.numberRules.empty() || !settings.stages.empty() || !settings.maker.empty(); };
        if (isNewer(next) || isNewer(now)) {
            return kOwnStates;
        }
        return next.reviews != ReviewRules{} || now.reviews != ReviewRules{} ? kReviews : kBeforeReviews;
    }
    return kBeforeReviews;
}

} // namespace spark3d::services::pdm
