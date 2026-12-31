#include "vault_impl.hpp"

#include <QString>

#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

// --- Views that open in a web browser -----------------------------------------------------------

namespace {

constexpr std::int64_t kMostViewSize = 256LL * 1024 * 1024; // More than a web browser shows well
constexpr int kMostComments = 1000;                         // Of one view
constexpr std::size_t kMostCommentSize = 4 * 1024 * 1024;   // Of all of them, because each visitor gets them again and again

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
            impl_->db.Query("SELECT 1 FROM shared_views WHERE content = ? UNION SELECT 1 FROM versions WHERE content = ? "
                             "UNION SELECT 1 FROM release_files WHERE content = ?", content, content, content).Next();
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

} // namespace spark3d::services::pdm
