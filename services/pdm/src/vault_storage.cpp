// Finds damaged and missing contents, and deletes those that nobody needs.
#include "content_hash.hpp"
#include "vault_impl.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

namespace {

constexpr std::int64_t kMonth = 30LL * 24 * 60 * 60;
constexpr const char* kSetAside = "damaged"; // The folder for damaged contents

enum Problem { kGood, kMissing, kDamaged };

bool IsUnusedFor(const fs::path& file, std::chrono::hours time) {
    std::error_code failed;
    const auto written = fs::last_write_time(file, failed);
    return !failed && fs::file_time_type::clock::now() - written > time;
}

/// Uploads that nothing needs and that are old enough. The first check-in after an upload can take a while.
std::vector<fs::path> UnusedFiles(const fs::path& contents, const std::vector<Vault::NeededContent>& needed) {
    std::set<std::string> names;
    for (const auto& content : needed) {
        names.insert(content.content);
    }
    std::vector<fs::path> unused;
    std::error_code failed;
    for (const auto& file : fs::recursive_directory_iterator(contents, failed)) {
        std::error_code unknown;
        const std::string name = file.path().filename().string();
        if (file.is_regular_file(unknown) && name.size() == 64 && !names.contains(name) && IsUnusedFor(file.path(), std::chrono::days(kDaysUnused))) {
            unused.push_back(file.path());
        }
    }
    return unused;
}

} // namespace

std::vector<Vault::NeededContent> Vault::NeededContents() const {
    std::vector<NeededContent> needed;
    std::set<std::string> known;
    auto rows = impl_->db.Query("SELECT v.content, v.file, MAX(v.number), v.size, COALESCE(r.id, '') FROM versions v "
                                "LEFT JOIN remote_contents r ON r.content = v.content GROUP BY v.content ORDER BY v.content");
    while (rows.Next()) {
        known.insert(rows.Text(0));
        needed.push_back({rows.Text(0), rows.Number(1), rows.Int(2), rows.Number(3), rows.Text(4)});
    }
    auto made = impl_->db.Query("SELECT m.content, v.file, v.number, m.size, COALESCE(r.id, '') FROM release_files m JOIN versions v ON v.id = m.version "
                                "LEFT JOIN remote_contents r ON r.content = m.content ORDER BY m.content");
    while (made.Next()) {
        if (known.insert(made.Text(0)).second) {
            needed.push_back({made.Text(0), made.Number(1), made.Int(2), made.Number(3), made.Text(4)});
        }
    }
    for (auto views = impl_->db.Query("SELECT content, size FROM shared_views"); views.Next();) {
        if (known.insert(views.Text(0)).second) {
            needed.push_back({views.Text(0), 0, 0, views.Number(1), {}});
        }
    }
    return needed;
}

StorageProblem Vault::ProblemWith(const NeededContent& content, bool isMissing) const {
    return {content.content, content.file == 0 ? "A shared view" : impl_->File(content.file).path, content.version, content.size, isMissing};
}

StorageReport Vault::Storage() const {
    StorageReport report;
    std::map<std::string, std::pair<std::int64_t, int>> checks;
    for (auto rows = impl_->db.Query("SELECT content, time, problem FROM content_checks"); rows.Next();) {
        checks[rows.Text(0)] = {rows.Number(1), rows.Int(2)};
    }
    const auto needed = NeededContents();
    for (const auto& content : needed) {
        ++report.files;
        report.bytes += content.size;
        const auto check = checks.find(content.content);
        const auto [time, problem] = check == checks.end() ? std::pair<std::int64_t, int>{0, kGood} : check->second;
        report.unchecked += time < Now() - kMonth ? 1 : 0;
        report.lastCheck = std::max(report.lastCheck, time);
        if (problem != kGood) {
            report.problems.push_back(ProblemWith(content, problem == kMissing));
        }
    }
    for (const auto& file : UnusedFiles(folder_ / "contents", needed)) {
        std::error_code failed;
        const auto size = fs::file_size(file, failed);
        ++report.unused;
        report.unusedBytes += failed ? 0 : static_cast<std::int64_t>(size);
    }
    return report;
}

