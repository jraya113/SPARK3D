#pragma once

#include "database.hpp"
#include "link_graph.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

/// What the parts of the vault share. Each group of commands has a file of its own (vault_*.cpp).
namespace spark3d::services::pdm {

inline constexpr int kPasswordRounds = 210000; // For PBKDF2 with SHA-512, as OWASP recommends

/// Names that differ only in case are the same file on Windows, so they are the same here.
[[nodiscard]] std::string KeyOf(const std::string& name);
[[nodiscard]] std::int64_t Now();
/// 256 random bits.
[[nodiscard]] std::string NewSecret();
[[nodiscard]] std::string HashPassword(const std::string& password, const std::string& salt, int rounds);
void CheckPassword(const std::string& password);
[[nodiscard]] std::string CleanUserName(const std::string& name);
/// Refuses a user with a lower role.
void Need(const Vault::User& user, Role role);
void CheckComment(const std::string& comment);

inline constexpr const char* kFileColumns =
    "SELECT f.id, f.folder, f.name, f.version, f.state, f.revision, f.locked_by, f.locked_on, f.locked_at, f.deleted, "
    "v.content, v.size, v.author, v.time, v.comment, v.id, (SELECT s.stage FROM file_stages s WHERE s.file = f.id) FROM files f JOIN versions v ON v.file = f.id AND v.number = f.version ";

struct Vault::Impl {
    explicit Impl(const std::string& file) : db(file) {}
    mutable Database db;
    LinkGraph graph{db};
    std::int64_t time = 0; // Of a change that is repeated here
    int rules = kRules;

    [[nodiscard]] std::int64_t Clock() const { return time != 0 ? time : Now(); }

    [[nodiscard]] std::string Meta(const std::string& key) const;
    void Log(Id file, const User& by, const std::string& action, const std::string& detail = {});
    /// With a "/" at the end, or nothing for the top.
    [[nodiscard]] std::string FolderPath(Id folder) const;
    void NeedFolder(Id folder) const { static_cast<void>(FolderPath(folder)); }

    [[nodiscard]] std::vector<FileInfo> Read(Statement rows) const;
    [[nodiscard]] FileInfo File(Id file) const;
    /// Refuses deleted ones.
    [[nodiscard]] FileInfo LiveFile(Id file) const;
    [[nodiscard]] std::optional<Id> FindFolder(Id parent, const std::string& name) const;
    [[nodiscard]] std::optional<Id> FindFile(Id folder, const std::string& name) const;
    [[nodiscard]] std::optional<Id> FindPath(const std::string& path) const;
    /// Files and folders share their names, as on a disk.
    void NeedFreeName(Id folder, const std::string& name) const;
    Id MakeFolder(const User& by, Id parent, const std::string& name);
    [[nodiscard]] Id VersionRow(Id file, int number) const;
    /// Gives the file the state and the revision of the version that an assembly holds. The file can be further by now.
    void BeAtVersion(FileInfo& f, const LinkGraph::Node& node) const;
    Id AddVersion(const User& by, Id file, const std::string& content, std::int64_t size, const std::string& comment);
    /// The same contents, properties and parts once more, as the latest version.
    Id RepeatVersion(const User& by, Id file, Id version, const std::string& comment);
    void StoreCounts(Id version, const std::map<std::string, int>& parts, const std::map<std::string, int>& standard);
    /// Refuses the change when one of these files would contain itself.
    void NeedNoLoop(const std::vector<Id>& files) const;
    /// What a release did before kRules 2.
    void ReleaseAsBefore(const FileInfo& f, const std::set<Id>& together);
    /// Refuses the release of an assembly with a part that has no released version to take. `together` are released with it.
    void NeedReleasedParts(const FileInfo& f, const std::set<Id>& together) const;
    /// Writes down which versions of their parts these files have now that they are released. What an earlier release holds
    /// never changes, so a file that was released before gets a new version.
    void FixParts(const User& by, const std::vector<Id>& files);
    /// The first file that uses this one now or did so in an old version, and is not in `except`.
    [[nodiscard]] std::optional<std::string> UserOf(Id file, bool latestOnly, const std::set<Id>& except = {}) const;
    /// Before these files get another name or folder: notes how the versions that use them or are them name their parts.
    void KeepNames(const std::set<Id>& moving);
    /// The names in this version of a file that are no longer right.
    [[nodiscard]] std::vector<OldLink> OldLinks(Id file, Id version) const;
    /// Refuses another name for a file while somebody changes a model that uses it. `together` move with it.
    void NeedFreeUsers(const FileInfo& f, const std::set<Id>& together = {}) const;
    /// What the latest version of a file uses, or is used by.
    [[nodiscard]] std::vector<Link> Uses(Id file) const;
    [[nodiscard]] std::vector<Link> UsedIn(Id file) const;
    void NotCheckedOut(const FileInfo& f) const;
    [[nodiscard]] int Administrators() const;
    /// Moves files to another state, also those of a change order.
    void SetStates(const User& by, const std::vector<Id>& files, State state, const std::string& comment);

