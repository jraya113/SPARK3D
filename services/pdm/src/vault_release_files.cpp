// The PDF, DXF and STEP files of released versions.
#include "vault_impl.hpp"

#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMostFiles = 2000; // Of one version. An assembly can hold many parts in one file.

} // namespace

void Vault::Impl::NoteDue(const User& by, const std::vector<Id>& files) {
    if (rules < 6 || !Settings().releases.Any()) {
        return;
    }
    for (const Id file : files) {
        const FileInfo f = File(file);
        if (KindOf(f) != package::OwnFile::None) {
            db.Run("INSERT OR IGNORE INTO release_due (version, user) VALUES (?, ?)", VersionRow(file, f.version), by.name);
        }
    }
}

std::vector<ReleaseSet> Vault::Impl::ReleaseSets(Id file) const {
    std::vector<ReleaseSet> sets;
    auto rows = db.Query("SELECT s.version, v.number, v.revision, s.time, s.author, s.problem FROM release_sets s JOIN versions v ON v.id = s.version "
                         "WHERE v.file = ? ORDER BY v.number DESC", file);
    while (rows.Next()) {
        ReleaseSet set{rows.Int(1), rows.Text(2), rows.Number(3), rows.Text(4), rows.Text(5), {}};
        for (auto files = db.Query("SELECT name, content, size FROM release_files WHERE version = ? ORDER BY name", rows.Number(0)); files.Next();) {
            set.files.push_back({files.Text(0), files.Text(1), files.Number(2)});
        }
        sets.push_back(std::move(set));
    }
    return sets;
}

std::vector<DueRelease> Vault::DueReleases(const std::string& user) const {
    std::vector<DueRelease> due;
    const std::string maker = Settings().maker;
    // One who can no longer sign in would never make them.
    const bool isShared = !maker.empty() && (Users().empty() || FindUser(maker));
    if (isShared && user != maker) {
        return due;
    }
    auto rows = impl_->db.Query("SELECT v.file, v.number, v.revision FROM release_due d JOIN versions v ON v.id = d.version JOIN files f ON f.id = v.file "
                                "WHERE (? OR d.user = ?) AND f.deleted = 0 ORDER BY v.id", static_cast<Id>(isShared), user);
    while (rows.Next()) {
        due.push_back({rows.Number(0), impl_->File(rows.Number(0)).path, rows.Int(1), rows.Text(2)});
    }
    return due;
}

void Vault::StoreReleaseFiles(const User& by, Id file, const ReleaseSet& set, bool again) {
    Need(by, Role::Approver);
    const FileInfo f = impl_->LiveFile(file);
    const Id row = impl_->VersionRow(file, set.version);
    auto version = impl_->db.Query("SELECT released FROM versions WHERE id = ?", row);
    if (!version.Next() || version.Int(0) == 0) {
        throw VaultError("Version " + std::to_string(set.version) + " of " + f.path + " was not released.");
    }
    if (!again && !impl_->db.Query("SELECT 1 FROM release_due WHERE version = ?", row).Next()) {
        return; // Another device was faster.
    }
    if (set.files.size() > kMostFiles || set.problem.size() > 2000) {
        throw VaultError("These are too many files for one release.");
    }
    Transaction all(impl_->db);
    impl_->db.Run("DELETE FROM release_due WHERE version = ?", row);
    impl_->db.Run("DELETE FROM release_files WHERE version = ?", row);
    impl_->db.Run("INSERT OR REPLACE INTO release_sets (version, time, author, problem) VALUES (?, ?, ?, ?)", row, impl_->Clock(), by.name, set.problem);
    std::string names;
    for (const auto& made : set.files) {
        if (const auto problem = NameProblem(made.name)) {
            throw VaultError(*problem);
        }
        std::error_code failed;
        const auto remote = FindRemote(made.content);
        const auto size = remote ? remote->size : static_cast<std::int64_t>(fs::file_size(ContentPath(made.content), failed));
        if (failed) {
            throw VaultError("The contents of a file did not arrive. Try again.");
        }
        impl_->db.Run("INSERT OR REPLACE INTO release_files (version, name, content, size) VALUES (?, ?, ?, ?)", row, made.name, made.content, size);
        if (names.size() < 1000) {
            names += (names.empty() ? "" : ", ") + made.name;
        }
    }
    impl_->Log(file, by, "Made files for production", "Version " + std::to_string(set.version) + (names.empty() ? "" : ": " + names) +
                                                          (set.problem.empty() ? "" : ". " + set.problem));
    all.Commit();
}

} // namespace spark3d::services::pdm
