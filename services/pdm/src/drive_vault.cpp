#include "spark3d/services/pdm/drive_vault.hpp"

#include "commands.hpp"
#include "drive_storage.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "wire.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QLockFile>
#include <QThread>
#include <QUuid>

#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

namespace spark3d::services::pdm {

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

constexpr int kFormat = 9;          // The newest that this version reads. Each entry has the number of the rules that it needs, see kRules
static_assert(kFormat == kRules);
constexpr int kFirstFormat = 6;     // Of a new vault
constexpr const char* kVaultFormat = "1"; // On the folder, so that all versions of SPARK3D find it
constexpr int kFreshMs = 2000;      // Lists this young are not compared with Google Drive again.
constexpr int kBehind = 5;          // After so many new entries, the others are looked up and read several at a time.
constexpr std::size_t kAhead = 64;  // Entries
constexpr int kChangeTries = 20;    // Each time another device was faster.
constexpr const char* kVaultLabel = "spark3dVault";
constexpr const char* kFirstLabel = "first";
constexpr const char* kKindLabel = "spark3d";
constexpr const char* kDamaged = "The vault in Google Drive is damaged: ";

std::string NewNonce() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

std::string NameOfEntry(std::int64_t number) {
    char text[40];
    std::snprintf(text, sizeof(text), "%08lld.json", static_cast<long long>(number));
    return text;
}

template <typename T>
T Get(const json& object, const char* name) {
    try {
        return object.at(name).get<T>();
    } catch (const json::exception&) {
        throw VaultError(std::string(kDamaged) + "an entry cannot be read.");
    }
}

QString NameOfFile(const fs::path& path) {
    return QString::fromStdU16String(path.u16string());
}

} // namespace

struct DriveVault::Entry {
    int format = kFirstFormat;
    std::int64_t number = 0;
    std::string next;
    std::string nonce;
    std::int64_t time = 0;
    std::string user;
    std::string computer;
    std::string command;
    json request = json::object();
    std::map<std::string, Vault::RemoteContent> contents;
    std::int64_t last = 0;

    [[nodiscard]] std::string Text() const {
        json stored = json::object();
        for (const auto& [hash, content] : contents) {
            stored[hash] = {{"id", content.id}, {"size", content.size}};
        }
        return json{{"format", format}, {"number", number},   {"next", next},       {"nonce", nonce},     {"time", time}, {"user", user},
                    {"computer", computer}, {"command", command}, {"request", request}, {"contents", stored}, {"last", last}}
            .dump();
    }

    static Entry Read(const std::string& text) {
        const json read = json::parse(text, nullptr, false);
        if (Get<int>(read, "format") > kFormat) {
            throw VaultError("A newer version of Spark Designer changed this vault. Update Spark Designer on this device.");
        }
        Entry entry{Get<int>(read, "format"),          Get<std::int64_t>(read, "number"), Get<std::string>(read, "next"),     Get<std::string>(read, "nonce"),
                    Get<std::int64_t>(read, "time"),   Get<std::string>(read, "user"),     Get<std::string>(read, "computer"),
                    Get<std::string>(read, "command"), Get<json>(read, "request"),         {},
                    Get<std::int64_t>(read, "last")};
        const auto contents = Get<std::map<std::string, json>>(read, "contents");
        for (const auto& [hash, content] : contents) {
            entry.contents[hash] = {Get<std::string>(content, "id"), Get<std::int64_t>(content, "size")};
        }
        return entry;
    }
};

struct DriveVault::Copy {
    std::unique_ptr<QLockFile> lock; // Held while this program uses the folder
    fs::path folder;
    std::unique_ptr<Vault> vault;
    bool isFresh = false; // Made from the first entry on
    QElapsedTimer read;   // Since Google Drive was asked
    std::map<std::string, Vault::RemoteContent> sent; // Contents that no entry names yet
    std::deque<std::string> ids; // For entries to come
};

std::vector<DriveVault::Found> DriveVault::List(GoogleDrive& drive) {
    std::vector<Found> vaults;
    for (const auto& item : drive.Find(kVaultLabel, kVaultFormat, {})) {
        const auto first = item.labels.find(kFirstLabel);
        if (first != item.labels.end()) {
            vaults.push_back({item.id, item.name, item.created, first->second});
        }
    }
    // A lost answer can leave a second, empty folder for the same vault. All devices take the older one.
    std::ranges::sort(vaults, [](const auto& a, const auto& b) { return std::tie(a.created, a.id) < std::tie(b.created, b.id); });
    std::set<std::string> known;
    std::erase_if(vaults, [&known](const auto& vault) { return !known.insert(vault.first).second; });
    std::ranges::sort(vaults, {}, &Found::name);
    return vaults;
}

