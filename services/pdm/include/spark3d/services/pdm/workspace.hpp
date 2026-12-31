#pragma once

#include "spark3d/services/pdm/vault_client.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::services::pdm {

/// How the copy on this computer compares with the vault.
enum class LocalState {
    Missing,   // Not on this computer
    Current,   // The latest version
    Outdated,  // The vault has a newer version
    Changed,   // Checked out here and changed
    Unlocked   // Changed although it is not checked out
};

/// What a model says about itself and the files it needs.
struct ModelFacts {
    std::vector<std::string> uses; // Relative to the folder of the model, with "/"
    std::map<std::string, int> counts;        // How often it holds each of them, 0 for one that is suppressed or no part
    std::map<std::string, int> standardParts; // By key in the library
    Properties properties;
};
/// Reads a SPARK3D document or the link in a work instruction. Any other file has no facts.
[[nodiscard]] ModelFacts ReadFacts(const std::filesystem::path& file);

/// The folder on this computer with the copies of a vault. It has the same folders as the vault, so
/// assemblies find their parts. Files that are not checked out are read-only.
/// Several programs can use one folder at the same time, for example SPARK3D and Spark Vault. Only one of them changes
/// files at a time, and each of them reads the list of files again when another one wrote it.
class Workspace {
public:
    using Progress = std::function<void(const std::string& file, int number, int count)>;

    /// Throws VaultError when the folder belongs to another vault.
    Workspace(VaultClient& client, const VaultClient::About& vault, const std::filesystem::path& root, std::string computer);

    [[nodiscard]] const std::filesystem::path& Root() const noexcept { return root_; }
    /// Refuses to replace these files, because they are open with changes that are not saved yet.
    void Protect(std::set<std::filesystem::path> files) { protected_ = std::move(files); }
    [[nodiscard]] std::filesystem::path PathOf(const std::string& vaultPath) const;
    [[nodiscard]] LocalState StateOf(const FileInfo& file);
    /// Puts this version of a file into another folder, at the same place as in the vault. Takes the copy here if it is
    /// that version.
    std::filesystem::path CopyTo(const FetchItem& item, const std::filesystem::path& folder);
    void SetProgress(Progress progress) { progress_ = std::move(progress); }
    /// Makes a small PNG file of what a file shows, as Base64, or an empty text. Whoever knows shapes gives it to the workspace.
    using Painter = std::function<std::string(const std::filesystem::path& file)>;
    void SetPainter(Painter painter) { painter_ = std::move(painter); }
    /// The files that CheckIn and Add wrote part numbers into since the last call, so that open documents can be read again.
    [[nodiscard]] std::vector<std::filesystem::path> TakeNumbered() { return std::exchange(numbered_, {}); }

    struct Fetched {
        std::vector<std::filesystem::path> changed; // Files that were written
        std::vector<std::string> kept; // Changed here, so they were left alone
        std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moved; // From, to
    };
    /// Gets these files and all parts that they use. With `version`, that version of the only file
    /// and its parts as they were then. `replace` also overwrites files that were changed here
    /// without a check-out, never one that is checked out here.
    Fetched Get(const std::vector<Id>& files, int version = 0, bool replace = false);

    /// Makes a new version that is the same as an older one, and gets it.
    Fetched RollBack(Id file, int version, const std::string& comment);

    /// Gives the file another name or folder in the vault, and to the copy here with what uses it.
    Fetched Rename(Id file, const std::string& name);
    Fetched Move(Id file, Id folder);

    /// The properties that a file has now, also those that the vault does not know because an older version stored it.
    struct PropertyFile {
        FileInfo file;
        std::string problem; // Why they cannot be changed, such as "is Released", or empty
        std::map<std::string, std::string> texts; // As in package::PropertyTexts
    };
    [[nodiscard]] std::vector<PropertyFile> PropertiesIn(const std::vector<Id>& files);
    /// Writes these texts into the files, and stores new versions of them. Those that are checked out here only change on
    /// this computer. Refuses all when one of them cannot be changed.
    Fetched ChangeProperties(const std::map<Id, Properties>& changes, const std::string& comment);

    /// Reserves the files for this user and gets their latest version.
    Fetched CheckOut(const std::vector<Id>& files);
    /// Gives them back and puts the version of the vault in place of the changes.
    Fetched UndoCheckOut(const std::vector<Id>& files);

    /// All parts of an assembly. With `mayStore`, it also counts the parts of files that an older version of SPARK3D checked
    /// in, for which it gets them if they are not here, and leaves the result in the vault.
    [[nodiscard]] Structure PartsList(Id file, int version, bool mayStore);

    /// Sends the right contents again for what is damaged or missing in the vault: from the copies here, or from the folder
    /// of a backup. Returns how many it found.
    int Repair(const std::vector<StorageProblem>& problems, const std::filesystem::path& backup = {});

    /// Other files that these use, that are checked out here too.
    [[nodiscard]] std::vector<FileInfo> CheckedOutParts(const std::vector<Id>& files);
    /// Stores new versions. Parts that are not in the vault yet are added too, and named in the
    /// result, by their paths in the vault. A file without changes gets no new version and no comment;
    /// its path goes into `unchanged`.
    std::vector<std::string> CheckIn(const std::vector<Id>& files, const std::string& comment, bool keepCheckedOut,
                                     std::vector<std::string>* unchanged = nullptr);

