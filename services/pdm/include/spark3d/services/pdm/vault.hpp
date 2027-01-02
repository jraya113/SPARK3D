#pragma once

#include "spark3d/services/pdm/branches.hpp"
#include "spark3d/services/pdm/change_orders.hpp"
#include "spark3d/services/pdm/design_copy.hpp"
#include "spark3d/services/pdm/folder_rights.hpp"
#include "spark3d/services/pdm/items.hpp"
#include "spark3d/services/pdm/reviews.hpp"
#include "spark3d/services/pdm/vault_settings.hpp"
#include "spark3d/services/pdm/vault_types.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::services::pdm {

/// The rules for changes. An older entry of a vault in a cloud storage is repeated with the rules of its time.
/// 1: Nobody checks whether assemblies contain each other, and a release can change what an earlier one holds.
/// 2: The vault refuses both.
/// 6: A file that others use can get another name or folder.
/// 7: Versions have comments, and the settings have rules for reviews.
/// 8: Part numbers have records, and lists for the workshop differ from the designs.
/// 9: Folders can be archived, files have states with names of the vault, there are several patterns for part numbers, and one
///    computer can make the files of all releases.
/// 10: The vault keeps the rules by which a company annotates its parts.
inline constexpr int kRules = 10;

class FolderRoles;
/// What can be in the folders of a vault.
enum class VaultPart { File, Order, Branch, Note };

/// The vault itself: a folder with a database and the contents of every version. Only the server
/// uses it. Each call either does everything it was asked for or changes nothing, and throws
/// VaultError when it refuses.
class Vault {
public:
    /// Who asks. The role decides what they may do.
    struct User {
        std::string name;
        Role role = Role::Viewer;
    };

    /// Makes a new vault with its first administrator. The folder must be empty or missing.
    static void Create(const std::filesystem::path& folder, const std::string& name, const std::string& administrator,
                       const std::string& password);
    [[nodiscard]] static bool IsVault(const std::filesystem::path& folder);

    explicit Vault(const std::filesystem::path& folder);
    ~Vault();
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    [[nodiscard]] std::string Name() const;
    /// Never changes, so that a computer notices when an address leads to another vault.
    [[nodiscard]] std::string UniqueId() const;
    [[nodiscard]] const std::filesystem::path& Folder() const noexcept { return folder_; }

    // --- Users ---
    /// Nothing when the name or the password is wrong, or the user is turned off.
    [[nodiscard]] std::optional<User> SignIn(const std::string& name, const std::string& password) const;
    /// The role now, or nothing when the user was turned off since signing in.
    [[nodiscard]] std::optional<User> FindUser(const std::string& name) const;
    [[nodiscard]] std::vector<UserInfo> Users() const;
    void AddUser(const User& by, const UserInfo& user, const std::string& password);
    /// Sets the role and whether the user may sign in. The last administrator stays one.
    void ChangeUser(const User& by, const UserInfo& user);
    /// An administrator can set anyone's password, everyone else only their own.
    void SetPassword(const User& by, const std::string& name, const std::string& password);

    // --- Rights in single folders ---
    [[nodiscard]] std::vector<FolderRight> RightsOfFolder(const User& by, Id folder) const;
    /// Puts these in the place of what was set for the folder. Without any, it is like the folder around it.
    void SetRightsOfFolder(const User& by, Id folder, const std::vector<FolderRight>& rights);
    [[nodiscard]] FolderRoles RolesOf(const User& user) const;
    /// The highest one that the user has anywhere.
    [[nodiscard]] Role HighestRole(const User& user) const;
    /// The folders that these are in, or that the files of these orders are in. Those that do not exist are left out.
    [[nodiscard]] std::vector<Id> FoldersOf(VaultPart part, const std::vector<Id>& ids) const;
    /// The last folder on the way to this file that exists.
    [[nodiscard]] Id FolderAt(const std::string& path) const;

    // --- Archive ---
    /// Newest first.
    [[nodiscard]] std::vector<ArchivedFolder> Archive() const;
    /// Puts a folder with all that is in it away, or brings it back. Refused while someone works on something in it.
    void SetArchived(const User& by, Id folder, bool on);
    /// Refuses folders that are archived.
    void NeedNoArchive(const std::vector<Id>& folders) const;

