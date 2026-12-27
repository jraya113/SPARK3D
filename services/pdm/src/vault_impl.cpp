#include "vault_impl.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QString>

#include <algorithm>
#include <array>

namespace spark3d::services::pdm {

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

std::string NewSecret() {
    std::array<quint32, 8> random{};
    QRandomGenerator::system()->fillRange(random.data(), static_cast<qsizetype>(random.size()));
    return QByteArray(reinterpret_cast<const char*>(random.data()), static_cast<qsizetype>(sizeof(random))).toHex().toStdString();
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

std::string Vault::Impl::Meta(const std::string& key) const {
    auto row = db.Query("SELECT value FROM meta WHERE key = ?", key);
    return row.Next() ? row.Text(0) : std::string();
}

void Vault::Impl::Log(Id file, const User& by, const std::string& action, const std::string& detail) {
    db.Run("INSERT INTO events (file, time, user, action, detail) VALUES (?, ?, ?, ?, ?)", file, Clock(), by.name, action, detail);
}

std::string Vault::Impl::FolderPath(Id folder) const {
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

std::vector<FileInfo> Vault::Impl::Read(Statement rows) const {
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

FileInfo Vault::Impl::File(Id file) const {
    auto found = Read(db.Query(std::string(kFileColumns) + "WHERE f.id = ?", file));
    if (found.empty()) {
        throw VaultError("The file is no longer in the vault.");
    }
    return found.front();
}

FileInfo Vault::Impl::LiveFile(Id file) const {
    auto found = File(file);
    if (found.deleted) {
        throw VaultError(found.path + " has been deleted from the vault.");
    }
    return found;
}

std::optional<Id> Vault::Impl::FindFolder(Id parent, const std::string& name) const {
    auto row = db.Query("SELECT id FROM folders WHERE parent = ? AND key = ?", parent, KeyOf(name));
    return row.Next() ? std::optional(row.Number(0)) : std::nullopt;
}

std::optional<Id> Vault::Impl::FindFile(Id folder, const std::string& name) const {
    auto row = db.Query("SELECT id FROM files WHERE folder = ? AND key = ? AND deleted = 0", folder, KeyOf(name));
    return row.Next() ? std::optional(row.Number(0)) : std::nullopt;
}

std::optional<Id> Vault::Impl::FindPath(const std::string& path) const {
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

void Vault::Impl::NeedFreeName(Id folder, const std::string& name) const {
    if (const auto problem = NameProblem(name)) {
        throw VaultError(*problem);
    }
    if (FindFolder(folder, name) || FindFile(folder, name)) {
        throw VaultError(FolderPath(folder) + name + " is in the vault already.");
    }
}

Id Vault::Impl::MakeFolder(const User& by, Id parent, const std::string& name) {
    NeedFreeName(parent, name);
    db.Run("INSERT INTO folders (parent, name, key) VALUES (?, ?, ?)", parent, name, KeyOf(name));
    const Id folder = db.LastId();
    if (std::ranges::count(FolderPath(folder), '/') > 29) {
        throw VaultError("There are too many folders inside each other.");
    }
    Log(0, by, "Added folder", FolderPath(folder));
    return folder;
}

Id Vault::Impl::VersionRow(Id file, int number) const {
    auto row = db.Query("SELECT id FROM versions WHERE file = ? AND number = ?", file, static_cast<Id>(number));
    if (!row.Next()) {
        throw VaultError("The vault does not have version " + std::to_string(number) + " of this file.");
    }
    return row.Number(0);
}

Id Vault::Impl::AddVersion(const User& by, Id file, const std::string& content, std::int64_t size, const std::string& comment) {
    db.Run("UPDATE files SET version = version + 1 WHERE id = ?", file);
    db.Run("INSERT INTO versions (file, number, content, size, author, time, comment, revision) "
           "SELECT id, version, ?, ?, ?, ?, ?, revision FROM files WHERE id = ?",
           content, size, by.name, Clock(), comment, file);
    return db.LastId();
}

std::optional<std::string> Vault::Impl::UserOf(Id file, bool latestOnly, const std::set<Id>& except) const {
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

std::vector<Link> Vault::Impl::Links(Statement rows) const {
    std::vector<Link> links;
    while (rows.Next()) {
        const FileInfo f = File(rows.Number(0));
        links.push_back({f.id, f.path, rows.Int(1), f.version, f.state, f.revision});
    }
    std::ranges::sort(links, {}, &Link::path);
    return links;
}

void Vault::Impl::NotCheckedOut(const FileInfo& f) const {
    if (!f.checkedOutBy.empty()) {
        throw VaultError(f.path + " is checked out by " + f.checkedOutBy + ".");
    }
}

int Vault::Impl::Administrators() const {
    auto row = db.Query("SELECT COUNT(*) FROM users WHERE active = 1 AND role = ?", static_cast<Id>(Role::Administrator));
    row.Next();
    return row.Int(0);
}

void Vault::Impl::StorePassword(const std::string& name, const std::string& password) {
    const std::string salt = NewSecret();
    db.Run("UPDATE users SET salt = ?, password = ?, rounds = ? WHERE key = ?", salt, HashPassword(password, salt, kPasswordRounds),
           static_cast<Id>(kPasswordRounds), KeyOf(name));
}

void Vault::Impl::InsertUser(const UserInfo& user, const std::string& password) {
    CheckPassword(password);
    const std::string name = CleanUserName(user.name);
    if (db.Query("SELECT id FROM users WHERE key = ?", KeyOf(name)).Next()) {
        throw VaultError("There is a user with the name " + name + " already.");
    }
    db.Run("INSERT INTO users (name, key, role, salt, password, rounds, active) VALUES (?, ?, ?, '', '', 1, ?)", name, KeyOf(name),
           static_cast<Id>(user.role), static_cast<Id>(user.active ? 1 : 0));
    StorePassword(name, password);
}

} // namespace spark3d::services::pdm
