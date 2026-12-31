#include "spark3d/services/pdm/vault.hpp"

#include "vault_impl.hpp"

#include <QString>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <functional>
#include <set>
#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

namespace {

constexpr int kSchema = 1;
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
CREATE TABLE IF NOT EXISTS link_counts (
    version INTEGER NOT NULL REFERENCES versions (id), target INTEGER NOT NULL REFERENCES files (id), quantity INTEGER NOT NULL,
    PRIMARY KEY (version, target)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS standard_parts (
    version INTEGER NOT NULL REFERENCES versions (id), key TEXT NOT NULL, quantity INTEGER NOT NULL, PRIMARY KEY (version, key)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS counted_versions (version INTEGER PRIMARY KEY REFERENCES versions (id));
CREATE TABLE IF NOT EXISTS follows (
    file INTEGER NOT NULL REFERENCES files (id), target INTEGER NOT NULL REFERENCES files (id), follow INTEGER NOT NULL,
    version INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (file, target)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS content_checks (content TEXT PRIMARY KEY, time INTEGER NOT NULL, problem INTEGER NOT NULL) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS given_up (id TEXT PRIMARY KEY) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS change_orders (
    id INTEGER PRIMARY KEY AUTOINCREMENT, title TEXT NOT NULL, reason TEXT NOT NULL, state INTEGER NOT NULL, author TEXT NOT NULL,
    created INTEGER NOT NULL, changed INTEGER NOT NULL, proposal TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS order_files (
    change_order INTEGER NOT NULL REFERENCES change_orders (id), file INTEGER NOT NULL REFERENCES files (id), action INTEGER NOT NULL,
    version INTEGER NOT NULL DEFAULT 0, revision TEXT NOT NULL DEFAULT '', before_version INTEGER NOT NULL DEFAULT 0,
    before_revision TEXT NOT NULL DEFAULT '', PRIMARY KEY (change_order, file)) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS order_file ON order_files (file);
CREATE TABLE IF NOT EXISTS order_decisions (
    change_order INTEGER NOT NULL REFERENCES change_orders (id), file INTEGER NOT NULL REFERENCES files (id), version INTEGER NOT NULL,
    PRIMARY KEY (change_order, file, version)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS order_impact (
    change_order INTEGER NOT NULL REFERENCES change_orders (id), file INTEGER NOT NULL REFERENCES files (id), version INTEGER NOT NULL,
    state INTEGER NOT NULL, revision TEXT NOT NULL, part TEXT NOT NULL, distance INTEGER NOT NULL, top INTEGER NOT NULL, effect INTEGER NOT NULL,
    PRIMARY KEY (change_order, file, version)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS audit (
    id INTEGER PRIMARY KEY, time INTEGER NOT NULL, user TEXT NOT NULL, change_order INTEGER NOT NULL, action TEXT NOT NULL,
    reason TEXT NOT NULL, files TEXT NOT NULL, hash TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS audit_order ON audit (change_order);
CREATE TRIGGER IF NOT EXISTS audit_stays BEFORE UPDATE ON audit BEGIN SELECT RAISE(ABORT, 'The record about releases never changes.'); END;
CREATE TRIGGER IF NOT EXISTS audit_is_kept BEFORE DELETE ON audit BEGIN SELECT RAISE(ABORT, 'The record about releases never changes.'); END;
CREATE TABLE IF NOT EXISTS branches (
    id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, author TEXT NOT NULL, created INTEGER NOT NULL, closed INTEGER NOT NULL,
    state INTEGER NOT NULL, folder INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS branch_files (
    branch INTEGER NOT NULL REFERENCES branches (id), file INTEGER NOT NULL REFERENCES files (id), origin INTEGER NOT NULL REFERENCES files (id),
    base INTEGER NOT NULL, PRIMARY KEY (branch, file)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS shapes (content TEXT PRIMARY KEY, shape TEXT NOT NULL) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS pictures (content TEXT PRIMARY KEY, picture TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS release_due (version INTEGER PRIMARY KEY REFERENCES versions (id), user TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS release_sets (
    version INTEGER PRIMARY KEY REFERENCES versions (id), time INTEGER NOT NULL, author TEXT NOT NULL, problem TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS release_files (
    version INTEGER NOT NULL REFERENCES versions (id), name TEXT NOT NULL, content TEXT NOT NULL, size INTEGER NOT NULL,
    PRIMARY KEY (version, name)) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS release_contents ON release_files (content);
)";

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

std::string Utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

} // namespace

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
        throw VaultError(row.Int(0) > kSchema ? "A newer version of the Spark Vault server made this vault. Update SPARK3D on the server."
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
    const auto closed = impl_->ClosedFolders();
    while (rows.Next()) {
        if (!closed.contains(rows.Number(0))) {
            folders.push_back({rows.Number(0), rows.Number(1), rows.Text(2)});
        }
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
    details.uses = impl_->Uses(file);
    details.usedIn = impl_->UsedIn(file);
    auto events = impl_->db.Query("SELECT time, user, action, detail FROM events WHERE file = ? ORDER BY id DESC LIMIT 1000", file);
    while (events.Next()) {
        details.history.push_back({events.Number(0), events.Text(1), events.Text(2), events.Text(3)});
    }
    details.releases = impl_->ReleaseSets(file);
    return details;
}

Id Vault::LastChange() const {
    auto row = impl_->db.Query("SELECT COALESCE(MAX(id), 0) FROM events");
    row.Next();
    return row.Number(0);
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
        impl_->NotInOrder(f);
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
    for (const auto& part : impl_->Uses(file)) {
        if (impl_->File(part.file).deleted) {
            throw VaultError("Restore " + part.path + " first, because " + f.path + " uses it.");
        }
    }
    impl_->db.Run("UPDATE files SET deleted = 0 WHERE id = ?", file);
    impl_->NeedNoLoop({file});
    impl_->Log(file, by, "Restored");
    all.Commit();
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
    if (FindRemote(hash)) {
        return true;
    }
    // One that is known to be damaged is wanted again.
    return fs::is_regular_file(ContentPath(hash), failed) && !impl_->db.Query("SELECT 1 FROM content_checks WHERE content = ? AND problem != 0", hash).Next();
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

void Vault::ReplaceRemote(const std::string& hash, const RemoteContent& content) {
    static_cast<void>(ContentPath(hash));
    impl_->db.Run("INSERT OR REPLACE INTO remote_contents (content, id, size) VALUES (?, ?, ?)", hash, content.id, content.size);
}

void Vault::SetTime(std::int64_t time) noexcept {
    impl_->time = time;
}

void Vault::SetRules(int rules) noexcept {
    impl_->rules = rules;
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
    impl_->Repaired(hash, folder_);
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
        for (auto rows = copy.Query("SELECT content FROM versions UNION SELECT content FROM shared_views UNION SELECT content FROM release_files"); rows.Next();) {
            hashes.push_back(rows.Text(0));
        }
        copy.Script("PRAGMA journal_mode = DELETE"); // Everything in one file
        for (const auto& hash : hashes) {
            const fs::path target = folder / "contents" / hash.substr(0, 2) / hash;
            if (fs::exists(target, failed)) {
                continue;
            }
            if (!fs::exists(ContentPath(hash), failed)) {
                throw VaultError("The backup is not complete, because a file in the vault is damaged or missing. Storage in the Spark Vault tab repairs it.");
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
