#include "spark3d/services/pdm/vault.hpp"

#include "database.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QString>
#include <QUuid>

#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

namespace {

constexpr int kSchema = 1;
constexpr int kPasswordRounds = 210000; // For PBKDF2 with SHA-512, as OWASP recommends
constexpr const char* kDatabaseFile = "vault.db";

constexpr const char* kTables = R"(
CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE users (
    id INTEGER PRIMARY KEY, name TEXT NOT NULL, key TEXT NOT NULL UNIQUE, role INTEGER NOT NULL,
    salt TEXT NOT NULL, password TEXT NOT NULL, rounds INTEGER NOT NULL, active INTEGER NOT NULL DEFAULT 1);
CREATE TABLE folders (
    id INTEGER PRIMARY KEY AUTOINCREMENT, parent INTEGER NOT NULL, name TEXT NOT NULL, key TEXT NOT NULL,
    UNIQUE (parent, key));
CREATE TABLE files (
    id INTEGER PRIMARY KEY AUTOINCREMENT, folder INTEGER NOT NULL, name TEXT NOT NULL, key TEXT NOT NULL,
    version INTEGER NOT NULL DEFAULT 0, state INTEGER NOT NULL DEFAULT 0, revision TEXT NOT NULL DEFAULT 'A',
    locked_by TEXT NOT NULL DEFAULT '', locked_on TEXT NOT NULL DEFAULT '', locked_at INTEGER NOT NULL DEFAULT 0,
    deleted INTEGER NOT NULL DEFAULT 0);
CREATE UNIQUE INDEX file_names ON files (folder, key) WHERE deleted = 0;
CREATE TABLE versions (
    id INTEGER PRIMARY KEY AUTOINCREMENT, file INTEGER NOT NULL REFERENCES files (id), number INTEGER NOT NULL,
    content TEXT NOT NULL, size INTEGER NOT NULL, author TEXT NOT NULL, time INTEGER NOT NULL,
    comment TEXT NOT NULL, revision TEXT NOT NULL, released INTEGER NOT NULL DEFAULT 0,
    UNIQUE (file, number));
CREATE INDEX version_contents ON versions (content);
CREATE TABLE properties (
    version INTEGER NOT NULL REFERENCES versions (id), name TEXT NOT NULL, value TEXT NOT NULL,
    PRIMARY KEY (version, name)) WITHOUT ROWID;
CREATE TABLE links (
    version INTEGER NOT NULL REFERENCES versions (id), target INTEGER NOT NULL REFERENCES files (id),
    target_version INTEGER NOT NULL, PRIMARY KEY (version, target)) WITHOUT ROWID;
CREATE INDEX link_targets ON links (target);
CREATE TABLE events (
    id INTEGER PRIMARY KEY AUTOINCREMENT, file INTEGER NOT NULL, time INTEGER NOT NULL, user TEXT NOT NULL,
    action TEXT NOT NULL, detail TEXT NOT NULL);
CREATE INDEX event_files ON events (file);
)";

// Added later, so an older vault gets them when it opens. An older server leaves them alone.
constexpr const char* kLaterTables = R"(
CREATE TABLE IF NOT EXISTS shared_views (
    id INTEGER PRIMARY KEY AUTOINCREMENT, token TEXT NOT NULL UNIQUE, name TEXT NOT NULL, author TEXT NOT NULL,
    time INTEGER NOT NULL, expires INTEGER NOT NULL, content TEXT NOT NULL, size INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS view_comments (
    id INTEGER PRIMARY KEY AUTOINCREMENT, view INTEGER NOT NULL REFERENCES shared_views (id), name TEXT NOT NULL,
    text TEXT NOT NULL, time INTEGER NOT NULL, mark TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS comment_views ON view_comments (view);
CREATE TABLE IF NOT EXISTS unwanted_contents (content TEXT PRIMARY KEY) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS remote_contents (content TEXT PRIMARY KEY, id TEXT NOT NULL, size INTEGER NOT NULL) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS shapes (content TEXT PRIMARY KEY, shape TEXT NOT NULL) WITHOUT ROWID;
)";
constexpr std::int64_t kMostViewSize = 256LL * 1024 * 1024; // More than a web browser shows well
constexpr int kMostComments = 1000;                         // Of one view
constexpr std::size_t kMostCommentSize = 4 * 1024 * 1024;   // Of all of them, because each visitor gets them again and again

/// Names that differ only in case are the same file on Windows, so they are the same here.
std::string KeyOf(const std::string& name) {
    return QString::fromStdString(name).normalized(QString::NormalizationForm_C).toCaseFolded().toStdString();
}

std::int64_t Now() {
    return QDateTime::currentSecsSinceEpoch();
}

std::string HashPassword(const std::string& password, const std::string& salt, int rounds) {
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha512, QByteArray::fromStdString(password),
                                              QByteArray::fromStdString(salt), rounds, 64)
        .toHex()
        .toStdString();
}

/// 256 random bits.
std::string NewSecret() {
    std::array<quint32, 8> random{};
    QRandomGenerator::system()->fillRange(random.data(), static_cast<qsizetype>(random.size()));
    return QByteArray(reinterpret_cast<const char*>(random.data()), static_cast<qsizetype>(sizeof(random))).toHex().toStdString();
}

/// Takes the same time wherever the texts differ.
bool SameSecret(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) {
        return false;
    }
    unsigned difference = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        difference |= static_cast<unsigned>(static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]));
    }
    return difference == 0;
}

void CheckPassword(const std::string& password) {
    if (QString::fromStdString(password).size() < 8) {
        throw VaultError("The password needs at least 8 characters.");
    }
    if (password.size() > 1000) {
        throw VaultError("The password is too long.");
    }
}

std::string CleanUserName(const std::string& name) {
    const std::string clean = QString::fromStdString(name).simplified().toStdString();
    if (clean.empty() || clean.size() > 100) {
        throw VaultError(clean.empty() ? "Enter a user name." : "The user name is too long.");
    }
    return clean;
}

void Need(const Vault::User& user, Role role) {
    if (user.role < role) {
        throw VaultError("This needs the role " + NameOf(role) + ", and you have the role " + NameOf(user.role) + ".");
    }
}

void CheckComment(const std::string& comment) {
    if (comment.size() > 10000) {
        throw VaultError("The comment is too long.");
    }
}

std::string Utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

constexpr const char* kFileColumns =
    "SELECT f.id, f.folder, f.name, f.version, f.state, f.revision, f.locked_by, f.locked_on, f.locked_at, f.deleted, "
    "v.content, v.size, v.author, v.time, v.comment, v.id FROM files f JOIN versions v ON v.file = f.id AND v.number = f.version ";

} // namespace

struct Vault::Impl {
    explicit Impl(const std::string& file) : db(file) {}
    mutable Database db;
    std::int64_t time = 0; // Of a change that is repeated here

    [[nodiscard]] std::int64_t Clock() const { return time != 0 ? time : Now(); }

    std::string Meta(const std::string& key) const {
        auto row = db.Query("SELECT value FROM meta WHERE key = ?", key);
        return row.Next() ? row.Text(0) : std::string();
    }

