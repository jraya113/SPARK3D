#include "spark3d/services/pdm/workspace.hpp"

#include "content_hash.hpp"
#include "part_counts.hpp"

#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/linked_file.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/package/safe_file.hpp"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr const char* kIndexFile = ".spark3d-pdm.json";
constexpr const char* kLockFile = ".spark3d-pdm.lock";
constexpr int kWaitForOthers = 5000; // Milliseconds

std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

fs::path FromUtf8(const std::string& text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

QString Name(const fs::path& path) {
    return QString::fromStdU16String(path.u16string());
}

std::string KeyOf(const std::string& text) {
    return QString::fromStdString(text).normalized(QString::NormalizationForm_C).toCaseFolded().toStdString();
}

std::string HashOf(const fs::path& path) {
    const auto hash = TryHashOf(path);
    if (!hash) {
        QFile file(Name(path)); // Knows the reason
        static_cast<void>(file.open(QIODevice::ReadOnly));
        throw VaultError(Utf8(path) + " cannot be read. " + file.errorString().toStdString());
    }
    return *hash;
}

/// Read-only reminds every program, also those that know nothing of the vault.
void SetWritable(const fs::path& path, bool writable) {
    std::error_code failed;
    fs::permissions(path, writable ? fs::perms::owner_write : fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    writable ? fs::perm_options::add : fs::perm_options::remove, failed);
}

void Remove(const fs::path& path) {
    std::error_code failed;
    SetWritable(path, true); // Windows does not delete a read-only file.
    fs::remove(path, failed);
}

/// Puts `from` in the place of `to`.
void Replace(const fs::path& from, const fs::path& to) {
    std::error_code failed;
    if (fs::exists(to, failed)) {
        SetWritable(to, true);
    }
    fs::rename(from, to, failed);
    if (failed) {
        const std::string reason = failed.message();
        Remove(from);
        throw VaultError(Utf8(to) + " cannot be replaced. Close other programs that use it. " + reason);
    }
}

void MakeFolder(const fs::path& folder) {
    std::error_code failed;
    fs::create_directories(folder, failed);
    if (!fs::is_directory(folder, failed)) {
        throw VaultError("The folder " + Utf8(folder) + " could not be made.");
    }
}

/// A text of the JSON object, or nothing.
std::string TextIn(const json& object, const char* name) {
    if (!object.is_object()) {
        return {};
    }
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool IsInside(const fs::path& path, const fs::path& folder) {
    const fs::path relative = path.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != fs::path("..");
}

std::pair<std::int64_t, std::int64_t> StampOf(const fs::path& file) {
    const QFileInfo info(Name(file));
    return info.exists() ? std::pair<std::int64_t, std::int64_t>{info.lastModified().toMSecsSinceEpoch(), info.size()} : std::pair<std::int64_t, std::int64_t>{};
}

} // namespace

class Workspace::Hold {
public:
    /// Throws VaultError when another program does not finish soon.
    explicit Hold(Workspace& files) : files_(files), lock_(LockOf(files)) {
        if (!Try(kWaitForOthers)) {
            throw VaultError(lock_.error() == QLockFile::LockFailedError
                                 ? "Another program is working with the files in " + Utf8(files.root_) + ". Try again when it has finished."
                                 : "The folder " + Utf8(files.root_) + " cannot be written.");
        }
    }
    /// Holds nothing when another program is at work.
    struct IfFree {};
    Hold(Workspace& files, IfFree) : files_(files), lock_(LockOf(files)) { static_cast<void>(Try(0)); }
    ~Hold() {
        if (holds_) {
            --files_.held_;
        }
    }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return holds_; }

private:
    static QString LockOf(const Workspace& files) { return Name(files.root_ / kLockFile); }

    bool Try(int wait) {
        if (files_.held_ == 0) {
            lock_.setStaleLockTime(0); // A long download is no crash. Qt still sees when the other program is gone.
            if (!lock_.tryLock(wait)) {
                return false;
            }
            files_.Load();
        }
        ++files_.held_;
        holds_ = true;
        return true;
    }

    Workspace& files_;
    QLockFile lock_;
    bool holds_ = false;
};