    // --- Looking around ---
    [[nodiscard]] std::vector<FolderInfo> Folders() const;
    [[nodiscard]] std::vector<FileInfo> FilesIn(Id folder) const;
    [[nodiscard]] std::vector<FileInfo> Files(const std::vector<Id>& files) const;
    /// Every word must be in the name, the folder, the revision, the state, a user or a property.
    [[nodiscard]] std::vector<FileInfo> Search(const std::string& text) const;
    [[nodiscard]] std::vector<FileInfo> CheckedOutFiles() const;
    [[nodiscard]] std::vector<FileInfo> DeletedFiles() const;
    [[nodiscard]] FileDetails Details(Id file) const;
    /// Files that have these paths. Unknown paths are left out.
    [[nodiscard]] std::vector<FileInfo> FilesAt(const std::vector<std::string>& paths) const;
    /// The number of the last change, so that others can see that something is new.
    [[nodiscard]] Id LastChange() const;
    /// The next ones after this number, for programs that follow the vault.
    [[nodiscard]] VaultChanges ChangesAfter(Id change, int count) const;
    /// Everything that is needed to open these files. The latest version of each, with the versions of the parts that it
    /// follows, or the fixed ones when it is released. With `version`, that version of the only file, with its parts as they
    /// were then. A folder holds one version of a file, so the one that is used closest to the top wins.
    [[nodiscard]] std::vector<FetchItem> FetchList(const std::vector<Id>& files, int version = 0) const;
    [[nodiscard]] Design DesignOf(const std::vector<Id>& files) const;
    /// All parts of an assembly at all levels, with how many there are.
    [[nodiscard]] Structure PartsList(Id file, int version = 0) const;
    /// Everything that a file ends up in. Old versions count only where something still holds them.
    [[nodiscard]] Structure WhereUsed(Id file) const;
    /// Keeps what was read from files that older versions of SPARK3D checked in.
    void StoreCounts(const User& by, const std::vector<PartCounts>& counts);

    // --- Folders and names ---
    Id AddFolder(const User& by, Id parent, const std::string& name);
    void RenameFolder(const User& by, Id folder, const std::string& name);
    /// Only an empty one.
    void DeleteFolder(const User& by, Id folder);
    /// Refused for a file that others use, or on a move that uses others, because models name their
    /// parts by their place.
    void RenameFile(const User& by, Id file, const std::string& name);
    void MoveFile(const User& by, Id file, Id folder);
    void DeleteFiles(const User& by, const std::vector<Id>& files);
    void RestoreFile(const User& by, Id file);

    // --- Working on files ---
    void CheckOut(const User& by, const std::vector<Id>& files, const std::string& computer);
    /// Gives up the check-out. An administrator can do so for others.
    void UndoCheckOut(const User& by, const std::vector<Id>& files);
    /// Adds new files and new versions, all or none. Returns the files.
    std::vector<Id> CommitFiles(const User& by, const Commit& commit);
    /// Makes an old version the latest one again, as a new version.
    void RollBack(const User& by, Id file, int version, const std::string& comment);
    void SetState(const User& by, const std::vector<Id>& files, State state, const std::string& comment);
    /// Gives files a state that the settings name. An empty name leaves only the state itself.
    void SetStage(const User& by, const std::vector<Id>& files, const std::string& name, const std::string& comment);
    /// Opens released files for changes under the next revision letter.
    void Revise(const User& by, const std::vector<Id>& files, const std::string& comment);
    /// Sets which version of these parts an assembly takes while it is in work. `version` is for Follow::Version.
    void SetFollow(const User& by, Id file, const std::vector<Id>& parts, Follow follow, int version);
    [[nodiscard]] static bool MayMove(State from, State to, Role role);

    // --- Change orders ---
    [[nodiscard]] std::vector<ChangeOrder> Orders() const; // Newest first
    /// With what the order affects now, or did when it was released.
    [[nodiscard]] OrderDetails Order(Id order) const;
    Id AddOrder(const User& by, const std::string& title, const std::string& reason);
    void RewriteOrder(const User& by, Id order, const std::string& title, const std::string& reason);
    /// A file can be in one open order at a time.
    void AddToOrder(const User& by, Id order, const std::vector<Id>& files, OrderAction action);
    void TakeFromOrder(const User& by, Id order, const std::vector<Id>& files);
    /// These assemblies may keep the old version of a part that the order releases or makes obsolete.
    void KeepOldVersion(const User& by, Id order, const std::vector<Id>& assemblies, const std::string& reason);
    /// The review locks the files. A release is refused when it affects something that the reviewers did not see.
    void MoveOrder(const User& by, Id order, OrderState to, const std::string& reason);
    [[nodiscard]] static bool MayMove(OrderState from, OrderState to, Role role);