    void Log(Id file, const User& by, const std::string& action, const std::string& detail = {}) {
        db.Run("INSERT INTO events (file, time, user, action, detail) VALUES (?, ?, ?, ?, ?)", file, Clock(), by.name, action, detail);
    }

    /// With a "/" at the end, or nothing for the top.
    std::string FolderPath(Id folder) const {
        std::string path;
        while (folder != 0) {
            auto row = db.Query("SELECT parent, name FROM folders WHERE id = ?", folder);
            if (!row.Next()) {
                throw VaultError("The folder is no longer in the vault.");
            }
            path = row.Text(1) + "/" + path;
            folder = row.Number(0);
        }
        return path;
    }

    void NeedFolder(Id folder) const { static_cast<void>(FolderPath(folder)); }

    std::vector<FileInfo> Read(Statement rows) const {
        std::vector<FileInfo> files;
        std::map<Id, std::string> folders;
        while (rows.Next()) {
            FileInfo f;
            f.id = rows.Number(0);
            f.folder = rows.Number(1);
            f.name = rows.Text(2);
            f.version = rows.Int(3);
            f.state = static_cast<State>(rows.Int(4));
            f.revision = rows.Text(5);
            f.checkedOutBy = rows.Text(6);
            f.checkedOutOn = rows.Text(7);
            f.checkedOutAt = rows.Number(8);
            f.deleted = rows.Int(9) != 0;
            f.content = rows.Text(10);
            f.size = rows.Number(11);
            f.changedBy = rows.Text(12);
            f.changedAt = rows.Number(13);
            f.comment = rows.Text(14);
            auto properties = db.Query("SELECT name, value FROM properties WHERE version = ?", rows.Number(15));
            while (properties.Next()) {
                f.properties[properties.Text(0)] = properties.Text(1);
            }
            f.usesModels = db.Query("SELECT 1 FROM links l JOIN files t ON t.id = l.target WHERE l.version = ? AND (t.key LIKE '%.spark3d' OR t.key LIKE '%.spark' OR t.key LIKE '%.sparks') LIMIT 1", rows.Number(15)).Next();
            auto known = folders.find(f.folder);
            if (known == folders.end()) {
                known = folders.emplace(f.folder, FolderPath(f.folder)).first;
            }
            f.path = known->second + f.name;
            files.push_back(std::move(f));
        }
        return files;
    }

    FileInfo File(Id file) const {
        auto found = Read(db.Query(std::string(kFileColumns) + "WHERE f.id = ?", file));
        if (found.empty()) {
            throw VaultError("The file is no longer in the vault.");
        }
        return found.front();
    }

    /// Refuses deleted ones.
    FileInfo LiveFile(Id file) const {
        auto found = File(file);
        if (found.deleted) {
            throw VaultError(found.path + " has been deleted from the vault.");
        }
        return found;
    }

    std::optional<Id> FindFolder(Id parent, const std::string& name) const {
        auto row = db.Query("SELECT id FROM folders WHERE parent = ? AND key = ?", parent, KeyOf(name));
        return row.Next() ? std::optional(row.Number(0)) : std::nullopt;
    }

    std::optional<Id> FindFile(Id folder, const std::string& name) const {
        auto row = db.Query("SELECT id FROM files WHERE folder = ? AND key = ? AND deleted = 0", folder, KeyOf(name));
        return row.Next() ? std::optional(row.Number(0)) : std::nullopt;
    }

    std::optional<Id> FindPath(const std::string& path) const {
        auto parts = PathParts(path);
        const std::string name = parts.back();
        parts.pop_back();
        Id folder = 0;
        for (const auto& part : parts) {
            const auto next = FindFolder(folder, part);
            if (!next) {
                return std::nullopt;
            }
            folder = *next;
        }
        return FindFile(folder, name);
    }

    /// Files and folders share their names, as on a disk.
    void NeedFreeName(Id folder, const std::string& name) const {
        if (const auto problem = NameProblem(name)) {
            throw VaultError(*problem);
        }
        if (FindFolder(folder, name) || FindFile(folder, name)) {
            throw VaultError(FolderPath(folder) + name + " is in the vault already.");
        }
    }

    Id MakeFolder(const User& by, Id parent, const std::string& name) {
        NeedFreeName(parent, name);
        db.Run("INSERT INTO folders (parent, name, key) VALUES (?, ?, ?)", parent, name, KeyOf(name));
        const Id folder = db.LastId();
        if (std::ranges::count(FolderPath(folder), '/') > 29) {
            throw VaultError("There are too many folders inside each other.");
        }
        Log(0, by, "Added folder", FolderPath(folder));
        return folder;
    }

    Id VersionRow(Id file, int number) const {
        auto row = db.Query("SELECT id FROM versions WHERE file = ? AND number = ?", file, static_cast<Id>(number));
        if (!row.Next()) {
            throw VaultError("The vault does not have version " + std::to_string(number) + " of this file.");
        }
        return row.Number(0);
    }

    Id AddVersion(const User& by, Id file, const std::string& content, std::int64_t size, const std::string& comment) {
        db.Run("UPDATE files SET version = version + 1 WHERE id = ?", file);
        db.Run("INSERT INTO versions (file, number, content, size, author, time, comment, revision) "
               "SELECT id, version, ?, ?, ?, ?, ?, revision FROM files WHERE id = ?",
               content, size, by.name, Clock(), comment, file);
        return db.LastId();
    }

    /// The first file that uses this one now or did so in an old version, and is not in `except`.
    std::optional<std::string> UserOf(Id file, bool latestOnly, const std::set<Id>& except = {}) const {
        auto rows = db.Query(std::string("SELECT DISTINCT f.id FROM links l JOIN versions v ON v.id = l.version JOIN files f ON f.id = v.file "
                                         "WHERE l.target = ? AND f.deleted = 0 ") +
                                 (latestOnly ? "AND v.number = f.version" : ""),
                             file);
        while (rows.Next()) {
            if (!except.contains(rows.Number(0))) {
                return File(rows.Number(0)).path;
            }
        }
        return std::nullopt;
    }

    std::vector<Link> Links(Statement rows) const {
        std::vector<Link> links;
        while (rows.Next()) {
            const FileInfo f = File(rows.Number(0));
            links.push_back({f.id, f.path, rows.Int(1), f.version, f.state, f.revision});
        }
        std::ranges::sort(links, {}, &Link::path);
        return links;
    }

    void NotCheckedOut(const FileInfo& f) const {
        if (!f.checkedOutBy.empty()) {
            throw VaultError(f.path + " is checked out by " + f.checkedOutBy + ".");
        }
    }

    int Administrators() const {
        auto row = db.Query("SELECT COUNT(*) FROM users WHERE active = 1 AND role = ?", static_cast<Id>(Role::Administrator));
        row.Next();
        return row.Int(0);
    }