Workspace::Workspace(VaultClient& client, const VaultClient::About& vault, const fs::path& root, std::string computer)
    : client_(client), vault_(vault), root_(root), computer_(std::move(computer)) {
    MakeFolder(root_);
    if (StampOf(root_ / kIndexFile) != read_) {
        Load(); // Only looking works also while another program is busy.
        return;
    }
    const Hold hold(*this);
    Save();
}

void Workspace::Refresh() {
    if (held_ == 0 && StampOf(root_ / kIndexFile) != read_) {
        Load();
    }
}

void Workspace::Load() {
    const auto stamp = StampOf(root_ / kIndexFile); // Before reading, so that a later change is seen
    QFile file(Name(root_ / kIndexFile));
    if (!file.exists()) {
        return; // Written with the first change
    }
    if (!file.open(QIODevice::ReadOnly)) {
        throw VaultError("The list of files in " + Utf8(root_) + " cannot be read. " + file.errorString().toStdString());
    }
    const QByteArray text = file.readAll();
    std::map<Id, Entry> entries;
    try {
        const json index = json::parse(text.constBegin(), text.constEnd());
        if (index.at("vault").get<std::string>() != vault_.id) {
            throw VaultError("The folder " + Utf8(root_) + " holds the files of another vault. Choose another folder for this one.");
        }
        for (const auto& [id, saved] : index.at("files").items()) {
            entries[std::stoll(id)] = {saved.at("path").get<std::string>(), package::WholeNumber(saved.at("version")), saved.at("content").get<std::string>(),
                                        saved.at("checkedOut").get<bool>(), package::WholeNumber<std::int64_t>(saved.at("time")),
                                        package::WholeNumber<std::int64_t>(saved.at("size")), saved.at("seen").get<std::string>(), TextIn(saved, "marked")};
        }
    } catch (const VaultError&) {
        throw;
    } catch (const std::exception&) {
        throw VaultError("The list of files in " + Utf8(root_) + " is damaged. Move the folder away and get the files again.");
    }
    for (auto& [id, entry] : entries) { // What was found out here about the contents need not be found out again.
        if (const auto known = entries_.find(id); known != entries_.end() && known->second.path == entry.path && known->second.seenTime > entry.seenTime) {
            entry.seenTime = known->second.seenTime;
            entry.seenSize = known->second.seenSize;
            entry.seenContent = known->second.seenContent;
        }
    }
    entries_ = std::move(entries);
    read_ = stamp;
}

void Workspace::Save() {
    json files = json::object();
    for (const auto& [id, entry] : entries_) {
        files[std::to_string(id)] = {{"path", entry.path},         {"version", entry.version},  {"content", entry.content}, {"checkedOut", entry.checkedOut},
                                     {"time", entry.seenTime}, {"size", entry.seenSize}, {"seen", entry.seenContent}};
        if (!entry.marked.empty()) {
            files[std::to_string(id)]["marked"] = entry.marked;
        }
    }
    const std::string text = json{{"vault", vault_.id}, {"name", vault_.name}, {"files", files}}.dump(1);
    // Waits a moment for programs that have the list open, such as SPARK3D beside Spark Vault or a virus scanner.
    if (const std::string problem = package::WriteSafely(root_ / kIndexFile, text); !problem.empty()) {
        throw VaultError("The list of files in " + Utf8(root_) + " cannot be written. " + problem);
    }
    read_ = StampOf(root_ / kIndexFile);
}

std::optional<Workspace::Tracked> Workspace::Find(const fs::path& file) {
    std::error_code failed;
    const fs::path whole = fs::weakly_canonical(file, failed);
    if (failed) {
        return std::nullopt;
    }
    for (fs::path folder = whole.parent_path(); !folder.empty(); folder = folder.parent_path()) {
        QFile index(Name(folder / kIndexFile));
        if (index.open(QIODevice::ReadOnly)) {
            const QByteArray text = index.readAll();
            const json saved = json::parse(text.constBegin(), text.constEnd(), nullptr, false);
            const std::string path = KeyOf(Utf8(whole.lexically_relative(folder)));
            if (saved.is_object() && saved.contains("files") && saved["files"].is_object()) {
                for (const auto& [id, entry] : saved["files"].items()) {
                    if (KeyOf(TextIn(entry, "path")) == path) {
                        return Tracked{folder, TextIn(saved, "name"), TextIn(entry, "path"), std::atoll(id.c_str()), entry.value("checkedOut", false)};
                    }
                }
            }
            return std::nullopt;
        }
        if (folder == folder.parent_path()) {
            break;
        }
    }
    return std::nullopt;
}

