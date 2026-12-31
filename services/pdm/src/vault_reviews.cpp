// Comments on versions, the rules for reviews, and what waits for whom.
#include "vault_impl.hpp"

#include <QString>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kNoteColumns = "SELECT n.id, v.file, v.number, n.author, n.time, n.text, n.marks, n.done_by, n.done_at "
                                     "FROM notes n JOIN versions v ON v.id = n.version ";

/// The first line, for the history
std::string Short(const std::string& text) {
    const QString line = QString::fromStdString(text).section(QLatin1Char('\n'), 0, 0);
    return (line.size() > 100 ? line.left(100) + QStringLiteral("...") : line).toStdString();
}

} // namespace

std::string Vault::Impl::NoSecondPerson(const User& by, const std::vector<FileInfo>& files) const {
    if (!Settings().reviews.secondPerson) {
        return {};
    }
    const auto own = std::ranges::find(files, by.name, &FileInfo::changedBy);
    return own == files.end() ? std::string() : "You made version " + std::to_string(own->version) + " of " + own->path + ". In this vault, someone else has to approve it.";
}

std::string Vault::Impl::MayNotApprove(const User& by, const ChangeOrder& order) const {
    if (!Settings().reviews.secondPerson) {
        return {};
    }
    std::string sender;
    for (const auto& line : RecordOf(order.id)) {
        if (line.action == "Changed to " + NameOf(OrderState::InReview)) {
            sender = line.user;
        }
    }
    if (by.name == order.author || by.name == sender) {
        return "You " + std::string(by.name == order.author ? "started" : "sent") + " change order " + std::to_string(order.id) +
               (by.name == order.author ? "" : " to review") + ". In this vault, someone else has to approve it.";
    }
    std::vector<FileInfo> files;
    for (const auto& item : OrderFiles(order)) {
        if (item.action == OrderAction::Release) {
            files.push_back(File(item.file));
        }
    }
    return NoSecondPerson(by, files);
}

void Vault::Impl::NeedNotesDone(const std::vector<Id>& files) const {
    if (!Settings().reviews.notesDone) {
        return;
    }
    for (const Id file : files) {
        if (db.Query("SELECT 1 FROM notes n JOIN versions v ON v.id = n.version WHERE v.file = ? AND n.done_by = ''", file).Next()) {
            throw VaultError(File(file).path + " has open comments. In this vault, they have to be done before the release.");
        }
    }
}

std::vector<Note> Vault::Impl::ReadNotes(Statement rows) const {
    std::vector<Note> notes;
    while (rows.Next()) {
        notes.push_back({rows.Number(0), rows.Number(1), File(rows.Number(1)).path, rows.Int(2), rows.Text(3), rows.Number(4), rows.Text(5), rows.Text(6), rows.Text(7),
                         rows.Number(8)});
    }
    return notes;
}

std::vector<Note> Vault::Notes(const std::vector<Id>& files) const {
    std::vector<Note> notes;
    for (const Id file : files) {
        std::ranges::move(impl_->ReadNotes(impl_->db.Query(std::string(kNoteColumns) + "WHERE v.file = ? ORDER BY n.id", file)), std::back_inserter(notes));
    }
    return notes;
}

Id Vault::AddNote(const User& by, Id file, int version, const std::string& text, const std::string& marks) {
    const FileInfo f = impl_->LiveFile(file);
    if (text.empty() && marks.empty()) {
        throw VaultError("Write a comment first.");
    }
    if (text.size() > kLongestNote) {
        throw VaultError("The comment is too long.");
    }
    if (marks.size() > kLargestMarks || (!marks.empty() && !nlohmann::json::accept(marks))) {
        throw VaultError("What was drawn cannot be stored. Draw less.");
    }
    const Id row = impl_->VersionRow(file, version);
    Transaction all(impl_->db);
    impl_->db.Run("INSERT INTO notes (version, author, time, text, marks) VALUES (?, ?, ?, ?, ?)", row, by.name, impl_->Clock(), text, marks);
    const Id note = impl_->db.LastId();
    impl_->Log(file, by, "Wrote a comment", "Version " + std::to_string(version) + (text.empty() ? "" : ": " + Short(text)));
    all.Commit();
    return note;
}