    void StorePassword(const std::string& name, const std::string& password) {
        const std::string salt = NewSecret();
        db.Run("UPDATE users SET salt = ?, password = ?, rounds = ? WHERE key = ?", salt, HashPassword(password, salt, kPasswordRounds),
               static_cast<Id>(kPasswordRounds), KeyOf(name));
    }

    void InsertUser(const UserInfo& user, const std::string& password) {
        CheckPassword(password);
        const std::string name = CleanUserName(user.name);
        if (db.Query("SELECT id FROM users WHERE key = ?", KeyOf(name)).Next()) {
            throw VaultError("There is a user with the name " + name + " already.");
        }
        db.Run("INSERT INTO users (name, key, role, salt, password, rounds, active) VALUES (?, ?, ?, '', '', 1, ?)", name, KeyOf(name),
               static_cast<Id>(user.role), static_cast<Id>(user.active ? 1 : 0));
        StorePassword(name, password);
    }
};

bool Vault::IsVault(const fs::path& folder) {
    std::error_code failed;
    return fs::is_regular_file(folder / kDatabaseFile, failed);
}

void Vault::Create(const fs::path& folder, const std::string& name, const std::string& administrator, const std::string& password) {
    const std::string clean = QString::fromStdString(name).simplified().toStdString();
    if (const auto problem = NameProblem(clean)) { // Each computer names a folder after the vault.
        throw VaultError(*problem);
    }
    static_cast<void>(CleanUserName(administrator));
    CheckPassword(password);
    std::error_code failed;
    fs::create_directories(folder, failed);
    if (failed || !fs::is_directory(folder, failed)) {
        throw VaultError("The folder of the vault could not be made: " + Utf8(folder));
    }
    if (!fs::is_empty(folder, failed) || failed) {
        throw VaultError("The folder of a new vault must be empty: " + Utf8(folder));
    }
    // Nobody else on this computer may read the models past the server.
    fs::permissions(folder, fs::perms::owner_all, failed);
    try {
        Impl made(Utf8(folder / kDatabaseFile));
        Transaction all(made.db);
        made.db.Script(kTables);
        made.db.Script("PRAGMA user_version = " + std::to_string(kSchema));
        made.db.Run("INSERT INTO meta VALUES ('name', ?), ('id', ?)", clean, QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString());
        made.InsertUser({administrator, Role::Administrator, true}, password);
        all.Commit();
    } catch (...) {
        for (const char* end : {"", "-wal", "-shm"}) {
            fs::remove(folder / (std::string(kDatabaseFile) + end), failed);
        }
        throw;
    }
}

Vault::Vault(const fs::path& folder) : folder_(folder) {
    if (!IsVault(folder)) {
        throw VaultError("There is no vault in " + Utf8(folder) + ".");
    }
    impl_ = std::make_unique<Impl>(Utf8(folder / kDatabaseFile));
    auto row = impl_->db.Query("PRAGMA user_version");
    row.Next();
    if (row.Int(0) != kSchema) {
        throw VaultError(row.Int(0) > kSchema ? "A newer version of the PDM server made this vault. Update SPARK3D on the server."
                                              : "This is not a vault of SPARK3D.");
    }
    impl_->db.Script(kLaterTables);
    std::error_code failed;
    fs::create_directories(IncomingFolder(), failed);
    RemoveUnwanted();
}

Vault::~Vault() = default;

std::string Vault::Name() const {
    return impl_->Meta("name");
}

std::string Vault::UniqueId() const {
    return impl_->Meta("id");
}

// --- Users --------------------------------------------------------------------------------------

std::optional<Vault::User> Vault::SignIn(const std::string& name, const std::string& password) const {
    auto row = impl_->db.Query("SELECT name, role, salt, password, rounds, active FROM users WHERE key = ?", KeyOf(name));
    const bool known = row.Next();
    // An unknown name takes as long as a wrong password, so nobody can find out which names exist.
    const std::string hash = HashPassword(password.substr(0, 1000), known ? row.Text(2) : "none", known ? row.Int(4) : kPasswordRounds);
    if (!known || !SameSecret(hash, row.Text(3)) || row.Int(5) == 0) {
        return std::nullopt;
    }
    return User{row.Text(0), static_cast<Role>(row.Int(1))};
}

std::optional<Vault::User> Vault::FindUser(const std::string& name) const {
    auto row = impl_->db.Query("SELECT name, role FROM users WHERE key = ? AND active = 1", KeyOf(name));
    return row.Next() ? std::optional(User{row.Text(0), static_cast<Role>(row.Int(1))}) : std::nullopt;
}

std::vector<UserInfo> Vault::Users() const {
    std::vector<UserInfo> users;
    auto rows = impl_->db.Query("SELECT name, role, active FROM users ORDER BY key");
    while (rows.Next()) {
        users.push_back({rows.Text(0), static_cast<Role>(rows.Int(1)), rows.Int(2) != 0});
    }
    return users;
}

void Vault::AddUser(const User& by, const UserInfo& user, const std::string& password) {
    Need(by, Role::Administrator);
    Transaction all(impl_->db);
    impl_->InsertUser(user, password);
    impl_->Log(0, by, "Added user", user.name + ", " + NameOf(user.role));
    all.Commit();
}

void Vault::ChangeUser(const User& by, const UserInfo& user) {
    Need(by, Role::Administrator);
    Transaction all(impl_->db);
    if (!impl_->db.Query("SELECT id FROM users WHERE key = ?", KeyOf(user.name)).Next()) {
        throw VaultError("There is no user with the name " + user.name + ".");
    }
    impl_->db.Run("UPDATE users SET role = ?, active = ? WHERE key = ?", static_cast<Id>(user.role), static_cast<Id>(user.active ? 1 : 0),
                  KeyOf(user.name));
    if (impl_->Administrators() == 0) {
        throw VaultError("The vault needs at least one administrator who can sign in.");
    }
    impl_->Log(0, by, "Changed user", user.name + ", " + NameOf(user.role) + (user.active ? "" : ", turned off"));
    all.Commit();
}

void Vault::SetPassword(const User& by, const std::string& name, const std::string& password) {
    if (KeyOf(by.name) != KeyOf(name)) {
        Need(by, Role::Administrator);
    }
    CheckPassword(password);
    Transaction all(impl_->db);
    if (!impl_->db.Query("SELECT id FROM users WHERE key = ?", KeyOf(name)).Next()) {
        throw VaultError("There is no user with the name " + name + ".");
    }
    impl_->StorePassword(name, password);
    impl_->Log(0, by, "Changed password", name);
    all.Commit();
}

// --- Looking around -----------------------------------------------------------------------------

std::vector<FolderInfo> Vault::Folders() const {
    std::vector<FolderInfo> folders;
    auto rows = impl_->db.Query("SELECT id, parent, name FROM folders ORDER BY key");
    while (rows.Next()) {
        folders.push_back({rows.Number(0), rows.Number(1), rows.Text(2)});
    }
    return folders;
}

std::vector<FileInfo> Vault::FilesIn(Id folder) const {
    impl_->NeedFolder(folder);
    return impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.folder = ? AND f.deleted = 0 ORDER BY f.key", folder));
}