fs::path Workspace::PathOf(const std::string& vaultPath) const {
    fs::path path = root_;
    for (const auto& part : PathParts(vaultPath)) { // Also checks what the server sent
        path /= FromUtf8(part);
    }
    if (const std::string key = KeyOf(vaultPath); key == kIndexFile || key == kLockFile) {
        throw VaultError("The name " + key + " is used by SPARK3D itself.");
    }
    return path;
}

fs::path Workspace::CopyTo(const FetchItem& item, const fs::path& folder) {
    Refresh();
    const fs::path here = PathOf(item.path); // Checks what the server sent
    const fs::path target = folder / here.lexically_relative(root_);
    MakeFolder(target.parent_path());
    const auto entry = entries_.find(item.file);
    std::error_code failed;
    if (ContentOf(here, entry == entries_.end() ? nullptr : &entry->second) != item.content || !fs::copy_file(here, target, failed)) {
        client_.Download(item.content, target);
    } else {
        SetWritable(target, true); // Windows does not delete a read-only file.
    }
    return target;
}

std::string Workspace::ContentOf(const fs::path& file, Entry* entry) {
    const QFileInfo info(Name(file));
    if (!info.exists()) {
        return {};
    }
    const auto known = [entry](const std::string& content) { return entry && content == entry->marked ? entry->content : content; };
    const std::int64_t time = info.lastModified().toMSecsSinceEpoch();
    if (entry && entry->seenTime == time && entry->seenSize == info.size() && !entry->seenContent.empty()) {
        return known(entry->seenContent);
    }
    const std::string content = HashOf(file);
    // A file that was changed a moment ago could change again within the same tick of the clock.
    if (entry && QDateTime::currentMSecsSinceEpoch() - time > 2500) {
        entry->seenTime = time;
        entry->seenSize = info.size();
        entry->seenContent = content;
    }
    return known(content);
}

bool Workspace::IsMine(const FileInfo& file) const {
    return !file.checkedOutBy.empty() && file.checkedOutBy == client_.Me().name && file.checkedOutOn == computer_;
}

void Workspace::LearnCheckOut(const FileInfo& file) {
    const auto differs = [&]() {
        const auto entry = entries_.find(file.id);
        return entry != entries_.end() && entry->second.checkedOut != IsMine(file);
    };
    if (!differs()) {
        return;
    }
    const Hold hold(*this, Hold::IfFree{}); // Another program may be checking out this very file.
    if (hold && differs()) {
        auto& entry = entries_.at(file.id);
        entry.checkedOut = IsMine(file);
        SetWritable(PathOf(entry.path), entry.checkedOut);
        Save();
    }
}

LocalState Workspace::StateOf(const FileInfo& file) {
    Refresh();
    LearnCheckOut(file);
    const auto found = entries_.find(file.id);
    if (found == entries_.end()) {
        return LocalState::Missing;
    }
    const fs::path path = PathOf(found->second.path);
    const std::string content = ContentOf(path, &found->second);
    if (content.empty()) {
        return LocalState::Missing;
    }
    if (content != found->second.content) {
        return IsMine(file) ? LocalState::Changed : LocalState::Unlocked;
    }
    if (content == file.content) {
        return LocalState::Current;
    }
    return LocalState::Outdated;
}

void Workspace::Report(const std::string& file, int number, int count) const {
    if (progress_) {
        progress_(file, number, count);
    }
}

void Workspace::Track(Id file, const std::string& path, int version, const std::string& content, bool checkedOut) {
    std::erase_if(entries_, [&](const auto& other) { return other.first != file && KeyOf(other.second.path) == KeyOf(path); });
    auto& entry = entries_[file];
    entry = {path, version, content, checkedOut, 0, -1, {}, entry.content == content ? entry.marked : std::string()};
    SetWritable(PathOf(path), checkedOut);
}