StorageStep Vault::CheckContents(const User& by, std::int64_t since, std::int64_t mostBytes) {
    Need(by, Role::Administrator);
    if (since <= 0) {
        // After all earlier checks, also when the clock was set back since then. Otherwise they would count for this one.
        auto newest = impl_->db.Query("SELECT COALESCE(MAX(time), 0) FROM content_checks");
        since = newest.Next() ? std::max(Now(), newest.Number(0) + 1) : Now();
    }
    std::set<std::string> done;
    for (auto rows = impl_->db.Query("SELECT content FROM content_checks WHERE time >= ?", since); rows.Next();) {
        done.insert(rows.Text(0));
    }
    StorageStep step{since, 0, 0};
    std::int64_t read = 0;
    for (const auto& content : NeededContents()) {
        ++step.all;
        if (done.contains(content.content)) {
            ++step.done;
            continue;
        }
        if (read >= mostBytes) {
            continue;
        }
        const fs::path file = ContentPath(content.content);
        std::error_code failed;
        int problem = kGood;
        if (!fs::is_regular_file(file, failed)) {
            problem = fs::exists(folder_ / kSetAside / content.content, failed) ? kDamaged : kMissing;
        } else if (TryHashOf(file) == content.content) {
            problem = kGood;
        } else if (const auto hash = TryHashOf(file); !hash) { // Read twice, so that one wrong answer of a disk does not count.
            problem = kDamaged; // It stays, because another program may only hold it now. A repair replaces it.
        } else if (*hash != content.content) {
            problem = kDamaged;
            fs::create_directories(folder_ / kSetAside, failed);
            fs::rename(file, folder_ / kSetAside / content.content, failed);
            if (failed) {
                throw VaultError("The damaged contents of " + ProblemWith(content, false).path + " could not be set aside: " + failed.message());
            }
        }
        const bool isNew = problem != kGood &&
                           !impl_->db.Query("SELECT 1 FROM content_checks WHERE content = ? AND problem != 0", content.content).Next();
        impl_->db.Run("INSERT OR REPLACE INTO content_checks (content, time, problem) VALUES (?, ?, ?)", content.content, std::max(Now(), since),
                      static_cast<Id>(problem));
        if (isNew) {
            impl_->Log(0, by, problem == kMissing ? "Found missing contents" : "Found damaged contents",
                       ProblemWith(content, false).path + ", version " + std::to_string(content.version));
        }
        read += content.size;
        ++step.done;
    }
    return step;
}

Cleaned Vault::CleanUp(const User& by) {
    Need(by, Role::Administrator);
    Cleaned cleaned;
    for (const auto& file : UnusedFiles(folder_ / "contents", NeededContents())) {
        std::error_code failed;
        const auto size = fs::file_size(file, failed);
        if (!failed && fs::remove(file, failed) && !failed) { // Windows keeps a file that someone reads now.
            ++cleaned.files;
            cleaned.bytes += static_cast<std::int64_t>(size);
            const std::string content = file.filename().string();
            impl_->db.Run("DELETE FROM content_checks WHERE content = ?", content);
            impl_->db.Run("DELETE FROM shapes WHERE content = ?", content);
            impl_->db.Run("DELETE FROM pictures WHERE content = ?", content);
        }
    }
    if (cleaned.files > 0) {
        impl_->Log(0, by, "Deleted unused uploads", std::to_string(cleaned.files));
    }
    return cleaned;
}

void Vault::KeepContent(const std::string& hash) {
    std::error_code failed;
    if (const auto file = ContentPath(hash); IsUnusedFor(file, std::chrono::hours(1))) {
        fs::last_write_time(file, fs::file_time_type::clock::now(), failed);
    }
}

void Vault::Impl::Repaired(const std::string& content, const fs::path& folder) {
    if (!db.Query("SELECT 1 FROM content_checks WHERE content = ? AND problem != 0", content).Next()) {
        return;
    }
    db.Run("UPDATE content_checks SET problem = 0, time = ? WHERE content = ?", Now(), content);
    std::error_code failed;
    fs::remove(folder / kSetAside / content, failed);
}

void Vault::LogRepair(const User& by, const std::vector<std::string>& contents) {
    Need(by, Role::Editor);
    if (!contents.empty()) {
        impl_->Log(0, by, "Repaired contents", std::to_string(contents.size()));
    }
}

void Vault::GiveUp(const User& by, const std::vector<std::string>& ids) {
    Need(by, Role::Administrator);
    Transaction all(impl_->db);
    for (const auto& id : ids) {
        if (impl_->db.Query("SELECT 1 FROM remote_contents r WHERE r.id = ? AND (EXISTS (SELECT 1 FROM versions v WHERE v.content = r.content) "
                             "OR EXISTS (SELECT 1 FROM release_files m WHERE m.content = r.content))", id).Next()) {
            throw VaultError("The vault needs one of these files now.");
        }
        impl_->db.Run("DELETE FROM remote_contents WHERE id = ?", id);
        impl_->db.Run("INSERT OR IGNORE INTO given_up (id) VALUES (?)", id);
    }
    if (!ids.empty()) {
        impl_->Log(0, by, "Deleted unused uploads", std::to_string(ids.size()));
    }
    all.Commit();
}

bool Vault::IsGivenUp(const std::string& id) const {
    return impl_->db.Query("SELECT 1 FROM given_up WHERE id = ?", id).Next();
}

} // namespace spark3d::services::pdm