std::vector<FileInfo> Vault::Files(const std::vector<Id>& files) const {
    std::vector<FileInfo> found;
    for (const Id file : files) {
        for (auto& f : impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.id = ?", file))) {
            found.push_back(std::move(f));
        }
    }
    return found;
}

std::vector<FileInfo> Vault::Search(const std::string& text) const {
    std::vector<std::string> words;
    for (const auto& word : QString::fromStdString(KeyOf(text)).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        words.push_back(word.toStdString());
    }
    auto files = impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.deleted = 0 ORDER BY f.key"));
    std::erase_if(files, [&words](const FileInfo& f) {
        std::string all = f.path + "\n" + f.changedBy + "\n" + f.checkedOutBy + "\n" + NameOf(f.state) + "\nrevision " + f.revision;
        for (const auto& [name, value] : f.properties) {
            all += "\n" + value;
        }
        const std::string key = KeyOf(all);
        return !std::ranges::all_of(words, [&key](const std::string& word) { return key.find(word) != std::string::npos; });
    });
    return files;
}

std::vector<FileInfo> Vault::CheckedOutFiles() const {
    return impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.deleted = 0 AND f.locked_by <> '' ORDER BY f.key"));
}

std::vector<FileInfo> Vault::DeletedFiles() const {
    return impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.deleted = 1 ORDER BY f.key"));
}

std::vector<FileInfo> Vault::FilesAt(const std::vector<std::string>& paths) const {
    std::vector<Id> ids;
    for (const auto& path : paths) {
        if (const auto id = impl_->FindPath(path)) {
            ids.push_back(*id);
        }
    }
    return Files(ids);
}

FileDetails Vault::Details(Id file) const {
    FileDetails details;
    details.file = impl_->File(file);
    auto versions = impl_->db.Query(
        "SELECT number, revision, released, size, author, time, comment FROM versions WHERE file = ? ORDER BY number DESC", file);
    while (versions.Next()) {
        details.versions.push_back({versions.Int(0), versions.Text(1), versions.Int(2) != 0, versions.Number(3), versions.Text(4),
                                    versions.Number(5), versions.Text(6)});
    }
    details.uses = impl_->Links(impl_->db.Query("SELECT target, target_version FROM links WHERE version = ?",
                                                impl_->VersionRow(file, details.file.version)));
    details.usedIn = impl_->Links(
        impl_->db.Query("SELECT f.id, l.target_version FROM links l JOIN versions v ON v.id = l.version "
                        "JOIN files f ON f.id = v.file AND f.version = v.number WHERE l.target = ? AND f.deleted = 0",
                        file));
    auto events = impl_->db.Query("SELECT time, user, action, detail FROM events WHERE file = ? ORDER BY id DESC LIMIT 1000", file);
    while (events.Next()) {
        details.history.push_back({events.Number(0), events.Text(1), events.Text(2), events.Text(3)});
    }
    return details;
}

Id Vault::LastChange() const {
    auto row = impl_->db.Query("SELECT COALESCE(MAX(id), 0) FROM events");
    row.Next();
    return row.Number(0);
}

std::vector<FetchItem> Vault::FetchList(const std::vector<Id>& files, int version) const {
    if (version != 0 && files.size() != 1) {
        throw VaultError("Choose one file to get an old version.");
    }
    std::vector<FetchItem> list;
    std::set<Id> seen;
    std::vector<std::pair<Id, int>> open;
    for (const Id file : files) {
        open.emplace_back(file, version != 0 ? version : impl_->LiveFile(file).version);
    }
    for (std::size_t next = 0; next < open.size(); ++next) {
        const auto [file, number] = open[next];
        if (!seen.insert(file).second) {
            continue;
        }
        const Id row = impl_->VersionRow(file, number);
        auto content = impl_->db.Query("SELECT content, size FROM versions WHERE id = ?", row);
        content.Next();
        const FileInfo f = impl_->File(file);
        list.push_back({file, f.path, number, content.Text(0), content.Number(1)});
        auto links = impl_->db.Query("SELECT target, target_version FROM links WHERE version = ?", row);
        while (links.Next()) {
            open.emplace_back(links.Number(0), version != 0 ? links.Int(1) : impl_->File(links.Number(0)).version);
        }
    }
    return list;
}

// --- Folders and names --------------------------------------------------------------------------

Id Vault::AddFolder(const User& by, Id parent, const std::string& name) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    impl_->NeedFolder(parent);
    const Id folder = impl_->MakeFolder(by, parent, name);
    all.Commit();
    return folder;
}

void Vault::RenameFolder(const User& by, Id folder, const std::string& name) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    auto row = impl_->db.Query("SELECT parent, name FROM folders WHERE id = ?", folder);
    if (!row.Next()) {
        throw VaultError("The folder is no longer in the vault.");
    }
    const Id parent = row.Number(0);
    const std::string old = impl_->FolderPath(folder);
    if (KeyOf(row.Text(1)) != KeyOf(name)) {
        impl_->NeedFreeName(parent, name);
    } else if (const auto problem = NameProblem(name)) {
        throw VaultError(*problem);
    }
    // A model outside names its parts inside by this folder.
    std::set<Id> inside;
    const std::function<void(Id)> collect = [&](Id at) {
        auto files = impl_->db.Query("SELECT id FROM files WHERE folder = ? AND deleted = 0", at);
        while (files.Next()) {
            inside.insert(files.Number(0));
        }
        auto folders = impl_->db.Query("SELECT id FROM folders WHERE parent = ?", at);
        while (folders.Next()) {
            collect(folders.Number(0));
        }
    };
    collect(folder);
    for (const Id file : inside) {
        impl_->NotCheckedOut(impl_->File(file));
        if (const auto user = impl_->UserOf(file, false, inside)) {
            throw VaultError(old + " cannot get another name, because " + *user + " uses a part in it.");
        }
    }
    impl_->db.Run("UPDATE folders SET name = ?, key = ? WHERE id = ?", name, KeyOf(name), folder);
    impl_->Log(0, by, "Renamed folder", old + " to " + name);
    all.Commit();
}

void Vault::DeleteFolder(const User& by, Id folder) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const std::string path = impl_->FolderPath(folder);
    if (folder == 0) {
        throw VaultError("The top of the vault cannot be deleted.");
    }
    if (impl_->db.Query("SELECT id FROM folders WHERE parent = ?", folder).Next() ||
        impl_->db.Query("SELECT id FROM files WHERE folder = ? AND deleted = 0", folder).Next()) {
        throw VaultError(path + " is not empty.");
    }
    if (impl_->db.Query("SELECT id FROM files WHERE folder = ?", folder).Next()) {
        throw VaultError(path + " still holds deleted files that can be restored, so it stays.");
    }
    impl_->db.Run("DELETE FROM folders WHERE id = ?", folder);
    impl_->Log(0, by, "Deleted folder", path);
    all.Commit();
}