DriveVault::Found DriveVault::Make(GoogleDrive& drive, const std::string& name) {
    if (const auto problem = NameProblem(name)) { // Each device names a folder after the vault.
        throw VaultError(*problem);
    }
    const auto ids = drive.NewIds(2);
    if (ids.size() < 2) {
        throw VaultError("The answer of Google Drive cannot be read.", VaultError::Kind::Connection);
    }
    Entry entry;
    entry.number = 1;
    entry.next = ids[1];
    entry.nonce = NewNonce();
    entry.time = QDateTime::currentSecsSinceEpoch();
    entry.command = "create";
    entry.request = {{"name", name}, {"id", NewNonce()}};
    const std::string folder = drive.MakeFolder(name, {{kVaultLabel, kVaultFormat}, {kFirstLabel, ids[0]}});
    try {
        // False means that an answer was lost and the entry is there: nobody else knows this ID.
        static_cast<void>(drive.Make(ids[0], folder, NameOfEntry(1), {{kKindLabel, "entry"}}, entry.Text()));
    } catch (const VaultError&) {
        try {
            drive.Bin(folder);
        } catch (const VaultError&) {
            // The empty folder stays.
        }
        throw;
    }
    for (const auto& vault : List(drive)) {
        if (vault.first == ids[0]) {
            return vault;
        }
    }
    return {folder, name, {}, ids[0]};
}

DriveVault::DriveVault(std::unique_ptr<GoogleDrive> drive, Found vault, fs::path copies, std::string computer)
    : drive_(std::move(drive)), vault_(std::move(vault)), copies_(std::move(copies)), computer_(std::move(computer)) {}

DriveVault::~DriveVault() = default;

void DriveVault::SetCancelled(bool cancelled) noexcept {
    drive_->SetCancelled(cancelled);
}

void DriveVault::OpenCopy(bool fresh) {
    if (!copy_) {
        auto copy = std::make_unique<Copy>();
        std::error_code failed;
        fs::create_directories(copies_, failed);
        // Two programs on one device each need a copy of their own.
        for (int i = 1; !copy->lock && i <= 20; ++i) {
            const fs::path folder = copies_ / (vault_.id + "-" + std::to_string(i));
            auto lock = std::make_unique<QLockFile>(NameOfFile(folder) + QStringLiteral(".lock"));
            lock->setStaleLockTime(0); // A crashed program is still noticed.
            if (lock->tryLock(0)) {
                copy->lock = std::move(lock);
                copy->folder = folder;
            }
        }
        if (!copy->lock) {
            throw VaultError("The folder for the lists of the vault cannot be written: " + NameOfFile(copies_).toStdString());
        }
        copy_ = std::move(copy);
    }
    copy_->vault.reset();
    copy_->read.invalidate();
    if (!fresh && Vault::IsVault(copy_->folder)) {
        try {
            copy_->vault = std::make_unique<Vault>(copy_->folder);
            copy_->isFresh = false;
            if (copy_->vault->At().number > 0) {
                return;
            }
        } catch (const VaultError&) {
            // It is made again from the entries.
        }
        copy_->vault.reset();
    }
    const auto text = drive_->Read({vault_.first}).front();
    if (!text) {
        throw VaultError("The vault " + vault_.name + " in Google Drive has no first entry. It was not made to the end, or someone deleted files from it.");
    }
    const Entry entry = Entry::Read(*text);
    if (entry.command != "create" || entry.number != 1) {
        throw VaultError(std::string(kDamaged) + "its first entry is another one.");
    }
    std::error_code failed;
    fs::remove_all(copy_->folder, failed);
    Vault::CreateReplica(copy_->folder, Get<std::string>(entry.request, "name"), Get<std::string>(entry.request, "id"), {1, entry.next});
    copy_->vault = std::make_unique<Vault>(copy_->folder);
    copy_->isFresh = true;
}

