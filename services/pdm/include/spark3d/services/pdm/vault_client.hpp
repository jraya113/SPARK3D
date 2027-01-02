#pragma once

#include "spark3d/services/pdm/branches.hpp"
#include "spark3d/services/pdm/change_orders.hpp"
#include "spark3d/services/pdm/design_copy.hpp"
#include "spark3d/services/pdm/folder_rights.hpp"
#include "spark3d/services/pdm/items.hpp"
#include "spark3d/services/pdm/mail.hpp"
#include "spark3d/services/pdm/reviews.hpp"
#include "spark3d/services/pdm/vault_settings.hpp"
#include "spark3d/services/pdm/vault_types.hpp"

#include <QString>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>

class QNetworkReply;

namespace spark3d::services::pdm {

struct ServerAddress {
    QString host = QStringLiteral("localhost");
    int port = 47820;
    /// Of the certificate that the server must show, as in Fingerprint().
    QString fingerprint;
};

/// Reads "server", "server:port" or "[address]:port". Nothing when it is none of these.
[[nodiscard]] std::optional<ServerAddress> ParseAddress(const QString& text);
[[nodiscard]] QString ToText(const ServerAddress& address);

/// Another way to a vault than a Spark Vault server, such as a cloud storage. Takes the commands of the server. Throws VaultError.
class VaultChannel {
public:
    using Progress = std::function<void(std::int64_t done, std::int64_t all)>;
    VaultChannel() = default;
    virtual ~VaultChannel() = default;
    VaultChannel(const VaultChannel&) = delete;
    VaultChannel& operator=(const VaultChannel&) = delete;
    virtual nlohmann::json Call(const std::string& command, const nlohmann::json& request) = 0;
    virtual void Upload(const std::filesystem::path& file, const std::string& hash, const Progress& progress) = 0;
    virtual void Download(const std::string& hash, const std::filesystem::path& file, const Progress& progress) = 0;
    /// Ends the call that is waiting, from any thread, or allows calls again.
    virtual void SetCancelled(bool cancelled) noexcept = 0;
};

/// The connection to a vault, through a Spark Vault server or a channel. Every call waits for the answer, so it belongs on a thread of its
/// own, and must always be used from the same one. Throws VaultError.
class VaultClient {
public:
    struct About {
        std::string name;
        std::string id;
        std::string version; // Of the server
        bool isCloud = false; // Without a server, so without users, passwords and views for the web browser
    };
    struct User {
        std::string name;
        Role role = Role::Viewer;
    };
    /// How much of a transfer is done.
    using Progress = std::function<void(std::int64_t done, std::int64_t all)>;

    explicit VaultClient(ServerAddress address);
    explicit VaultClient(std::unique_ptr<VaultChannel> channel);
    ~VaultClient();
    VaultClient(const VaultClient&) = delete;
    VaultClient& operator=(const VaultClient&) = delete;

    /// The fingerprint that a server shows, for the user to compare. Sends nothing to it.
    [[nodiscard]] static QString AskFingerprint(const ServerAddress& address);

    About Connect();
    User SignIn(const std::string& name, const std::string& password);
    void SignOut();
    [[nodiscard]] const User& Me() const noexcept { return user_; }
    [[nodiscard]] const ServerAddress& Address() const noexcept { return address_; }

    std::vector<FolderInfo> Folders();
    std::vector<FileInfo> FilesIn(Id folder);
    std::vector<FileInfo> Files(const std::vector<Id>& files);
    std::vector<FileInfo> FilesAt(const std::vector<std::string>& paths);
    std::vector<FileInfo> Search(const std::string& text);
    std::vector<FileInfo> CheckedOutFiles();
    std::vector<FileInfo> DeletedFiles();
    FileDetails Details(Id file);
    Id LastChange();
    VaultChanges ChangesAfter(Id change, int count);
    std::vector<FetchItem> FetchList(const std::vector<Id>& files, int version = 0);
    /// The files that these use at all levels, and the drawings and presentations of all of them.
    Design DesignOf(const std::vector<Id>& files);
    Structure PartsList(Id file, int version = 0);
    Structure WhereUsed(Id file);
    void StoreCounts(const std::vector<PartCounts>& counts);
    std::vector<Branch> Branches();
    std::vector<BranchFile> FilesOfBranch(Id branch);
    Id StartBranch(const std::string& name, const std::vector<Id>& files);
    void AddToBranch(Id branch, const std::vector<Id>& files);
    void TakeOver(Id branch, const BranchChoice& choice, const std::string& comment);
    void DropBranch(Id branch);
    std::vector<ChangeOrder> Orders();
    OrderDetails Order(Id order);
    Id AddOrder(const std::string& title, const std::string& reason);
    void RewriteOrder(Id order, const std::string& title, const std::string& reason);
    void AddToOrder(Id order, const std::vector<Id>& files, OrderAction action);
    void TakeFromOrder(Id order, const std::vector<Id>& files);
    void KeepOldVersion(Id order, const std::vector<Id>& assemblies, const std::string& reason);
    void MoveOrder(Id order, OrderState to, const std::string& reason);
    std::vector<Note> Notes(const std::vector<Id>& files);
    Id AddNote(Id file, int version, const std::string& text, const std::string& marks);
    void FinishNote(Id note, bool done);
    /// What waits for this user.
    std::vector<Task> Tasks();
    /// E-mail about these. Only for a vault with a server.
    MailState Mail();
    void SetMailAddress(const std::string& address); // Empty ends it
    /// Without a password, the server keeps the one that it has. For administrators, as the test.
    void SetMailAccount(const MailAccount& account);
    void TestMail(); // To the user's own address. Mail() then says how it went
    /// The records of these numbers and what their lists change, or everything without any.
    ItemBook Items(const std::vector<std::string>& numbers);
    void StoreItems(const std::vector<Item>& items);
    void RemoveItems(const std::vector<std::string>& numbers);
    void ChangeList(const std::string& parent, const std::vector<ListChange>& changes);
    /// Whether all stored files are there and undamaged. A server needs an administrator for this.
    StorageReport Storage();
    /// Reads all files of the vault on the server. `progress` gets how many are done.
    StorageReport CheckStorage(const Progress& progress = {});
    /// Deletes uploads that no version uses.
    Cleaned CleanUp();
    /// Sends these contents again, which are damaged or missing in the vault.
    void Repair(const std::map<std::string, std::filesystem::path>& files);
    void SetFollow(Id file, const std::vector<Id>& parts, Follow follow, int version = 0);