void Vault::RenameFile(const User& by, Id file, const std::string& name) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    if (f.name == name) {
        return;
    }
    impl_->NotCheckedOut(f);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + " and cannot get another name.");
    }
    if (const auto user = impl_->UserOf(file, false)) {
        throw VaultError(f.path + " cannot get another name, because " + *user + " uses it or did so in an earlier version.");
    }
    if (KeyOf(f.name) != KeyOf(name)) {
        impl_->NeedFreeName(f.folder, name);
    } else if (const auto problem = NameProblem(name)) {
        throw VaultError(*problem);
    }
    const auto ending = [](const std::string& text) { return text.rfind('.') == std::string::npos ? std::string() : text.substr(text.rfind('.')); };
    if (KeyOf(ending(f.name)) != KeyOf(ending(name))) {
        throw VaultError("The ending of the name tells the kind of file. Keep it as in " + f.name + ".");
    }
    impl_->db.Run("UPDATE files SET name = ?, key = ? WHERE id = ?", name, KeyOf(name), file);
    impl_->Log(file, by, "Renamed", f.name + " to " + name);
    all.Commit();
}

void Vault::MoveFile(const User& by, Id file, Id folder) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    if (f.folder == folder) {
        return;
    }
    impl_->NotCheckedOut(f);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + " and cannot be moved.");
    }
    if (const auto user = impl_->UserOf(file, false)) {
        throw VaultError(f.path + " cannot be moved, because " + *user + " uses it or did so in an earlier version.");
    }
    if (impl_->db.Query("SELECT l.target FROM links l JOIN versions v ON v.id = l.version WHERE v.file = ?", file).Next()) {
        throw VaultError(f.path + " cannot be moved, because it finds its parts by their folder.");
    }
    impl_->NeedFolder(folder);
    impl_->NeedFreeName(folder, f.name);
    impl_->db.Run("UPDATE files SET folder = ? WHERE id = ?", folder, file);
    impl_->Log(file, by, "Moved", f.path + " to " + impl_->FolderPath(folder));
    all.Commit();
}

void Vault::DeleteFiles(const User& by, const std::vector<Id>& files) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const std::set<Id> together(files.begin(), files.end());
    for (const Id file : together) {
        const FileInfo f = impl_->LiveFile(file);
        impl_->NotCheckedOut(f);
        if (f.state == State::Released) {
            Need(by, Role::Administrator);
        }
        if (const auto user = impl_->UserOf(file, true, together)) {
            throw VaultError(f.path + " cannot be deleted, because " + *user + " uses it.");
        }
        impl_->db.Run("UPDATE files SET deleted = 1 WHERE id = ?", file);
        impl_->Log(file, by, "Deleted");
    }
    all.Commit();
}

void Vault::RestoreFile(const User& by, Id file) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const FileInfo f = impl_->File(file);
    if (!f.deleted) {
        throw VaultError(f.path + " is not deleted.");
    }
    impl_->NeedFreeName(f.folder, f.name);
    for (const auto& part : impl_->Links(impl_->db.Query("SELECT target, target_version FROM links WHERE version = ?",
                                                         impl_->VersionRow(file, f.version)))) {
        if (impl_->File(part.file).deleted) {
            throw VaultError("Restore " + part.path + " first, because " + f.path + " uses it.");
        }
    }
    impl_->db.Run("UPDATE files SET deleted = 0 WHERE id = ?", file);
    impl_->Log(file, by, "Restored");
    all.Commit();
}

// --- Working on files ---------------------------------------------------------------------------

void Vault::CheckOut(const User& by, const std::vector<Id>& files, const std::string& computer) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const Id file : files) {
        const FileInfo f = impl_->LiveFile(file);
        if (f.state != State::InWork) {
            throw VaultError(f.path + " is " + NameOf(f.state) +
                             (f.state == State::Released ? ". Choose New Revision to change it." : " and cannot be changed."));
        }
        if (f.checkedOutBy == by.name && f.checkedOutOn == computer) {
            continue;
        }
        if (f.checkedOutBy == by.name) {
            throw VaultError("You have " + f.path + " checked out on the computer " + f.checkedOutOn + ".");
        }
        impl_->NotCheckedOut(f);
        impl_->db.Run("UPDATE files SET locked_by = ?, locked_on = ?, locked_at = ? WHERE id = ?", by.name, computer.substr(0, 200), impl_->Clock(), file);
        impl_->Log(file, by, "Checked out", computer.substr(0, 200));
    }
    all.Commit();
}

void Vault::UndoCheckOut(const User& by, const std::vector<Id>& files) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const Id file : files) {
        const FileInfo f = impl_->File(file);
        if (f.checkedOutBy.empty()) {
            continue;
        }
        if (f.checkedOutBy != by.name && by.role != Role::Administrator) {
            throw VaultError(f.path + " is checked out by " + f.checkedOutBy + ". Only that user or an administrator can undo it.");
        }
        impl_->db.Run("UPDATE files SET locked_by = '', locked_on = '', locked_at = 0 WHERE id = ?", file);
        impl_->Log(file, by, "Undid check-out", f.checkedOutBy == by.name ? std::string() : "of " + f.checkedOutBy);
    }
    all.Commit();
}

std::vector<Id> Vault::CommitFiles(const User& by, const Commit& commit) {
    Need(by, Role::Editor);
    CheckComment(commit.comment);
    if (commit.items.empty()) {
        throw VaultError("There is nothing to check in.");
    }
    Transaction all(impl_->db);
    std::vector<Id> ids;
    std::vector<Id> rows; // 0 where the contents did not change
    for (const auto& item : commit.items) {
        std::error_code failed;
        const auto remote = FindRemote(item.content);
        const auto size = remote ? remote->size : static_cast<std::int64_t>(fs::file_size(ContentPath(item.content), failed));
        if (failed) {
            throw VaultError("The contents of a file did not arrive. Try again.");
        }
        if (item.properties.size() > 100) {
            throw VaultError("A file has too many properties.");
        }
        Id file = item.file;
        Id row = 0;
        if (file == 0) {
            auto parts = PathParts(item.path);
            const std::string name = parts.back();
            parts.pop_back();
            Id folder = 0;
            for (const auto& part : parts) {
                const auto known = impl_->FindFolder(folder, part);
                folder = known ? *known : impl_->MakeFolder(by, folder, part);
            }
            impl_->NeedFreeName(folder, name);
            impl_->db.Run("INSERT INTO files (folder, name, key) VALUES (?, ?, ?)", folder, name, KeyOf(name));
            file = impl_->db.LastId();
            if (commit.keepCheckedOut) {
                impl_->db.Run("UPDATE files SET locked_by = ?, locked_on = ?, locked_at = ? WHERE id = ?", by.name,
                              commit.computer.substr(0, 200), impl_->Clock(), file);
            }
            row = impl_->AddVersion(by, file, item.content, size, commit.comment);
            impl_->Log(file, by, "Added", commit.comment);
        } else {
            const FileInfo f = impl_->LiveFile(file);
            if (f.checkedOutBy != by.name) {
                throw VaultError(f.checkedOutBy.empty() ? f.path + " is not checked out. Check it out first."
                                                        : f.path + " is checked out by " + f.checkedOutBy + ".");
            }
            if (item.baseVersion != f.version) {
                throw VaultError(f.path + " has a newer version in the vault than the one that was changed.");
            }
            if (item.content != f.content) {
                row = impl_->AddVersion(by, file, item.content, size, commit.comment);
                impl_->Log(file, by, "Checked in", "Version " + std::to_string(f.version + 1) + (commit.comment.empty() ? "" : ": " + commit.comment));
            } else {
                impl_->Log(file, by, "Checked in", "Without changes");
            }
            if (!commit.keepCheckedOut) {
                impl_->db.Run("UPDATE files SET locked_by = '', locked_on = '', locked_at = 0 WHERE id = ?", file);
            }
        }
        for (const auto& [name, value] : item.properties) {
            if (row != 0 && !name.empty() && name.size() <= 200 && !value.empty() && value.size() <= 2000) {
                impl_->db.Run("INSERT INTO properties VALUES (?, ?, ?)", row, name, value);
            }
        }
        ids.push_back(file);
        rows.push_back(row);
    }
    // Only now, because the new files can use each other.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i] == 0) {
            continue;
        }
        for (const auto& path : commit.items[i].uses) {
            const auto part = impl_->FindPath(path);
            if (!part) {
                throw VaultError(impl_->File(ids[i]).path + " uses " + path + ", which is not in the vault. Add it first.");
            }
            if (*part != ids[i]) {
                impl_->db.Run("INSERT OR IGNORE INTO links SELECT ?, id, version FROM files WHERE id = ?", rows[i], *part);
            }
        }
    }
    all.Commit();
    return ids;
}

