#pragma once

#include "pdm_folders.hpp"
#include "pdm_preview.hpp"
#include "pdm_session.hpp"

#include <QDialog>
#include <QPointer>
#include <QWidget>

#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <vector>

class QLabel;
class QLineEdit;
class QTableWidget;
class QTabWidget;
class QTimer;
class QTreeWidget;
class QToolButton;
class QVBoxLayout;

namespace spark3d::ui::desktop {

class PdmFinder;
class PdmInstructions;
class PdmListPictures;
class PdmReleaseFiles;
class PdmTasks;
class TypedText;

enum class PdmCommand {
    Connect, Users, ServerInfo,
    AddFiles, AddDocument, NewFolder,
    GetLatest, GetVersion, CheckOut, CheckIn, UndoCheckOut, Open, Place,
    ToInWork, ToReview, Release, Obsolete, NewRevision,
    Refresh, Rename, Move, Delete, Restore, RollBack,
    ShareView, SharedViews,
    PartsList, WhereUsed, PartVersions,
    Storage, VaultSettings,
    Orders, ProductionFiles,
    Branches, CopyDesign,
    Find, SameShape, EditProperties,
    Comments, Waiting, WhatChanged,
    Items, ManufacturingList,
    FolderRights, Archive, OwnState, Mail
};

/// What the page needs from the window around it.
struct PdmHost {
    std::function<QString()> documentFile; // Empty when it was never saved
    std::function<bool()> isModified;
    std::function<bool()> save;            // Asks where to, when it was never saved
    std::function<QString()> newName;      // What a document that was never saved could be called, without an ending
    std::function<QString(const QString& name)> withEnding; // The name with the ending for the kind of this document
    std::function<bool(const QString& file)> saveAs;        // Without asking for the place
    std::function<std::vector<QString>()> usedFiles;        // The document needs these
    std::function<std::vector<QString>(bool onlyModified)> openFiles; // Of all open documents
    std::function<bool(const QString& file)> saveFile;                // If it is open and has changes
    std::function<void(const QString& file)> open;
    std::function<void(const QString& file)> place;  // Into the open assembly
    /// Reads `file` into the document that was open from `from`, dropping its changes.
    std::function<void(const QString& from, const QString& file)> reload;
    std::function<void()> updateParts; // Of the open assemblies
    std::function<void(const QString& from, const QString& to)> moved;
    std::function<QString()> viewName;                    // What a view of the open model could be called
    std::function<QByteArray(QString& problem)> makeView; // For the web browser. Empty with a problem
};

/// The page of the Spark Vault tab: the folders and files of the vault, and what is known about one file.
class PdmPage final : public QWidget {
    Q_OBJECT

public:
    PdmPage(PdmHost host, QWidget* parent);
    ~PdmPage() override;

