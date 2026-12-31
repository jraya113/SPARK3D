#include "mail_notices.hpp"

#include "command_rights.hpp"
#include "wire.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QSaveFile>

#include <algorithm>
#include <iterator>
#include <utility>

namespace spark3d::services::pdm {

using json = nlohmann::json;

namespace {

constexpr const char* kFile = "mail.json";
constexpr std::int64_t kPause = 10 * 60; // Seconds until the next try
constexpr qsizetype kLongestComment = 500;

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString ToDo(const Task& task) {
    switch (task.kind) {
    case Task::Kind::ApproveOrder: return QStringLiteral("Approve change order %1: %2").arg(task.order).arg(Q(task.name));
    case Task::Kind::ReleaseOrder: return QStringLiteral("Release change order %1: %2").arg(task.order).arg(Q(task.name));
    case Task::Kind::ReworkOrder: return QStringLiteral("Change order %1 came back: %2").arg(task.order).arg(Q(task.name));
    case Task::Kind::ApproveFile: return QStringLiteral("Approve %1").arg(Q(task.name));
    case Task::Kind::AnswerNote: return QStringLiteral("Answer the comment on %1").arg(Q(task.name));
    }
    return {};
}

/// Says nothing about the task, but no other one has the same.
std::string MarkOf(const Task& task) {
    const json all{static_cast<int>(task.kind), task.order, task.file, task.by, task.since, task.text};
    const auto text = all.dump(-1, ' ', false, json::error_handler_t::replace);
    return QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().left(24).toStdString();
}

} // namespace

MailNotices::MailNotices(Vault& vault, const std::filesystem::path& folder, QObject* parent)
    : QObject(parent), vault_(vault), file_(QString::fromStdU16String((folder / kFile).u16string())), sender_(this) {
    QFile file(file_);
    if (!file.open(QIODevice::ReadOnly)) {
        return; // Nobody has asked for mail yet.
    }
    const QByteArray text = file.readAll();
    try {
        const json saved = json::parse(text.constBegin(), text.constEnd());
        account_ = saved.value("account", MailAccount{});
        for (const auto& [user, reader] : saved.at("users").items()) {
            readers_[user] = {reader.value("address", std::string()), reader.value("told", std::set<std::string>{})};
        }
    } catch (const json::exception&) {
        account_ = {};
        readers_.clear();
        problem_ = tr("The settings for e-mail were damaged. Enter them again.");
    }
}

std::optional<json> MailNotices::Run(const Vault::User& user, const std::string& command, const json& request) {
    if (command == "mail") {
        return json(StateFor(user));
    }
    if (command == "set-mail-address") {
        SetAddress(user, request.value("address", std::string()));
    } else if (command == "set-mail-account") {
        SetAccount(user, request.value("account", MailAccount{}));
    } else if (command == "test-mail") {
        Test(user);
    } else {
        return std::nullopt;
    }
    return json::object();
}

MailState MailNotices::StateFor(const Vault::User& user) const {
    MailState state;
    state.isOn = account_.isOn;
    if (const auto reader = readers_.find(user.name); reader != readers_.end()) {
        state.address = reader->second.address;
    }
    if (user.role == Role::Administrator) {
        state.account = account_;
        state.account.password.clear();
        state.hasPassword = !account_.password.empty();
        state.isSending = sender_.IsBusy() || !letters_.empty();
        state.problem = problem_.toStdString();
        state.lastSent = lastSent_;
    }
    return state;
}

std::vector<Task> MailNotices::TasksOf(const Vault::User& user) {
    const auto answer = RunWithRights(vault_, user, "tasks", json::object()); // Not about files that the user may not see
    return answer ? answer->get<std::vector<Task>>() : std::vector<Task>{};
}

void MailNotices::SetAddress(const Vault::User& user, const std::string& address) {
    if (address.empty()) {
        readers_.erase(user.name);
    } else if (!IsMailAddress(address)) {
        throw VaultError("Enter an e-mail address such as anna@example.com.");
    } else {
        Reader reader{address, {}};
        for (const auto& task : TasksOf(user)) { // The user sees these in the program right now.
            reader.told.insert(MarkOf(task));
        }
        readers_[user.name] = std::move(reader);
    }
    std::erase_if(letters_, [&user](const Letter& letter) { return letter.user == user.name; });
    Store();
}

void MailNotices::SetAccount(const Vault::User& user, MailAccount account) {
    if (user.role != Role::Administrator) {
        throw VaultError("Only an administrator can change how the server sends e-mail.");
    }
    if (account.password.empty() && !account.user.empty() && !account_.password.empty()) {
        // Otherwise the known password could be sent to a server of somebody else.
        if (account.host != account_.host || account.port != account_.port || account.user != account_.user) {
            throw VaultError("Enter the password again, because the mail server or the user name is another one now.");
        }
        account.password = account_.password;
    }
    if (account.isOn) {
        if (const auto problem = AccountProblem(account)) {
            throw VaultError(*problem);
        }
    }
    if (account == account_) {
        return;
    }
    const bool starts = account.isOn && !account_.isOn;
    account_ = std::move(account);
    problem_.clear();
    waitUntil_ = 0;
    letters_.clear();
    if (starts) { // What waits already is no news.
        for (auto& [name, reader] : readers_) {
            if (const auto known = vault_.FindUser(name)) {
                for (const auto& task : TasksOf(*known)) {
                    reader.told.insert(MarkOf(task));
                }
            }
        }
    }
    Store();
    vault_.Record(user, "Changed how the server sends e-mail", account_.isOn ? "From " + account_.sender + " by " + account_.host : "It sends none");
}

void MailNotices::Test(const Vault::User& user) {
    if (user.role != Role::Administrator) {
        throw VaultError("Only an administrator can send a test.");
    }
    const auto reader = readers_.find(user.name);
    if (!account_.isOn || reader == readers_.end()) {
        throw VaultError("Turn e-mail on and enter your own address first.");
    }
    problem_.clear();
    waitUntil_ = 0;
    letters_.push_back({{reader->second.address, QStringLiteral("Spark Vault: test"),
                         QStringLiteral("The vault \"%1\" can send e-mail now.\n").arg(Q(vault_.Name()))}, {}, {}});
    SendNext();
}

Mail MailNotices::MailAbout(const std::vector<Task>& tasks, const std::string& to) const {
    const bool isOne = tasks.size() == 1;
    Mail mail{to, isOne ? QStringLiteral("Spark Vault: something waits for you") : QStringLiteral("Spark Vault: %1 things wait for you").arg(tasks.size()), {}};
    if (!account_.isBrief) {
        if (isOne) {
            mail.subject = QStringLiteral("Spark Vault: ") + ToDo(tasks.front());
        }
        mail.text = QStringLiteral("In the vault \"%1\":\n\n").arg(Q(vault_.Name()));
        for (const auto& task : tasks) {
            mail.text += QStringLiteral("- %1\n  From %2\n").arg(ToDo(task), Q(task.by));
            if (!task.text.empty()) {
                mail.text += QStringLiteral("  \"%1\"\n").arg(Q(task.text).simplified().left(kLongestComment));
            }
        }
        mail.text += QLatin1Char('\n');
    }
    mail.text += QStringLiteral("Open the Spark Vault tab and click Waiting for You.\n\n"
                                "To end these messages, click E-Mail Notices there and delete your address.\n");
    return mail;
}

void MailNotices::Look() {
    if (!account_.isOn || !letters_.empty() || sender_.IsBusy() || QDateTime::currentSecsSinceEpoch() < waitUntil_) {
        return;
    }
    waitUntil_ = 0;
    bool isLess = false;
    for (auto& [name, reader] : readers_) {
        const auto user = vault_.FindUser(name);
        if (!user) {
            continue; // Someone who can no longer sign in
        }
        std::vector<Task> fresh;
        std::set<std::string> now;
        for (auto& task : TasksOf(*user)) {
            const auto mark = MarkOf(task);
            now.insert(mark);
            if (!reader.told.contains(mark)) {
                fresh.push_back(std::move(task));
            }
        }
        isLess = std::erase_if(reader.told, [&now](const auto& mark) { return !now.contains(mark); }) > 0 || isLess;
        if (!fresh.empty()) {
            letters_.push_back({MailAbout(fresh, reader.address), name, std::move(now)});
        }
    }
    if (isLess) {
        Store();
    }
    if (!letters_.empty()) {
        problem_.clear(); // What went wrong before counts no longer.
    }
    SendNext();
}

void MailNotices::SendNext() {
    if (letters_.empty() || sender_.IsBusy()) {
        return;
    }
    Letter letter = std::move(letters_.front());
    letters_.pop_front();
    const Mail mail = letter.mail;
    sender_.Send(account_, mail, [this, letter = std::move(letter)](const MailSender::Result& result) { Take(letter, result); });
}

void MailNotices::Take(const Letter& letter, const MailSender::Result& result) {
    if (!result.problem.isEmpty()) {
        problem_ = result.problem;
        qWarning("An e-mail could not be sent: %s", qPrintable(problem_));
        if (!result.isForGood) {
            waitUntil_ = QDateTime::currentSecsSinceEpoch() + kPause;
        }
        if (!result.isAboutAddress) {
            letters_.clear(); // They are written anew at the next try, with what has come until then.
            return;
        }
    } else {
        lastSent_ = QDateTime::currentSecsSinceEpoch();
    }
    const auto reader = readers_.find(letter.user);
    if ((result.problem.isEmpty() || result.isForGood) && reader != readers_.end() && reader->second.address == letter.mail.to) {
        reader->second.told = letter.told;
        try {
            Store();
        } catch (const VaultError& failed) {
            qWarning("%s", failed.what()); // After a restart, the same message could go out again.
        }
    }
    SendNext();
}

void MailNotices::Store() const {
    json users = json::object();
    for (const auto& [name, reader] : readers_) {
        users[name] = {{"address", reader.address}, {"told", reader.told}};
    }
    const QByteArray text = QByteArray::fromStdString(json{{"account", account_}, {"users", users}}.dump(1, ' ', false, json::error_handler_t::replace));
    QSaveFile file(file_);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) || file.write(text) != text.size() ||
        !file.commit()) {
        throw VaultError("The server could not store the settings for e-mail: " + file.errorString().toStdString());
    }
}

} // namespace spark3d::services::pdm