    // --- Reviews ---
    /// All comments on the versions of these files, oldest first.
    [[nodiscard]] std::vector<Note> Notes(const std::vector<Id>& files) const;
    /// Everyone may write comments. `marks` is what was drawn, or nothing.
    Id AddNote(const User& by, Id file, int version, const std::string& text, const std::string& marks);
    /// For whoever wrote it, and for all who may change files.
    void FinishNote(const User& by, Id note, bool done);
    /// What waits for this user, newest first.
    [[nodiscard]] std::vector<Task> TasksOf(const User& user) const;

    /// Writes something into the history that the server did beside the vault itself.
    void Record(const User& by, const std::string& action, const std::string& detail);

    // --- Items ---
    /// The records of these part numbers, how the lists of these assemblies differ, and the records of what was added
    /// there. Without numbers, everything.
    [[nodiscard]] ItemBook Items(const std::vector<std::string>& numbers) const;
    /// Writes new records, or puts these in the place of those with the same number.
    void StoreItems(const User& by, const std::vector<Item>& items);
    void RemoveItems(const User& by, const std::vector<std::string>& numbers);
    /// Puts these in the place of all changes of this assembly's list. Without any, the list is that of the design.
    void ChangeList(const User& by, const std::string& parent, const std::vector<ListChange>& changes);

    // --- Branches ---
    [[nodiscard]] std::vector<Branch> Branches() const; // The open ones first
    /// How the files of an open branch differ from the main version.
    [[nodiscard]] std::vector<BranchFile> FilesOfBranch(Id branch) const;
    /// Copies files with all their parts, as they are now, into a folder below kBranchFolder. The contents are stored once.
    Id StartBranch(const User& by, const std::string& name, const std::vector<Id>& files);
    /// The same for an open branch. What it has already stays as it is there.
    void AddToBranch(const User& by, Id branch, const std::vector<Id>& files);
    /// What changed in the branch becomes the newest version of the main files, all of it or nothing.
    void TakeOver(const User& by, Id branch, const BranchChoice& choice, const std::string& comment);
    /// Its files go to the deleted ones.
    void DropBranch(const User& by, Id branch);

    // --- Views that open in a web browser ---
    /// Shares contents that were uploaded before. `days` 0 keeps the view until it is deleted.
    SharedView ShareView(const User& by, const std::string& name, const std::string& content, int days);
    /// All that can still be opened, newest first. The comments come without what was drawn. Views whose time is over
    /// come too, without a token, for those who may delete them.
    [[nodiscard]] std::vector<SharedView> SharedViews(const User& by) const;
    /// Removes the view, its comments and its model for good, also when its time is over. Only for the one who shared
    /// it, or an administrator.
    void DeleteSharedView(const User& by, Id view);
    /// Does the same with every view that ended at least kDaysAfterEnd days before `now`, in seconds since 1970. One
    /// without an end stays, and so do all files of the vault. Says how many it deleted.
    int DeleteOldViews(std::int64_t now);
    void DeleteViewComment(const User& by, Id comment);
    /// The view that a link leads to. Nothing when it was deleted or its time is over.
    [[nodiscard]] std::optional<SharedView> FindSharedView(const std::string& token) const;
    [[nodiscard]] std::filesystem::path SharedViewPath(const std::string& token) const;
    /// The name, the text and the mark come from a stranger. Throws when they are too long.
    void AddViewComment(const std::string& token, const ViewComment& comment);

    // --- Shapes, to find similar ones ---
    /// The files whose names end in one of these, such as ".step", in small letters.
    [[nodiscard]] std::vector<ShapeInfo> Shapes(const std::vector<std::string>& endings) const;
    /// Keeps the descriptions of shapes, by the contents that they are of.
    void StoreShapes(const User& by, const std::map<std::string, std::string>& shapes);

    // --- Settings and part numbers ---
    [[nodiscard]] VaultSettings Settings() const;
    void ChangeSettings(const User& by, const VaultSettings& settings);
    /// The rules by which the company annotates its parts. Each is the text of a file with rules, which the vault only keeps.
    [[nodiscard]] std::vector<std::string> AnnotationRules() const;
    /// Refuses when they are not `before` any more, because someone else has changed them.
    void ChangeAnnotationRules(const User& by, const std::vector<std::string>& before, const std::vector<std::string>& rules);
    /// Numbers that no file ever had. `pattern` is one of the settings, or empty for the usual one.
    std::vector<std::string> TakeNumbers(const User& by, int count, const std::string& pattern = {});
    /// Those of these numbers that a file has now.
    [[nodiscard]] std::vector<std::string> UsedNumbers(const std::vector<std::string>& numbers) const;