    void Do(PdmCommand command);
    [[nodiscard]] bool Can(PdmCommand command) const;
    [[nodiscard]] bool IsConnected() const { return connected_; }
    [[nodiscard]] bool IsIdle() const { return session_.IsIdle() && !reloadSoon_; }
    [[nodiscard]] const PdmReleaseFiles& ReleaseFiles() const { return *releases_; }
    /// The folder with the copies. Empty while not connected.
    [[nodiscard]] QString Root() const { return root_; }
    /// Reserves a file that has changes in the open document, and waits. Refuses when the vault has
    /// a newer version than the document started from. Returns whether it worked.
    /// Why it did not work, or nothing.
    [[nodiscard]] std::optional<QString> CheckOutForSave(services::pdm::Id file);
    /// Whether a document can go into the vault under a new name.
    enum class NewFile {
        NoVault,      // Nobody has connected to one on this computer yet.
        NotConnected, // There is one, and connecting to it comes first.
        MayNotAdd,    // The user may only look.
        UsesOthers,   // It uses files outside the folder of the vault, where the vault cannot find them.
        Ready
    };
    [[nodiscard]] NewFile PlaceForNew() const;
    /// Whether this computer was connected to a vault before.
    [[nodiscard]] static bool KnowsVault();
    /// Asks how to connect, as the button does, and calls `then` once the vault is connected and read.
    void ConnectFor(std::function<void()> then);
    /// Asks for a name, saves the document in the folder of the vault and adds it there, and waits. Returns whether it
    /// was saved, even when the vault did not take it.
    bool SaveNew(QWidget* parent);
    [[nodiscard]] QString VaultName() const { return QString::fromStdString(vault_.name); }
    [[nodiscard]] const std::string& VaultId() const { return vault_.id; }
    [[nodiscard]] const std::string& UserName() const { return me_.name; }
    /// Runs the work and waits for it. Returns why it did not work, or nothing. The user is told.
    std::optional<QString> Wait(const QString& title, std::function<void(PdmSession::Access&)> work);
    /// Asks the vault something in the background. `failed` gets why there is no answer.
    void Ask(std::function<std::string(PdmSession::Access&)> work, std::function<void(const std::string&)> done, std::function<void(const QString&)> failed);
    /// Gets the selected file and its parts, and hands `use` the copy on this computer.
    void UseSelected(std::function<void(const QString& file)> use);
    /// Gets the file and its parts, and opens it.
    void OpenFromVault(services::pdm::Id file, const QString& path);
    /// Hands the shapes of all files with these endings to `done`. Files whose shape the vault does not know are
    /// fetched and given to `describe`, which runs on another thread, and the vault keeps what it says.
    void DescribeShapes(const std::vector<std::string>& endings, std::function<std::string(const std::filesystem::path&)> describe,
                        std::function<bool(const std::string&)> isKnown,
                        std::function<void(const std::vector<services::pdm::ShapeInfo>&)> done, std::function<void(const QString&)> failed);
    void CancelShapes() { session_.Cancel(); }
    /// Rows of this height that a finger can hit and drag, or 0 for the mouse.
    void UseByTouch(int rowHeight);
    /// Reads the vault again soon, for example because a file here was saved.
    void ReloadSoon();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override; // The pointer over the list

signals:
    void StateChanged(); // Other commands can be used now
    void VaultRead();    // After connecting, and after every change that someone made
    void Message(const QString& text);
    void Refused(const QString& reason);
    void ShapeProgress(int done, int all);

private:
    /// The window with the users
    void ShowUsers();
    /// Adds files that the user picks
    void AskForFiles();
    /// Adds the open document
    void AddOpenDocument();
    /// Makes a folder
    void AddNewFolder();
    /// Gives back files without their changes
    void GiveBack(int count, const std::vector<services::pdm::Id>& ids);
    /// Starts a revision
    void StartRevision(const std::vector<services::pdm::Id>& ids, int count);
    /// Looks for files by what the user asks
    void FindFiles();
    /// Looks for files with the same shape
    void FindSameShape(int count);
    /// Brings a deleted file back
    void RestoreFile(const std::vector<services::pdm::Id>& ids);
    /// The parts list of a file, or where it is used
    void ShowStructure(PdmCommand command);
    /// Shows the branches or the change orders
    void ShowBranchesOrOrders(PdmCommand command);
    /// Files for production
    void ShowProductionFiles();
    /// Where the files of the vault are
    void ShowStorage();
    /// The folders, the files, and what belongs to a file
    void BuildLists(QVBoxLayout* column);
    /// The line that shows what the page waits for
    void BuildBusyLine(QVBoxLayout* column);
    /// What a click in the lists does
    void ConnectLists();
    using Id = services::pdm::Id;
    using Problem = services::pdm::VaultError;
    enum class View { Folder, Search, Found, CheckedOut, Deleted };
    struct Row {
        services::pdm::FileInfo file;
        services::pdm::LocalState here = services::pdm::LocalState::Missing;
    };
    struct Listing {
        std::vector<services::pdm::FolderInfo> folders;
        std::vector<Row> rows;
        Id change = 0;
    };

    void Build();
    QTableWidget* MakeTable(const char* name, const QStringList& headers, int wide, QWidget* parent);
    void Tell(const QString& text);
    void Fail(const Problem& problem);

    // Connection
    void Connect();
    void SetUpServer();
    /// Signs in at Google if needed, and finds the vault that `login` leaves open.
    void OpenDrive(PdmSession::Login login, bool choose);
    void SignInToGoogle(const PdmSession::Login& login, bool choose);
    void ChooseVault(PdmSession::Login login, const DriveLogin::Contents& drive, bool choose);
    void CheckServer(PdmSession::Login login);
    void SignIn(const PdmSession::Login& login, const QString& makeVault);
    void Connected(const PdmSession::Login& login, const services::pdm::VaultClient::About& vault, const services::pdm::VaultClient::User& me,
                   const QString& root);
    void Disconnect(const QString& reason);
    void ShowServerInfo();
    void ShowSettings();
    void ArchiveFolder();
    void SetOwnState();

    // Lists
    void Reload();
    void Show(const Listing& listing);
    void ShowDetails();
    /// Shows what this file looks like, or the selected one for 0.
    void ShowPreview(Id file);
    void Show(const services::pdm::FileDetails& details);
    void ClearDetails();
    void Changed(); // The selection
    void Look();    // Whether someone else changed the vault