void Workspace::Fetch(const FetchItem& item, bool replace, Fetched& result) {
    const fs::path target = PathOf(item.path);
    auto known = entries_.find(item.file);
    const bool checkedOut = known != entries_.end() && known->second.checkedOut;
    if (known != entries_.end() && known->second.path != item.path) {
        // It has another name or folder in the vault now.
        const fs::path old = PathOf(known->second.path);
        const std::string content = ContentOf(old, &known->second);
        if (content == known->second.content) {
            MakeFolder(target.parent_path());
            Replace(old, target);
            known->second.path = item.path;
            result.moved.emplace_back(old, target);
        } else {
            entries_.erase(known); // Changed files stay where they are, as files of the user.
            known = entries_.end();
        }
    }
    Entry* entry = known == entries_.end() ? nullptr : &known->second;
    const std::string here = ContentOf(target, entry);
    if (here == item.content) {
        Track(item.file, item.path, item.version, item.content, checkedOut);
        return;
    }
    if (!here.empty()) {
        bool untouched = entry && here == entry->content;
        if (!entry) { // Perhaps a copy of a file that had this place before
            untouched = std::ranges::any_of(entries_, [&](const auto& other) { return KeyOf(other.second.path) == KeyOf(item.path) && other.second.content == here; });
        }
        if (checkedOut || (!untouched && !replace)) {
            result.kept.push_back(item.path);
            return;
        }
    }
    MakeFolder(target.parent_path());
    fs::path partial = target;
    partial += ".part";
    client_.Download(item.content, partial);
    Replace(partial, target);
    Track(item.file, item.path, item.version, item.content, checkedOut);
    result.changed.push_back(target);
}

Workspace::Fetched Workspace::Get(const std::vector<Id>& files, int version, bool replace) {
    const Hold hold(*this);
    return Take(files, version, replace, {});
}

Workspace::Fetched Workspace::Take(const std::vector<Id>& files, int version, bool replace, const std::set<Id>& reserved) {
    Fetched result;
    const auto list = client_.FetchList(files, version);
    std::vector<Id> all;
    for (const auto& item : list) {
        all.push_back(item.file);
    }
    for (const auto& file : client_.Files(all)) {
        if (!reserved.contains(file.id)) {
            static_cast<void>(StateOf(file)); // Learns who has it checked out now
        }
    }
    for (const auto& item : list) {
        const auto entry = entries_.find(item.file);
        if (entry == entries_.end() || entry->second.checkedOut || !protected_.contains(PathOf(entry->second.path))) {
            continue;
        }
        const std::string here = ContentOf(PathOf(entry->second.path), &entry->second);
        if (here != item.content && (replace || here == entry->second.content)) {
            throw VaultError(item.path + " is open with changes that are not saved, and the vault has another version of it. "
                             "Save your changes under another name first.");
        }
    }
    int number = 0;
    try {
        for (const auto& item : list) {
            Report(item.path, ++number, static_cast<int>(list.size()));
            Fetch(item, replace, result);
        }
    } catch (const VaultError&) {
        Save(); // What has arrived is there.
        throw;
    }
    Save();
    return result;
}

Workspace::Fetched Workspace::RollBack(Id file, int version, const std::string& comment) {
    const Hold hold(*this);
    client_.RollBack(file, version, comment);
    return Get({file});
}

Workspace::Fetched Workspace::CheckOut(const std::vector<Id>& files) {
    const Hold hold(*this);
    std::set<Id> changed; // Before the check-out, which the user now wants to go on with
    for (const auto& file : client_.Files(files)) {
        if (StateOf(file) == LocalState::Unlocked) {
            if (entries_[file.id].version != file.version) {
                throw VaultError(file.path + " was changed here without a check-out, and the vault has a newer version. "
                                 "Save your changes under another name, and get the latest version first.");
            }
            changed.insert(file.id);
        }
    }
    std::set<Id> reserved; // Not yet marked as checked out here, so that a newer version still replaces the copy
    for (const Id file : files) {
        if (const auto entry = entries_.find(file); entry == entries_.end() || !entry->second.checkedOut) {
            reserved.insert(file);
        }
    }
    client_.CheckOut(files, computer_);
    Fetched result;
    try {
        result = Take(files, 0, false, reserved);
    } catch (const VaultError&) {
        client_.Resume(); // Also after a cancelled download, nothing stays reserved.
        client_.UndoCheckOut({reserved.begin(), reserved.end()});
        throw;
    }
    for (const Id file : files) {
        auto& entry = entries_.at(file);
        entry.checkedOut = true;
        SetWritable(PathOf(entry.path), true);
        if (changed.contains(file)) {
            std::erase(result.kept, entry.path);
        } else {
            NoteReleased(file, entry);
        }
    }
    Save();
    return result;
}