json DriveVault::Apply(const Entry& entry) {
    struct Clock {
        Vault& vault;
        ~Clock() {
            vault.SetTime(0);
            vault.SetRules(kRules);
        }
    };
    Vault& vault = *copy_->vault;
    const Clock clock{vault};
    vault.SetTime(entry.time);
    vault.SetRules(entry.format); // What a command did in its time, it does again.
    for (const auto& [hash, content] : entry.contents) {
        entry.command == "replace-contents" ? vault.ReplaceRemote(hash, content) : vault.AddRemote(hash, content);
    }
    if (!IsChange(entry.command)) {
        throw VaultError("A newer version of Spark Designer changed this vault. Update Spark Designer on this device.");
    }
    // Whoever may open the Google Drive may do everything.
    auto answer = RunCommand(vault, {entry.user, Role::Administrator}, entry.command, entry.request);
    vault.MoveTo({entry.number, entry.next});
    return answer ? std::move(*answer) : json::object();
}

void DriveVault::Follow() {
    if (!copy_ || !copy_->vault) {
        OpenCopy(false);
    }
    if (copy_->read.isValid() && copy_->read.elapsed() < kFreshMs) {
        return;
    }
    FollowWhatIsThere();
}

void DriveVault::FollowWhatIsThere() {
    std::map<std::string, std::string> ahead; // Entries that were read several at a time, by ID
    std::map<std::int64_t, std::string> there; // The IDs of the entries that were looked up
    bool looked = false;
    for (int read = 0;; ++read) {
        Vault& vault = *copy_->vault;
        const auto at = vault.At();
        if (!looked && read == kBehind) {
            looked = true;
            for (const auto& item : drive_->Find(kKindLabel, "entry", vault_.id)) {
                there[QString::fromStdString(item.name).section(QLatin1Char('.'), 0, 0).toLongLong()] = item.id;
            }
        }
        std::optional<std::string> text;
        if (!ahead.contains(at.next)) {
            // The chain of IDs decides what comes next. What was looked up only saves time.
            std::vector<std::string> ids{at.next};
            for (auto it = there.upper_bound(at.number + 1); it != there.end() && ids.size() < kAhead; ++it) {
                ids.push_back(it->second);
            }
            auto texts = drive_->Read(ids);
            text = std::move(texts.front());
            for (std::size_t i = 1; i < ids.size(); ++i) {
                if (texts[i]) {
                    ahead[ids[i]] = std::move(*texts[i]);
                }
            }
        } else {
            text = std::move(ahead.extract(at.next).mapped());
        }
        if (!text) {
            copy_->read.start();
            return;
        }
        const Entry entry = Entry::Read(*text);
        if (entry.number != at.number + 1) {
            throw VaultError(std::string(kDamaged) + "an entry has the wrong number.");
        }
        try {
            Vault::Attempt attempt(vault);
            static_cast<void>(Apply(entry));
            if (vault.LastChange() != entry.last) {
                throw VaultError("This version of Spark Designer reads the vault differently than the one that wrote it. Use the same version on all devices.");
            }
            attempt.Commit();
        } catch (const std::exception&) {
            if (copy_->isFresh) {
                throw;
            }
            OpenCopy(true); // The copy may be damaged, and Google Drive knows everything.
        }
    }
}

json DriveVault::Change(const std::string& command, const json& request) {
    Entry entry;
    entry.nonce = NewNonce();
    entry.user = user_;
    entry.computer = computer_;
    entry.command = command;
    entry.request = request;
    std::vector<std::string> named;
    if (command == "commit") {
        for (const auto& item : request.get<Commit>().items) {
            named.push_back(item.content);
        }
    } else if (command == "store-release-files") {
        for (const auto& made : request.at("set").get<ReleaseSet>().files) {
            named.push_back(made.content);
        }
    } else if (command == "replace-contents") {
        named = Get<std::vector<std::string>>(request, "contents");
    }
    for (const auto& hash : named) {
        if (const auto sent = copy_->sent.find(hash); sent != copy_->sent.end()) {
            entry.contents.insert(*sent);
        }
    }
    for (int i = 0; i < kChangeTries; ++i) {
        FollowWhatIsThere(); // The newest lists decide whether the change fits.
        if (copy_->ids.empty()) {
            const auto ids = drive_->NewIds(10);
            copy_->ids.assign(ids.begin(), ids.end());
        }
        Vault& vault = *copy_->vault;
        for (const auto& [hash, content] : entry.contents) {
            if (vault.IsGivenUp(content.id)) {
                copy_->sent.erase(hash);
                throw VaultError("A file was sent so long ago that another device deleted it as unused. Try again.");
            }
        }
        const auto at = vault.At();
        const Id before = vault.LastChange();
        entry.number = at.number + 1;
        entry.next = copy_->ids.front();
        entry.time = QDateTime::currentSecsSinceEpoch();
        entry.format = RulesFor(vault, command, request);
        Vault::Attempt attempt(vault);
        json answer = Apply(entry);
        entry.last = vault.LastChange();
        if (entry.last == before) {
            return answer; // Nothing happened, such as a check-out of a file that was checked out here already.
        }
        bool made = drive_->Make(at.next, vault_.id, NameOfEntry(entry.number), {{kKindLabel, "entry"}}, entry.Text());
        if (!made) {
            // Another device was faster, or the answer to the first try was lost.
            const auto winner = drive_->Read({at.next}).front();
            made = winner && Entry::Read(*winner).nonce == entry.nonce;
            if (!winner) {
                QThread::msleep(500); // Google Drive knows the file and does not show it yet.
            }
        }
        if (made) {
            attempt.Commit();
            copy_->ids.pop_front();
            copy_->read.start();
            for (const auto& [hash, content] : entry.contents) {
                copy_->sent.erase(hash);
            }
            return answer;
        }
    }
    throw VaultError("Other devices change the vault all the time. Try again.", VaultError::Kind::Connection);
}