void Vault::FinishNote(const User& by, Id note, bool done) {
    const auto notes = impl_->ReadNotes(impl_->db.Query(std::string(kNoteColumns) + "WHERE n.id = ?", note));
    if (notes.empty()) {
        throw VaultError("This comment does not exist.");
    }
    const Note& found = notes.front();
    if (found.author != by.name) {
        Need(by, Role::Editor);
    }
    if (found.doneBy.empty() != done) {
        return; // Someone else was faster.
    }
    Transaction all(impl_->db);
    impl_->db.Run("UPDATE notes SET done_by = ?, done_at = ? WHERE id = ?", done ? by.name : std::string(), done ? impl_->Clock() : 0, note);
    impl_->Log(found.file, by, done ? "Marked a comment as done" : "Opened a comment again",
               "Version " + std::to_string(found.version) + (found.text.empty() ? "" : ": " + Short(found.text)));
    all.Commit();
}

void Vault::Impl::OrderTasks(const User& user, std::vector<Task>& tasks) const {
    auto rows = db.Query("SELECT id FROM change_orders WHERE state <= ? ORDER BY id", static_cast<Id>(OrderState::Approved));
    while (rows.Next()) {
        const auto order = Order(rows.Number(0));
        const auto record = RecordOf(order.id);
        const auto moved = std::ranges::find_if(record.rbegin(), record.rend(), [](const AuditRecord& line) { return line.action.starts_with("Changed to "); });
        if (moved == record.rend()) {
            continue; // A new draft
        }
        Task task{Task::Kind::ApproveOrder, order.id, 0, order.title, moved->user, moved->time, moved->reason};
        if (order.state == OrderState::Draft) {
            if (order.author != user.name) {
                continue;
            }
            task.kind = Task::Kind::ReworkOrder;
        } else if (order.state == OrderState::Approved) {
            task.kind = Task::Kind::ReleaseOrder;
        } else if (!MayNotApprove(user, order).empty()) {
            continue;
        }
        if (task.kind == Task::Kind::ReworkOrder || user.role >= Role::Approver) {
            tasks.push_back(std::move(task));
        }
    }
}

std::vector<Task> Vault::TasksOf(const User& user) const {
    std::vector<Task> tasks;
    impl_->OrderTasks(user, tasks);
    if (user.role >= Role::Approver) {
        for (const auto& f : impl_->Read(impl_->db.Query(std::string(kFileColumns) + "WHERE f.deleted = 0 AND f.state = ? AND f.id NOT IN (SELECT i.file FROM order_files i "
                                                             "JOIN change_orders o ON o.id = i.change_order WHERE o.state < ?)",
                                                         static_cast<Id>(State::InReview), static_cast<Id>(OrderState::Released)))) {
            if (!impl_->NoSecondPerson(user, {f}).empty()) {
                continue;
            }
            auto sent = impl_->db.Query("SELECT user, time FROM events WHERE file = ? AND action = ? ORDER BY id DESC LIMIT 1", f.id, "Changed to " + NameOf(State::InReview));
            const bool isKnown = sent.Next();
            tasks.push_back({Task::Kind::ApproveFile, 0, f.id, f.path, isKnown ? sent.Text(0) : f.changedBy, isKnown ? sent.Number(1) : f.changedAt, f.comment});
        }
    }
    // Whoever made the latest version answers what others wrote about the file.
    for (auto& note : impl_->ReadNotes(impl_->db.Query(std::string(kNoteColumns) + "JOIN files f ON f.id = v.file JOIN versions l ON l.file = f.id AND l.number = f.version "
                                                           "WHERE n.done_by = '' AND f.deleted = 0 AND l.author = ? AND n.author != ? ORDER BY n.id", user.name, user.name))) {
        tasks.push_back({Task::Kind::AnswerNote, 0, note.file, std::move(note.path), std::move(note.author), note.time, std::move(note.text)});
    }
    std::ranges::stable_sort(tasks, [](const Task& a, const Task& b) { return a.since > b.since; });
    return tasks;
}

} // namespace spark3d::services::pdm