    [[nodiscard]] VaultSettings Settings() const;
    void Store(const VaultSettings& settings);
    /// The latest versions of these files, which were just released, wait for the files that a release makes.
    void NoteDue(const User& by, const std::vector<Id>& files);
    [[nodiscard]] std::vector<ReleaseSet> ReleaseSets(Id file) const;
    void StorePicture(const std::string& content, const std::string& picture);

    /// Why this user cannot approve files that they changed, or the order, or nothing.
    [[nodiscard]] std::string NoSecondPerson(const User& by, const std::vector<FileInfo>& files) const;
    [[nodiscard]] std::string MayNotApprove(const User& by, const ChangeOrder& order) const;
    /// Refuses the release of files with open comments, when the vault wants that.
    void NeedNotesDone(const std::vector<Id>& files) const;
    [[nodiscard]] std::vector<Note> ReadNotes(Statement rows) const;
    void OrderTasks(const User& user, std::vector<Task>& tasks) const;

    [[nodiscard]] ChangeOrder Order(Id order) const;
    /// Refuses an order that is no draft any more.
    [[nodiscard]] ChangeOrder Draft(Id order) const;
    void Touch(Id order);
    /// Refuses a file that an open change order holds.
    void NotInOrder(const FileInfo& f) const;
    [[nodiscard]] std::vector<OrderFile> OrderFiles(const ChangeOrder& order) const;
    void AddImpact(const OrderFile& item, const std::set<Id>& together, std::map<std::pair<Id, int>, OrderImpact>& found) const;
    [[nodiscard]] std::vector<OrderImpact> Impact(const ChangeOrder& order, const std::vector<OrderFile>& files) const;
    /// A hash of what the reviewers see.
    [[nodiscard]] std::string Proposal(const std::vector<OrderFile>& files, const std::vector<OrderImpact>& impact) const;
    void NeedDecisions(const ChangeOrder& order, const std::vector<OrderImpact>& impact) const;
    void ReleaseOrder(const User& by, const ChangeOrder& order, const std::vector<OrderFile>& files, const std::vector<OrderImpact>& impact,
                      const std::string& reason);
    [[nodiscard]] std::string LinesOf(const std::vector<OrderFile>& files) const;

    /// Refuses one that was taken over or dropped.
    [[nodiscard]] Branch OpenBranch(Id branch) const;
    /// The folder of the open branch that a file lies in, or nothing.
    [[nodiscard]] std::optional<std::string> BranchOf(Id file) const;
    /// The folder below `top` where `path` leads, and the name of the file.
    Id FolderFor(const User& by, Id top, const std::string& path, std::string& name);
    /// A new file with the contents of another one, which the vault stores only once.
    Id CopyFile(const User& by, const FetchItem& from, Id top, const std::string& path, const std::string& comment);
    /// The properties, counts and parts of a version. `instead` names the files that take the place of others.
    void CopyFacts(Id from, Id to, const std::map<Id, Id>& instead);
    [[nodiscard]] std::vector<BranchFile> BranchFiles(const Branch& branch) const;
    /// Leaves out those that the branch has already.
    void CopyIntoBranch(const User& by, const Branch& branch, const std::vector<FetchItem>& list);
    /// Refuses a model that would not find its parts from its place in the main version.
    void NeedSamePlaces(const Branch& branch, const BranchFile& item) const;
    /// What changes in the main version. Refuses it when something is in the way.
    [[nodiscard]] std::vector<BranchFile> ToTakeOver(const Branch& branch, const BranchChoice& choice) const;
    void CloseBranch(const User& by, const Branch& branch, BranchState state);
    /// The empty folders of branches that are over. They stay for the deleted files in them.
    [[nodiscard]] std::set<Id> ClosedFolders() const;
    /// The archived folders and all folders in them.
    [[nodiscard]] std::set<Id> ArchivedFolders() const;
    /// The file no longer has a state with a name of its own.
    void ForgetStage(Id file) { db.Run("DELETE FROM file_stages WHERE file = ?", file); }

    /// Adds a line to the record about releases. `order` is 0 without a change order.
    void Audit(const User& by, const std::string& action, const std::string& reason, const std::string& files, Id order = 0);
    [[nodiscard]] std::vector<AuditRecord> RecordOf(Id order) const;
    [[nodiscard]] bool IsRecordIntact() const;
    /// The right contents arrived again.
    void Repaired(const std::string& content, const std::filesystem::path& folder);
    void StorePassword(const std::string& name, const std::string& password);
    void InsertUser(const UserInfo& user, const std::string& password);
};

} // namespace spark3d::services::pdm