json DriveVault::Call(const std::string& command, const json& request) {
    if (command == "about") {
        if (drive_->IsBinned(vault_.id).value_or(true)) {
            throw VaultError("The vault " + vault_.name + " is no longer in Google Drive, or it lies in the bin there.");
        }
        Follow();
        return {{"program", "SPARK3D PDM"},      {"protocol", kProtocol}, {"version", SPARK3D_VERSION}, {"name", copy_->vault->Name()},
                {"id", copy_->vault->UniqueId()}, {"cloud", true}};
    }
    if (command == "sign-in") {
        user_ = QString::fromStdString(request.value("user", std::string())).simplified().left(100).toStdString();
        if (user_.empty()) {
            throw VaultError("Give your name.");
        }
        return {{"token", ""}, {"user", user_}, {"role", Role::Administrator}};
    }
    if (command == "missing") {
        Follow();
        std::vector<std::string> missing;
        for (const auto& hash : request.value("contents", std::vector<std::string>{})) {
            if (!copy_->sent.contains(hash) && !copy_->vault->FindRemote(hash)) {
                missing.push_back(hash);
            }
        }
        return missing;
    }
    if (command == "storage") {
        FollowWhatIsThere();
        return LookAtStorage(*copy_->vault, drive_->Find(kKindLabel, "content", vault_.id), QDateTime::currentSecsSinceEpoch()).report;
    }
    if (command == "check-storage") {
        return StorageStep{}; // Google Drive knows the hashes, so each report is a check.
    }
    if (command == "clean-up") {
        return CleanUp();
    }
    if (IsChange(command)) {
        Follow();
        return Change(command, request);
    }
    static const std::set<std::string> kOnlyServer{"share-view", "shared-views", "delete-shared-view", "delete-view-comment"};
    if (!kOnlyServer.contains(command)) {
        Follow();
        if (auto answer = RunCommand(*copy_->vault, {user_, Role::Administrator}, command, request)) {
            return std::move(*answer);
        }
    }
    throw VaultError("A vault in Google Drive cannot do this. It needs a Spark Vault server.");
}

json DriveVault::CleanUp() {
    FollowWhatIsThere();
    const auto contents = drive_->Find(kKindLabel, "content", vault_.id);
    auto unused = LookAtStorage(*copy_->vault, contents, QDateTime::currentSecsSinceEpoch()).unused;
    std::erase_if(unused, [this](const std::string& id) {
        return std::ranges::any_of(copy_->sent, [&](const auto& sent) { return sent.second.id == id; });
    });
    if (unused.empty()) {
        return Cleaned{};
    }
    Change("give-up", {{"ids", unused}});
    const std::set<std::string> ids(unused.begin(), unused.end());
    Cleaned cleaned;
    for (const auto& item : contents) {
        if (ids.contains(item.id)) {
            drive_->Bin(item.id);
            ++cleaned.files;
            cleaned.bytes += item.size;
        }
    }
    return cleaned;
}

void DriveVault::Upload(const fs::path& file, const std::string& hash, const Progress& progress) {
    Follow();
    const auto item = drive_->Upload(file, vault_.id, hash, progress);
    copy_->sent[hash] = {item.id, item.size};
}

void DriveVault::Download(const std::string& hash, const fs::path& file, const Progress& progress) {
    Follow();
    const auto content = copy_->vault->FindRemote(hash);
    if (!content) {
        throw VaultError("The vault does not have these contents any more.");
    }
    drive_->Download(content->id, hash, file, progress);
}

} // namespace spark3d::services::pdm