    // --- Files made at a release ---
    /// Versions that this user released and that nobody has made the files of yet.
    [[nodiscard]] std::vector<DueRelease> DueReleases(const std::string& user) const;
    /// Keeps the files of a released version, whose contents were uploaded before. Without `again`, only while it waits for them.
    void StoreReleaseFiles(const User& by, Id file, const ReleaseSet& set, bool again);

    // --- Pictures for the lists ---
    /// Of the latest versions, as PNG files in Base64. Files without one are left out.
    [[nodiscard]] std::map<Id, std::string> Pictures(const std::vector<Id>& files) const;
    /// Keeps pictures by the contents that they show. One that is too large is left out.
    void StorePictures(const User& by, const std::map<std::string, std::string>& pictures);

    // --- Contents, named by their SHA-256 ---
    /// False for contents that are known to be damaged.
    [[nodiscard]] bool HasContent(const std::string& hash) const;
    /// Throws for a text that is not a hash, so that nothing else is ever reached.
    [[nodiscard]] std::filesystem::path ContentPath(const std::string& hash) const;
    /// A folder for uploads that are not complete yet.
    [[nodiscard]] std::filesystem::path IncomingFolder() const;
    /// Takes over a complete upload whose hash has been checked.
    void AcceptContent(const std::filesystem::path& upload, const std::string& hash);

    // --- Care for the storage ---
    /// Contents that a version or a shared view needs, each once.
    struct NeededContent {
        std::string content;
        Id file = 0; // Has them. 0 for a shared view
        int version = 0;
        std::int64_t size = 0;
        std::string remote; // The ID in the cloud storage
    };
    [[nodiscard]] std::vector<NeededContent> NeededContents() const;
    /// What to tell the user about contents that have a problem.
    [[nodiscard]] StorageProblem ProblemWith(const NeededContent& content, bool isMissing) const;
    [[nodiscard]] StorageReport Storage() const;
    /// Reads contents that were not read after `since`, until it read `mostBytes`. With 0 it starts a new check of all
    /// contents, and the answer holds the `since` to go on with. Damaged ones are set aside, so that anyone who has the
    /// right ones can send them again.
    StorageStep CheckContents(const User& by, std::int64_t since, std::int64_t mostBytes);
    /// Deletes uploads that no version uses, once they are kDaysUnused days old.
    Cleaned CleanUp(const User& by);
    /// Someone is about to use contents that are here already, so that CleanUp leaves them.
    void KeepContent(const std::string& hash);
    void LogRepair(const User& by, const std::vector<std::string>& contents);
    /// Contents in the cloud storage that nobody may name any more, because they are deleted next.
    void GiveUp(const User& by, const std::vector<std::string>& ids);
    [[nodiscard]] bool IsGivenUp(const std::string& id) const;

    // --- A copy of a vault that lives in a cloud storage ---
    /// How far the copy has followed the history of the vault.
    struct Position {
        std::int64_t number = 0; // Of the last entry
        std::string next;        // The ID that the entry after it will have in the storage
    };
    /// Contents that lie in the storage and not here.
    struct RemoteContent {
        std::string id;
        std::int64_t size = 0;
    };
    /// Makes an empty copy without users.
    static void CreateReplica(const std::filesystem::path& folder, const std::string& name, const std::string& id, const Position& position);
    [[nodiscard]] Position At() const;
    void MoveTo(const Position& position);
    [[nodiscard]] std::optional<RemoteContent> FindRemote(const std::string& hash) const;
    void AddRemote(const std::string& hash, const RemoteContent& content);
    /// The same for contents that were damaged or missing there.
    void ReplaceRemote(const std::string& hash, const RemoteContent& content);
    /// Changes get this time instead of the present one, so that every copy says the same. 0 ends it.
    void SetTime(std::int64_t time) noexcept;
    /// Changes follow the rules that SPARK3D had when they were made, see kRules.
    void SetRules(int rules) noexcept;
    /// Undoes every change since it was made, unless Commit is called.
    class Attempt {
    public:
        explicit Attempt(Vault& vault);
        ~Attempt();
        Attempt(const Attempt&) = delete;
        Attempt& operator=(const Attempt&) = delete;
        void Commit();

    private:
        struct Changes;
        std::unique_ptr<Changes> changes_;
    };

    /// Copies the whole vault to a folder that is empty or holds an older backup of the same vault.
    /// Works while the server runs.
    void BackUp(const std::filesystem::path& folder) const;

private:
    /// Without the model, which RemoveUnwanted takes.
    void ForgetView(const User& by, Id view, const std::string& name, const std::string& content);
    /// Removes the models of deleted views, except those that something else still uses.
    void RemoveUnwanted();

    struct Impl;
    std::filesystem::path folder_;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::services::pdm