    Id AddFolder(Id parent, const std::string& name);
    void RenameFolder(Id folder, const std::string& name);
    void DeleteFolder(Id folder);
    std::vector<ArchivedFolder> Archive();
    void SetArchived(Id folder, bool on);
    /// What was set for this folder itself. Only for administrators, and not in Google Drive.
    std::vector<FolderRight> RightsOfFolder(Id folder);
    void SetRightsOfFolder(Id folder, const std::vector<FolderRight>& rights);
    void RenameFile(Id file, const std::string& name);
    void MoveFile(Id file, Id folder);
    void DeleteFiles(const std::vector<Id>& files);
    void RestoreFile(Id file);

    void CheckOut(const std::vector<Id>& files, const std::string& computer);
    void UndoCheckOut(const std::vector<Id>& files);
    std::vector<Id> CommitFiles(const Commit& commit);
    void RollBack(Id file, int version, const std::string& comment);
    void SetState(const std::vector<Id>& files, State state, const std::string& comment);
    /// Gives files a state that the settings name, or takes it away with an empty name.
    void SetStage(const std::vector<Id>& files, const std::string& name, const std::string& comment);
    void Revise(const std::vector<Id>& files, const std::string& comment);

    std::vector<UserInfo> Users();
    void AddUser(const UserInfo& user, const std::string& password);
    void ChangeUser(const UserInfo& user);
    void SetPassword(const std::string& name, const std::string& old, const std::string& password);
    void StopServer();

    SharedView ShareView(const std::string& name, const std::string& content, int days);
    std::vector<SharedView> SharedViews();
    void DeleteSharedView(Id view);
    void DeleteViewComment(Id comment);

    VaultSettings Settings();
    void ChangeSettings(const VaultSettings& settings);
    std::vector<std::string> AnnotationRules();
    void ChangeAnnotationRules(const std::vector<std::string>& before, const std::vector<std::string>& rules);
    std::vector<std::string> TakeNumbers(int count, const std::string& pattern = {});
    std::vector<std::string> UsedNumbers(const std::vector<std::string>& numbers);
    std::vector<DueRelease> DueReleases();
    /// The contents have to be sent before.
    void StoreReleaseFiles(Id file, const ReleaseSet& set, bool again);
    std::map<Id, std::string> Pictures(const std::vector<Id>& files);
    void StorePictures(const std::map<std::string, std::string>& pictures); // By the contents that they show

    std::vector<ShapeInfo> Shapes(const std::vector<std::string>& endings);
    void StoreShapes(const std::map<std::string, std::string>& shapes);

    /// Which of these contents the server does not have yet.
    std::vector<std::string> Missing(const std::vector<std::string>& contents);
    void Upload(const std::filesystem::path& file, const std::string& hash, const Progress& progress = {});
    /// Writes the contents to `file`, and leaves nothing there when they do not arrive whole.
    void Download(const std::string& hash, const std::filesystem::path& file, const Progress& progress = {});

    /// Ends the call that is waiting, from any thread.
    void Cancel() noexcept { SetCancelled(true); }
    /// Allows calls again after Cancel.
    void Resume() noexcept { SetCancelled(false); }

private:
    void SetCancelled(bool cancelled) noexcept;
    nlohmann::json Call(const char* command, const nlohmann::json& request);
    void Wait(QNetworkReply& reply);
    void Check(QNetworkReply& reply, const std::string& body);

    struct Network;
    ServerAddress address_;
    std::unique_ptr<Network> network_;
    std::unique_ptr<VaultChannel> channel_; // Used in place of the server
    std::string token_;
    User user_;
    std::atomic<bool> cancelled_{false};
};

} // namespace spark3d::services::pdm