void Vault::RollBack(const User& by, Id file, int version, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    impl_->NotCheckedOut(f);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + " and cannot be changed.");
    }
    if (version == f.version) {
        throw VaultError("Version " + std::to_string(version) + " is the latest one already.");
    }
    const Id old = impl_->VersionRow(file, version);
    auto links = impl_->db.Query("SELECT f.id FROM links l JOIN files f ON f.id = l.target WHERE l.version = ? AND f.deleted = 1", old);
    if (links.Next()) {
        throw VaultError("That version uses " + impl_->File(links.Number(0)).path + ", which has been deleted. Restore it first.");
    }
    auto content = impl_->db.Query("SELECT content, size FROM versions WHERE id = ?", old);
    content.Next();
    const std::string note = "Back to version " + std::to_string(version) + (comment.empty() ? "" : ": " + comment);
    const Id row = impl_->AddVersion(by, file, content.Text(0), content.Number(1), note);
    impl_->db.Run("INSERT INTO properties SELECT ?, name, value FROM properties WHERE version = ?", row, old);
    impl_->db.Run("INSERT INTO links SELECT ?, target, target_version FROM links WHERE version = ?", row, old);
    impl_->Log(file, by, "Rolled back", note);
    all.Commit();
}

void Vault::SetState(const User& by, const std::vector<Id>& files, State state, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    const std::set<Id> together(files.begin(), files.end());
    for (const Id file : together) {
        const FileInfo f = impl_->LiveFile(file);
        if (f.state == state) {
            continue;
        }
        impl_->NotCheckedOut(f);
        if (!MayMove(f.state, state, by.role)) {
            throw VaultError(MayMove(f.state, state, Role::Administrator)
                                 ? "This needs the role " + NameOf(Role::Approver) + ", and you have the role " + NameOf(by.role) + "."
                                 : f.path + " is " + NameOf(f.state) + " and cannot become " + NameOf(state) + ".");
        }
        const Id row = impl_->VersionRow(file, f.version);
        if (state == State::Released) {
            auto links = impl_->db.Query("SELECT target FROM links WHERE version = ?", row);
            while (links.Next()) {
                const FileInfo part = impl_->File(links.Number(0));
                if (part.state != State::Released && !together.contains(part.id)) {
                    throw VaultError(f.path + " uses " + part.path + ", which is " + NameOf(part.state) + ". Release it first, or both together.");
                }
            }
            if (f.state != State::Obsolete) {
                // What is approved is the model with its parts as they are now.
                impl_->db.Run("UPDATE links SET target_version = (SELECT version FROM files WHERE id = target) WHERE version = ?", row);
            }
            impl_->db.Run("UPDATE versions SET released = 1 WHERE id = ?", row);
        }
        impl_->db.Run("UPDATE files SET state = ? WHERE id = ?", static_cast<Id>(state), file);
        impl_->Log(file, by, "Changed to " + NameOf(state), "Revision " + f.revision + (comment.empty() ? "" : ": " + comment));
    }
    all.Commit();
}

void Vault::Revise(const User& by, const std::vector<Id>& files, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    Transaction all(impl_->db);
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        const FileInfo f = impl_->LiveFile(file);
        if (f.state != State::Released) {
            throw VaultError(f.path + " is " + NameOf(f.state) + ". Only a released file gets a new revision.");
        }
        const std::string next = NextRevision(f.revision);
        impl_->db.Run("UPDATE files SET state = 0, revision = ? WHERE id = ?", next, file);
        impl_->Log(file, by, "Started revision " + next, comment);
    }
    all.Commit();
}

// --- Views that open in a web browser -----------------------------------------------------------

namespace {

/// Text of a stranger: valid, without control characters except new lines, and not too long.
std::string CleanText(const std::string& text, qsizetype most, bool lines) {
    QString clean;
    for (const QChar c : QString::fromStdString(text)) {
        const bool isBreak = c == QLatin1Char('\n') || c == QLatin1Char('\t');
        // Marks that turn the direction of the text around could make it look like something else.
        const bool turns = (c.unicode() >= 0x202A && c.unicode() <= 0x202E) || (c.unicode() >= 0x2066 && c.unicode() <= 0x2069);
        if (isBreak && !lines) {
            clean += QLatin1Char(' ');
        } else if ((isBreak || c.category() != QChar::Other_Control) && !turns) {
            clean += c;
        }
    }
    clean = clean.trimmed();
    if (clean.size() > most) {
        throw VaultError("The text is too long. The limit is " + std::to_string(most) + " characters.");
    }
    return clean.toStdString();
}

SharedView ReadView(const Statement& row) {
    return {row.Number(0), row.Text(1), row.Text(2), row.Number(3), row.Number(4), row.Number(5), row.Text(6), {}};
}

bool MayDelete(const Vault::User& by, const std::string& author) {
    return by.role == Role::Administrator || (by.role >= Role::Editor && by.name == author);
}

constexpr const char* kViewColumns = "SELECT id, name, author, time, expires, size, token FROM shared_views ";

} // namespace