    // Commands
    [[nodiscard]] std::vector<const Row*> Selected() const;
    [[nodiscard]] std::vector<Id> SelectedIds() const;
    /// What the user may do with all selected files, or in the folder that is shown.
    [[nodiscard]] services::pdm::Role RoleHere() const;
    [[nodiscard]] bool MayEdit() const { return connected_ && RoleHere() >= services::pdm::Role::Editor; }
    /// Whether the user may change files in some folder.
    [[nodiscard]] bool MayEditSome() const { return connected_ && folders_.HighestRole() >= services::pdm::Role::Editor; }
    /// The open files that have unsaved changes, without those at these places in the vault.
    [[nodiscard]] std::set<std::filesystem::path> OpenChanges(const std::set<QString>& except = {}) const;
    [[nodiscard]] QString HerePath(const std::string& vaultPath) const { return root_ + QLatin1Char('/') + QString::fromStdString(vaultPath); }
    void Send(const QString& title, std::function<void(PdmSession::Access&)> work, const QString& done);
    void Fetch(const QString& title, std::function<services::pdm::Workspace::Fetched(services::pdm::Workspace&)> work, const QString& done,
               std::function<void()> after = {}, bool dropChanges = false);
    void Took(const services::pdm::Workspace::Fetched& fetched, const QString& done, bool dropChanges);
    /// Reads open documents again that got a part number in their files.
    void TakeNumbers(PdmSession::Access& access);
    /// Where a new document most likely belongs
    [[nodiscard]] Id FolderForNew() const;
    void AddFiles(const std::vector<std::filesystem::path>& files, const QString& document);
    void CheckIn();
    void ShareView();
    void ShowViews(Id select);
    void ChangeState(services::pdm::State state);
    void SetPartVersions();
    void PickVersion(bool rollBack);
    void Rename();
    void Move();
    void CopyDesign();
    void EditProperties();
    void ShowFound();
    void GoTo(Id folder);
    void ShowComments(const services::pdm::FileInfo& file);
    void ShowTasks();
    void Delete();
    /// Asks for a comment. Nothing when the user changed their mind.
    [[nodiscard]] std::optional<QString> AskComment(const QString& title, const QString& text);

    PdmHost host_;
    PdmSession session_;
    bool connected_ = false;
    PdmSession::Login login_;
    std::function<void()> whenConnected_; // Waits for a connection
    std::optional<PdmSession::Login> tried_; // What the user typed for a connection that did not come about
    services::pdm::VaultClient::About vault_;
    services::pdm::VaultClient::User me_;
    QString root_;

    View view_ = View::Folder;
    Id folder_ = 0;
    std::optional<QString> lastSaved_; // The folder of the last new file, as a path in the vault
    PdmFolders folders_;
    std::vector<Row> rows_;
    std::optional<services::pdm::FileDetails> details_;
    Id change_ = 0;
    bool looking_ = false;
    bool reloadSoon_ = false;
    int rowHeight_ = 0; // For fingers, or 0
    int listing_ = 0; // Number of the newest question, so that late answers are dropped
    int asked_ = 0;
    int previewed_ = 0;   // The same for the preview
    Id previewOf_ = 0;    // The file in the preview
    Id pointed_ = 0;      // The file under the pointer
    QTimer* resting_ = nullptr;
    PdmPreview* preview_ = nullptr;
    PdmListPictures* pictures_ = nullptr;
    PdmReleaseFiles* releases_ = nullptr;
    std::unique_ptr<PdmFinder> finder_;
    PdmTasks* tasks_ = nullptr;
    PdmInstructions* instructions_ = nullptr;

    QPointer<QDialog> code_; // While the user signs in at Google with a code
    QTimer* timer_ = nullptr;
    QLabel* title_ = nullptr;
    QLineEdit* search_ = nullptr;
    TypedText* typed_ = nullptr; // What is in it, with the word that is still being typed
    QToolButton* showsPictures_ = nullptr;
    QLabel* welcome_ = nullptr;
    QWidget* content_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QTableWidget* table_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QTableWidget* properties_ = nullptr;
    QTableWidget* versions_ = nullptr;
    QTableWidget* uses_ = nullptr;
    QTableWidget* usedIn_ = nullptr;
    QTableWidget* history_ = nullptr;
    QWidget* busy_ = nullptr;
    QLabel* busyText_ = nullptr;
};

} // namespace spark3d::ui::desktop