void Workspace::NoteReleased(Id file, Entry& entry) {
    const fs::path path = PathOf(entry.path);
    if (package::OwnFileAt(path) == package::OwnFile::None) {
        return;
    }
    const auto versions = client_.Details(file).versions;
    const auto version = std::ranges::find(versions, entry.version, &VersionInfo::number);
    if (version == versions.end() || !version->released || ContentOf(path, &entry) != entry.content) {
        return;
    }
    // When it cannot be noted, as in a file from before there were packages, the parts keep the revisions that they have.
    if (package::Release(path, version->revision).empty()) {
        entry.marked = HashOf(path);
        entry.seenContent.clear();
    }
}

Workspace::Fetched Workspace::UndoCheckOut(const std::vector<Id>& files) {
    const Hold hold(*this);
    client_.UndoCheckOut(files);
    std::vector<Id> here;
    for (const Id file : files) {
        if (const auto entry = entries_.find(file); entry != entries_.end() && entry->second.checkedOut) {
            entry->second.checkedOut = false;
            SetWritable(PathOf(entry->second.path), false);
            here.push_back(file);
        }
    }
    Save();
    Fetched result;
    if (here.empty()) {
        return result;
    }
    // Only these files, not newer versions of their parts.
    for (const auto& item : client_.FetchList(here)) {
        if (std::ranges::count(here, item.file) != 0) {
            Fetch(item, true, result);
        }
    }
    Save();
    return result;
}

std::vector<FileInfo> Workspace::CheckedOutParts(const std::vector<Id>& files) {
    Refresh();
    std::vector<FileInfo> parts;
    std::set<Id> seen(files.begin(), files.end());
    std::vector<std::string> open;
    for (const Id file : files) {
        if (const auto entry = entries_.find(file); entry != entries_.end()) {
            open.push_back(entry->second.path);
        }
    }
    while (!open.empty()) {
        std::vector<std::string> paths;
        for (const auto& model : open) {
            const fs::path file = PathOf(model);
            std::error_code failed;
            if (!fs::exists(file, failed)) {
                continue;
            }
            for (const auto& use : ReadFacts(file).uses) {
                if (const auto path = PathFrom(model, use)) {
                    paths.push_back(*path);
                }
            }
        }
        open.clear();
        for (auto& part : client_.FilesAt(paths)) {
            if (seen.insert(part.id).second) {
                open.push_back(part.path);
                if (IsMine(part)) {
                    parts.push_back(std::move(part));
                }
            }
        }
    }
    return parts;
}

CommitItem Workspace::ItemFor(const fs::path& file, const std::string& path) {
    CommitItem item;
    item.path = path;
    auto facts = ReadFacts(file);
    for (const auto& use : facts.uses) {
        const auto part = PathFrom(path, use);
        if (!part) {
            throw VaultError(path + " uses " + use + ", which is outside the folder of the vault. Add that part to the vault, and place it from there.");
        }
        item.uses.push_back(*part);
        item.counts[*part] += facts.counts[use];
    }
    item.isCounted = true;
    item.standardParts = std::move(facts.standardParts);
    item.properties = std::move(facts.properties);
    item.content = HashOf(file);
    return item;
}