SharedView Vault::ShareView(const User& by, const std::string& name, const std::string& content, int days) {
    Need(by, Role::Editor);
    const std::string clean = CleanText(name, 200, false);
    if (clean.empty()) {
        throw VaultError("Give the view a name.");
    }
    if (days < 0 || days > 3650) {
        throw VaultError("A view can be shared for up to 3650 days.");
    }
    if (!HasContent(content)) {
        throw VaultError("The view did not arrive on the server. Share it again.");
    }
    std::error_code failed;
    const auto size = static_cast<std::int64_t>(fs::file_size(ContentPath(content), failed));
    if (failed || size > kMostViewSize) {
        throw VaultError("The view is too large for a web browser. Hide some of the parts and share it again.");
    }
    const std::int64_t now = Now();
    const std::string token = NewSecret();
    Transaction all(impl_->db);
    impl_->db.Run("INSERT INTO shared_views (token, name, author, time, expires, content, size) VALUES (?, ?, ?, ?, ?, ?, ?)", token, clean, by.name,
                  now, days == 0 ? std::int64_t{0} : now + std::int64_t{86400} * days, content, size);
    const Id view = impl_->db.LastId();
    impl_->Log(0, by, "Shared view", clean);
    all.Commit();
    return {view, clean, by.name, now, days == 0 ? 0 : now + std::int64_t{86400} * days, size, token, {}};
}

std::vector<SharedView> Vault::SharedViews(const User& by) const {
    std::vector<SharedView> views;
    const std::int64_t now = Now();
    for (auto rows = impl_->db.Query(std::string(kViewColumns) + "ORDER BY id DESC"); rows.Next();) {
        auto view = ReadView(rows);
        if (view.expires != 0 && view.expires <= now) {
            if (!MayDelete(by, view.author)) {
                continue;
            }
            view.token.clear(); // Its link leads nowhere any more.
        }
        views.push_back(std::move(view));
        // Without the drawings, which only the web page can show.
        for (auto notes = impl_->db.Query("SELECT id, name, text, time, '' FROM view_comments WHERE view = ? ORDER BY id", views.back().id);
             notes.Next();) {
            views.back().comments.push_back({notes.Number(0), notes.Text(1), notes.Text(2), notes.Number(3), notes.Text(4)});
        }
    }
    return views;
}

void Vault::DeleteSharedView(const User& by, Id view) {
    Need(by, Role::Editor);
    {
        Transaction all(impl_->db);
        auto row = impl_->db.Query("SELECT content, author, name FROM shared_views WHERE id = ?", view);
        if (!row.Next()) {
            return; // Someone else was faster.
        }
        if (!MayDelete(by, row.Text(1))) {
            throw VaultError("Only " + row.Text(1) + " or an administrator can delete this view.");
        }
        ForgetView(by, view, row.Text(2), row.Text(0));
        all.Commit();
    }
    RemoveUnwanted();
    // What was deleted is still in the log of the database until it is taken over.
    impl_->db.Script("PRAGMA wal_checkpoint(TRUNCATE);");
}

int Vault::DeleteOldViews(std::int64_t now) {
    struct Old {
        Id view;
        std::string name;
        std::string content;
    };
    std::vector<Old> old;
    {
        Transaction all(impl_->db);
        for (auto rows = impl_->db.Query("SELECT id, name, content FROM shared_views WHERE expires <> 0 AND expires <= ?", now - std::int64_t{86400} * kDaysAfterEnd);
             rows.Next();) {
            old.push_back({rows.Number(0), rows.Text(1), rows.Text(2)});
        }
        for (const auto& [view, name, content] : old) {
            ForgetView({"PDM server", Role::Administrator}, view, name, content);
        }
        all.Commit();
    }
    RemoveUnwanted(); // Also what was in use the last time
    if (!old.empty()) {
        impl_->db.Script("PRAGMA wal_checkpoint(TRUNCATE);");
    }
    return static_cast<int>(old.size());
}

void Vault::ForgetView(const User& by, Id view, const std::string& name, const std::string& content) {
    impl_->db.Run("INSERT OR IGNORE INTO unwanted_contents (content) VALUES (?)", content);
    impl_->db.Run("DELETE FROM view_comments WHERE view = ?", view);
    impl_->db.Run("DELETE FROM shared_views WHERE id = ?", view);
    impl_->Log(0, by, "Deleted shared view", name);
}

void Vault::RemoveUnwanted() {
    std::vector<std::string> contents;
    for (auto rows = impl_->db.Query("SELECT content FROM unwanted_contents"); rows.Next();) {
        contents.push_back(rows.Text(0));
    }
    for (const auto& content : contents) {
        const bool isNeeded =
            impl_->db.Query("SELECT 1 FROM shared_views WHERE content = ? UNION SELECT 1 FROM versions WHERE content = ?", content, content).Next();
        std::error_code failed;
        if (!isNeeded) {
            fs::remove(ContentPath(content), failed);
        }
        if (!failed) { // Windows keeps a file that someone reads now. It is tried again later.
            impl_->db.Run("DELETE FROM unwanted_contents WHERE content = ?", content);
        }
    }
}

void Vault::DeleteViewComment(const User& by, Id comment) {
    Need(by, Role::Editor);
    auto row = impl_->db.Query("SELECT v.author FROM view_comments c JOIN shared_views v ON v.id = c.view WHERE c.id = ?", comment);
    if (!row.Next()) {
        return;
    }
    if (row.Text(0) != by.name && by.role != Role::Administrator) {
        throw VaultError("Only " + row.Text(0) + " or an administrator can delete this comment.");
    }
    impl_->db.Run("DELETE FROM view_comments WHERE id = ?", comment);
}

std::optional<SharedView> Vault::FindSharedView(const std::string& token) const {
    auto row = impl_->db.Query(std::string(kViewColumns) + "WHERE token = ? AND (expires = 0 OR expires > ?)", token, Now());
    if (!row.Next()) {
        return std::nullopt;
    }
    auto view = ReadView(row);
    for (auto notes = impl_->db.Query("SELECT id, name, text, time, mark FROM view_comments WHERE view = ? ORDER BY id", view.id); notes.Next();) {
        view.comments.push_back({notes.Number(0), notes.Text(1), notes.Text(2), notes.Number(3), notes.Text(4)});
    }
    return view;
}

fs::path Vault::SharedViewPath(const std::string& token) const {
    auto row = impl_->db.Query("SELECT content FROM shared_views WHERE token = ? AND (expires = 0 OR expires > ?)", token, Now());
    if (!row.Next()) {
        throw VaultError("This view is no longer shared.");
    }
    return ContentPath(row.Text(0));
}

void Vault::AddViewComment(const std::string& token, const ViewComment& comment) {
    const auto view = FindSharedView(token);
    if (!view) {
        throw VaultError("This view is no longer shared.");
    }
    if (view->comments.size() >= static_cast<std::size_t>(kMostComments)) {
        throw VaultError("This view has too many comments.");
    }
    const std::string name = CleanText(comment.name, 60, false);
    const std::string text = CleanText(comment.text, 4000, true);
    if (name.empty() || (text.empty() && comment.mark.empty())) {
        throw VaultError(name.empty() ? "Give your name." : "Write a comment.");
    }
    if (comment.mark.size() > 20000) {
        throw VaultError("The drawing is too large.");
    }
    std::size_t size = name.size() + text.size() + comment.mark.size();
    for (const auto& other : view->comments) {
        size += other.name.size() + other.text.size() + other.mark.size();
    }
    if (size > kMostCommentSize) {
        throw VaultError("The comments of this view are full.");
    }
    impl_->db.Run("INSERT INTO view_comments (view, name, text, time, mark) VALUES (?, ?, ?, ?, ?)", view->id, name, text, Now(), comment.mark);
}