    struct NewFile {
        std::filesystem::path source;
        std::string path; // In the vault
        bool known = false; // The same contents are in the vault there already
    };
    /// What adding these files means: they and the parts they use, with the folders they need so
    /// that they still find each other. Refuses files that are in the vault already.
    [[nodiscard]] std::vector<NewFile> PlanAdd(const std::vector<std::filesystem::path>& files, const std::string& folder);
    void Add(const std::vector<NewFile>& plan, const std::string& comment, bool keepCheckedOut);

    /// What is known about a file on this computer without the server. Nothing when it is not a copy
    /// from a vault.
    struct Tracked {
        std::filesystem::path root;
        std::string vault; // Its name
        std::string path;
        Id file = 0;
        bool checkedOut = false;
    };
    [[nodiscard]] static std::optional<Tracked> Find(const std::filesystem::path& file);

private:
    struct Entry {
        std::string path;
        int version = 0;
        std::string content;
        bool checkedOut = false;
        // Of the file when its contents were last looked at, to save reading it again
        std::int64_t seenTime = 0;
        std::int64_t seenSize = -1;
        std::string seenContent;
        /// The file as it is after its released revision was noted in it. That is no change of the user.
        std::string marked{};
    };

    /// Keeps other programs from changing the files here for as long as it exists. One may hold it within another.
    class Hold;

    void Load();
    /// Loads again if another program has written the list since, unless this one is in the middle of its own work.
    void Refresh();
    /// Only while it is held
    void Save();
    /// Empty when the file is not there.
    [[nodiscard]] std::string ContentOf(const std::filesystem::path& file, Entry* entry);
    [[nodiscard]] bool IsMine(const FileInfo& file) const;
    [[nodiscard]] std::string WhyNoProperties(const FileInfo& file) const;
    void WriteProperties(const FileInfo& file, const Properties& texts, Fetched& result);
    /// Someone may have given the file back for this user, or the list here is older.
    void LearnCheckOut(const FileInfo& file);
    /// Get, right after the server gave the `reserved` files to this user.
    Fetched Take(const std::vector<Id>& files, int version, bool replace, const std::set<Id>& reserved);
    void Fetch(const FetchItem& item, bool replace, Fetched& result);
    /// Gives the parts in this copy of the item the names that they have in the vault now.
    static void CorrectLinks(const std::filesystem::path& file, const FetchItem& item);
    void CorrectCopy(const FetchItem& item, Fetched& result);
    void NoteCorrected(Entry& entry, const std::filesystem::path& file);
    /// Refuses to move files that an open model with unsaved changes uses.
    void NeedNoOpenUsers(const std::vector<FetchItem>& list);
    /// Refuses a part that is only here still at the place where `model` finds it.
    void NeedSamePlace(const std::string& model, const std::string& part);
    /// Corrects the other copies here that use the files that were moved.
    void FollowMoves(Fetched& result);
    void Track(Id file, const std::string& path, int version, const std::string& content, bool checkedOut);
    [[nodiscard]] CommitItem ItemFor(const std::filesystem::path& file, const std::string& path);
    /// Notes the released revision in a file that is checked out, so that its parts count on from there.
    void NoteReleased(Id file, Entry& entry);
    /// The last steps before files go into the vault: part numbers for those that are new or changed, and pictures.
    /// `numbers` has those that the vault knows, by file.
    void Finish(Commit& commit, std::vector<std::pair<std::filesystem::path, std::string>>& contents, const std::set<Id>& unchanged,
                const std::map<Id, std::string>& numbers);
    /// Whether the vault has the same contents, or the same with part numbers that it gave
    [[nodiscard]] bool IsSame(const std::filesystem::path& source, const FileInfo& file);
    // Work instructions of Instructor name the model that they show, but work without it. So such a link never stops anything.
    /// Whether the model goes into the vault with the instruction. Both files as whole paths without links.
    [[nodiscard]] bool TakesModel(const std::filesystem::path& instruction, const std::filesystem::path& model) const;
    /// A file that was made here and never came from the vault
    [[nodiscard]] bool IsNewHere(const std::string& path) const;
    /// Lets the copy at `path` in the vault name the file in the vault, when the instruction was made from the copy of it
    /// here. Returns whether it changed.
    bool LinkToVault(const std::filesystem::path& source, const std::filesystem::path& copy, const std::string& path) const;
    /// Forgets the links that lead nowhere, and notes from which version of the model each instruction was made.
    void SettleInstructions(Commit& commit, const std::vector<std::pair<std::filesystem::path, std::string>>& contents);
    /// The version of a file that has these contents, or 0
    [[nodiscard]] int VersionWith(Id file, const std::string& content);
    void Send(const std::vector<std::pair<std::filesystem::path, std::string>>& contents);
    void Report(const std::string& file, int number, int count) const;

    VaultClient& client_;
    VaultClient::About vault_;
    std::filesystem::path root_;
    std::string computer_;
    std::map<Id, Entry> entries_;
    Progress progress_;
    Painter painter_;
    std::vector<std::filesystem::path> numbered_;
    std::set<std::filesystem::path> protected_;
    std::pair<std::int64_t, std::int64_t> read_{}; // Time and size of the list when it was last read or written
    int held_ = 0;
};

} // namespace spark3d::services::pdm
