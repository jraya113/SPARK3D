#pragma once

#include "database.hpp"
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
    "v.content, v.size, v.author, v.time, v.comment, v.id FROM files f JOIN versions v ON v.file = f.id AND v.number = f.version ";

struct Vault::Impl {
    explicit Impl(const std::string& file) : db(file) {}
    mutable Database db;
    std::int64_t time = 0; // Of a change that is repeated here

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
    Id AddVersion(const User& by, Id file, const std::string& content, std::int64_t size, const std::string& comment);
    /// The first file that uses this one now or did so in an old version, and is not in `except`.
    [[nodiscard]] std::optional<std::string> UserOf(Id file, bool latestOnly, const std::set<Id>& except = {}) const;
    [[nodiscard]] std::vector<Link> Links(Statement rows) const;
    void NotCheckedOut(const FileInfo& f) const;
    [[nodiscard]] int Administrators() const;
    void StorePassword(const std::string& name, const std::string& password);
    void InsertUser(const UserInfo& user, const std::string& password);
};

} // namespace spark3d::services::pdm