void Workspace::Send(const std::vector<std::pair<fs::path, std::string>>& contents) {
    std::map<std::string, fs::path> files; // Equal files are sent once.
    std::vector<std::string> hashes;
    for (const auto& [file, hash] : contents) {
        if (files.emplace(hash, file).second) {
            hashes.push_back(hash);
        }
    }
    const auto missing = client_.Missing(hashes);
    int number = 0;
    for (const auto& hash : missing) {
        const auto file = files.find(hash);
        if (file != files.end()) {
            Report(Utf8(file->second.filename()), ++number, static_cast<int>(missing.size()));
            client_.Upload(file->second, hash);
        }
    }
}

std::vector<std::string> Workspace::CheckIn(const std::vector<Id>& files, const std::string& comment, bool keepCheckedOut,
                                            std::vector<std::string>* unchanged) {
    const Hold hold(*this);
    Commit commit;
    commit.comment = comment;
    commit.keepCheckedOut = keepCheckedOut;
    commit.computer = computer_;
    std::vector<std::pair<fs::path, std::string>> contents;
    std::vector<int> versions;
    std::vector<std::string> added;
    std::set<std::string> listed;
    const auto take = [&](CommitItem item, const fs::path& path) {
        listed.insert(KeyOf(item.path));
        contents.emplace_back(path, item.content);
        commit.items.push_back(std::move(item));
    };
    for (const auto& file : client_.Files(files)) {
        const auto entry = entries_.find(file.id);
        if (!IsMine(file) || entry == entries_.end()) {
            throw VaultError(file.path + (IsMine(file) || file.checkedOutBy != client_.Me().name
                                              ? " is not checked out on this computer."
                                              : " is checked out on the computer " + file.checkedOutOn + ". Check it in there."));
        }
        const fs::path path = PathOf(entry->second.path);
        std::error_code failed;
        if (!fs::exists(path, failed)) {
            throw VaultError(Utf8(path) + " is missing. Undo the check-out to get it back.");
        }
        CommitItem item = ItemFor(path, file.path);
        item.file = file.id;
        item.baseVersion = entry->second.version;
        if (item.content == entry->second.marked) {
            item.content = entry->second.content;
        }
        const bool changed = item.content != file.content;
        versions.push_back(file.version + (changed ? 1 : 0));
        if (!changed && unchanged) {
            unchanged->push_back(file.path);
        }
        take(std::move(item), path);
    }
    // Parts that were made next to the assembly go into the vault with it. The list grows on the way.
    for (std::size_t i = 0; i < commit.items.size(); ++i) {
        const auto uses = commit.items[i].uses;
        std::set<std::string> known;
        for (const auto& file : client_.FilesAt(uses)) {
            known.insert(KeyOf(file.path));
        }
        for (const auto& use : uses) {
            const fs::path path = PathOf(use);
            std::error_code failed;
            if (known.contains(KeyOf(use)) || listed.contains(KeyOf(use))) {
                continue;
            }
            if (!fs::exists(path, failed)) {
                throw VaultError(commit.items[i].path + " uses " + use + ", which is neither in the vault nor on this computer.");
            }
            added.push_back(use);
            versions.push_back(1);
            take(ItemFor(path, use), path);
        }
    }
    Send(contents);
    const auto ids = client_.CommitFiles(commit);
    for (std::size_t i = 0; i < ids.size() && i < commit.items.size(); ++i) {
        Track(ids[i], commit.items[i].path, versions[i], commit.items[i].content, keepCheckedOut);
    }
    Save();
    return added;
}