// --- Shapes -------------------------------------------------------------------------------------

std::vector<ShapeInfo> Vault::Shapes(const std::vector<std::string>& endings) const {
    std::map<std::string, std::string> known;
    for (auto rows = impl_->db.Query("SELECT content, shape FROM shapes"); rows.Next();) {
        known.emplace(rows.Text(0), rows.Text(1));
    }
    std::vector<ShapeInfo> shapes;
    for (const auto& file : impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.deleted = 0 ORDER BY f.id"))) {
        const std::string key = KeyOf(file.name);
        if (std::ranges::any_of(endings, [&](const std::string& ending) { return key.ends_with(ending); })) {
            const auto shape = known.find(file.content);
            shapes.push_back({file.id, file.path, file.content, file.size, shape == known.end() ? std::string() : shape->second});
        }
    }
    return shapes;
}

void Vault::StoreShapes(const User& by, const std::map<std::string, std::string>& shapes) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const auto& [content, shape] : shapes) {
        if (shape.size() > 8000) {
            throw VaultError("The description of the shape is too long.");
        }
        if (HasContent(content)) {
            impl_->db.Run("INSERT OR REPLACE INTO shapes (content, shape) VALUES (?, ?)", content, shape);
        }
    }
    all.Commit();
}

// --- Contents -----------------------------------------------------------------------------------

fs::path Vault::ContentPath(const std::string& hash) const {
    if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos) {
        throw VaultError("This is not the name of any contents.");
    }
    return folder_ / "contents" / hash.substr(0, 2) / hash;
}

fs::path Vault::IncomingFolder() const {
    return folder_ / "incoming";
}

bool Vault::HasContent(const std::string& hash) const {
    std::error_code failed;
    return fs::is_regular_file(ContentPath(hash), failed) || FindRemote(hash).has_value();
}

// --- A copy of a vault that lives in a cloud storage ---------------------------------------------

void Vault::CreateReplica(const fs::path& folder, const std::string& name, const std::string& id, const Position& position) {
    if (const auto problem = NameProblem(name)) { // Each computer names a folder after the vault.
        throw VaultError(*problem);
    }
    std::error_code failed;
    fs::create_directories(folder, failed);
    if (failed || !fs::is_empty(folder, failed) || failed) {
        throw VaultError("The folder for the copy of the vault could not be made: " + Utf8(folder));
    }
    fs::permissions(folder, fs::perms::owner_all, failed);
    Impl made(Utf8(folder / kDatabaseFile));
    Transaction all(made.db);
    made.db.Script(kTables);
    made.db.Script("PRAGMA user_version = " + std::to_string(kSchema));
    made.db.Run("INSERT INTO meta VALUES ('name', ?), ('id', ?), ('entry', ?), ('next', ?)", name, id, std::to_string(position.number),
                position.next);
    all.Commit();
}

Vault::Position Vault::At() const {
    const std::string number = impl_->Meta("entry");
    return {QString::fromStdString(number).toLongLong(), impl_->Meta("next")};
}

void Vault::MoveTo(const Position& position) {
    Transaction all(impl_->db);
    impl_->db.Run("UPDATE meta SET value = ? WHERE key = 'entry'", std::to_string(position.number));
    impl_->db.Run("UPDATE meta SET value = ? WHERE key = 'next'", position.next);
    all.Commit();
}

std::optional<Vault::RemoteContent> Vault::FindRemote(const std::string& hash) const {
    auto row = impl_->db.Query("SELECT id, size FROM remote_contents WHERE content = ?", hash);
    return row.Next() ? std::optional(RemoteContent{row.Text(0), row.Number(1)}) : std::nullopt;
}

void Vault::AddRemote(const std::string& hash, const RemoteContent& content) {
    static_cast<void>(ContentPath(hash)); // Refuses what is not a hash
    impl_->db.Run("INSERT OR IGNORE INTO remote_contents (content, id, size) VALUES (?, ?, ?)", hash, content.id, content.size);
}

void Vault::SetTime(std::int64_t time) noexcept {
    impl_->time = time;
}

struct Vault::Attempt::Changes {
    explicit Changes(Database& database) : all(database) {}
    Transaction all;
};

Vault::Attempt::Attempt(Vault& vault) : changes_(std::make_unique<Changes>(vault.impl_->db)) {}
Vault::Attempt::~Attempt() = default;
void Vault::Attempt::Commit() {
    changes_->all.Commit();
}

void Vault::AcceptContent(const fs::path& upload, const std::string& hash) {
    std::error_code failed;
    const fs::path target = ContentPath(hash);
    if (HasContent(hash)) {
        fs::remove(upload, failed);
        return;
    }
    fs::create_directories(target.parent_path(), failed);
    fs::rename(upload, target, failed);
    if (failed) {
        throw VaultError("The server could not store the file: " + failed.message());
    }
}

void Vault::BackUp(const fs::path& folder) const {
    std::error_code failed;
    fs::create_directories(folder, failed);
    const fs::path database = folder / kDatabaseFile;
    if (IsVault(folder)) {
        if (Vault(folder).UniqueId() != UniqueId()) {
            throw VaultError("The backup folder holds another vault: " + Utf8(folder));
        }
    } else if (!fs::is_empty(folder, failed) || failed) {
        throw VaultError("The backup folder must be empty or hold an older backup: " + Utf8(folder));
    }
    // The database first: whatever it names is stored already, and contents never change.
    const fs::path fresh = folder / "vault.db.new";
    fs::remove(fresh, failed);
    impl_->db.CopyTo(Utf8(fresh));
    {
        Database copy(Utf8(fresh));
        std::vector<std::string> hashes;
        for (auto rows = copy.Query("SELECT content FROM versions UNION SELECT content FROM shared_views"); rows.Next();) {
            hashes.push_back(rows.Text(0));
        }
        copy.Script("PRAGMA journal_mode = DELETE"); // Everything in one file
        for (const auto& hash : hashes) {
            const fs::path target = folder / "contents" / hash.substr(0, 2) / hash;
            if (fs::exists(target, failed)) {
                continue;
            }
            fs::create_directories(target.parent_path(), failed);
            fs::path partial = target;
            partial += ".new";
            fs::copy_file(ContentPath(hash), partial, fs::copy_options::overwrite_existing, failed);
            if (!failed) {
                fs::rename(partial, target, failed);
            }
            if (failed) {
                throw VaultError("The backup is not complete. A file could not be copied: " + failed.message());
            }
        }
    }
    for (const char* end : {"-wal", "-shm"}) {
        fs::remove(folder / (std::string(kDatabaseFile) + end), failed);
    }
    failed.clear();
    fs::rename(fresh, database, failed);
    if (failed) {
        throw VaultError("The backup is not complete. The database could not be replaced: " + failed.message());
    }
}

} // namespace spark3d::services::pdm