std::vector<Workspace::NewFile> Workspace::PlanAdd(const std::vector<fs::path>& files, const std::string& folder) {
    std::vector<NewFile> plan;
    std::set<std::string> listed; // Paths in the vault
    const std::string base = folder.empty() ? std::string() : folder + "/";
    std::error_code failed;
    const fs::path root = fs::weakly_canonical(root_, failed);
    for (const auto& chosen : files) {
        const fs::path file = fs::weakly_canonical(chosen, failed);
        if (!fs::is_regular_file(file, failed)) {
            throw VaultError(Utf8(chosen) + " is not there.");
        }
        // The file and all it uses, first where they are now.
        std::vector<fs::path> all{file};
        for (std::size_t i = 0; i < all.size(); ++i) {
            for (const auto& use : ReadFacts(all[i]).uses) {
                // Asking for the file would already sign in there.
                if (const auto server = package::ServerOf(use); !server.empty() && server != package::ServerOf(Utf8(all[i]))) {
                    throw VaultError(Utf8(all[i].filename()) + " uses a file on another computer (" + server + "). Put both below one folder first.");
                }
                const fs::path part = fs::weakly_canonical(all[i].parent_path() / FromUtf8(use), failed);
                if (failed || !fs::is_regular_file(part, failed)) {
                    throw VaultError(Utf8(all[i].filename()) + " uses " + Utf8(part) + ", which is not there.");
                }
                if (std::ranges::find(all, part) == all.end()) {
                    all.push_back(part);
                }
            }
        }
        const bool atHome = IsInside(file, root); // Made in the folder of the vault, so its place is known
        fs::path top = atHome ? root : file.parent_path();
        for (const auto& part : all) {
            while (!IsInside(part, top)) {
                if (atHome || !top.has_relative_path()) {
                    throw VaultError(Utf8(file.filename()) + " uses " + Utf8(part) + ", which is too far away. Put both below one folder first.");
                }
                top = top.parent_path();
            }
        }
        for (const auto& part : all) {
            NewFile item{part, (atHome ? std::string() : base) + Utf8(part.lexically_relative(top)), false};
            static_cast<void>(PathOf(item.path)); // Checks the names
            if (listed.insert(KeyOf(item.path)).second) {
                plan.push_back(std::move(item));
            } else if (std::ranges::none_of(plan, [&](const NewFile& other) { return other.source == part; })) {
                throw VaultError("Two of these files would become " + item.path + ". Add them one after the other, into different folders.");
            }
        }
    }
    std::vector<std::string> paths;
    for (const auto& item : plan) {
        paths.push_back(item.path);
    }
    std::map<std::string, std::string> there;
    for (const auto& file : client_.FilesAt(paths)) {
        there[KeyOf(file.path)] = file.content;
    }
    for (auto& item : plan) {
        const auto found = there.find(KeyOf(item.path));
        if (found != there.end()) {
            const bool sameFile = IsInside(item.source, root);
            if (!sameFile && found->second != HashOf(item.source)) {
                throw VaultError(item.path + " is in the vault already, with other contents. Rename your file or choose another folder.");
            }
            item.known = true;
        }
    }
    if (std::ranges::all_of(plan, &NewFile::known)) {
        throw VaultError(plan.empty() ? "Choose the files to add." : plan.front().path + " is in the vault already.");
    }
    return plan;
}

void Workspace::Add(const std::vector<NewFile>& plan, const std::string& comment, bool keepCheckedOut) {
    const Hold hold(*this);
    Commit commit;
    commit.comment = comment;
    commit.keepCheckedOut = keepCheckedOut;
    commit.computer = computer_;
    std::vector<std::pair<fs::path, std::string>> contents;
    std::vector<fs::path> copies;
    std::error_code failed;
    try {
        for (const auto& file : plan) {
            if (file.known) {
                continue;
            }
            const fs::path target = PathOf(file.path);
            CommitItem item = ItemFor(file.source, file.path);
            if (!fs::equivalent(file.source, target, failed)) {
                if (fs::exists(target, failed)) {
                    if (HashOf(target) != item.content) {
                        throw VaultError(Utf8(target) + " is there already, with other contents. Rename or remove it first.");
                    }
                } else {
                    MakeFolder(target.parent_path());
                    fs::copy_file(file.source, target, failed);
                    if (failed) {
                        throw VaultError(Utf8(file.source) + " could not be copied. " + failed.message());
                    }
                    copies.push_back(target);
                    SetWritable(target, true); // The copy of a read-only file is one, too.
                }
            }
            contents.emplace_back(target, item.content);
            commit.items.push_back(std::move(item));
        }
        Send(contents);
        const auto ids = client_.CommitFiles(commit);
        for (std::size_t i = 0; i < ids.size() && i < commit.items.size(); ++i) {
            Track(ids[i], commit.items[i].path, 1, commit.items[i].content, keepCheckedOut);
        }
    } catch (const VaultError&) {
        for (const auto& copy : copies) {
            Remove(copy);
        }
        throw;
    }
    Save();
}

} // namespace spark3d::services::pdm
