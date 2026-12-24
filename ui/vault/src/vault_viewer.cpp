#include "spark3d/ui/vault/vault_viewer.hpp"

#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QMutex>
#include <QSettings>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitVaultResources() {
    Q_INIT_RESOURCE(vault_resources);
}

namespace spark3d::ui::vault {

using namespace services::pdm;

namespace {

QString Q(const std::string& text) { return QString::fromStdString(text); }
std::filesystem::path ToPath(const QString& text) { return std::filesystem::path(text.toStdU16String()); }

QSettings Settings() {
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Vault viewer"));
}

QString KnownKey(const ServerAddress& address) {
    return QStringLiteral("known/") + QString::fromLatin1(QUrl::toPercentEncoding(ToText(address).toLower()));
}

/// What the viewer can show. Anything else stays in the list, but cannot be opened.
bool CanShow(const QString& name) {
    static const QStringList kEndings{QStringLiteral("spark3d"), QStringLiteral("spark3ddraw"), QStringLiteral("step"), QStringLiteral("stp"),
                                      QStringLiteral("iges"),    QStringLiteral("igs"),         QStringLiteral("brep"), QStringLiteral("stl"),
                                      QStringLiteral("3mf"),     QStringLiteral("obj"),         QStringLiteral("ply"),  QStringLiteral("gltf"),
                                      QStringLiteral("glb")};
    return kEndings.contains(QFileInfo(name).suffix().toLower());
}

} // namespace

struct VaultViewer::State {
    QString copies;
    // The page
    QString step = QStringLiteral("signin");
    bool busy = false;
    QString error;
    QString server;
    QString user;
    QString password; // Only until the sign-in, which can wait for the fingerprint
    ServerAddress address;
    bool changedServer = false;
    QString title;
    Id folder = 0;
    QString searched;
    std::vector<FolderInfo> folders;
    std::vector<FileInfo> files;
    int visit = 0; // Counts the sign-ins, so that late answers of an earlier one are dropped

    // The connection. Only the thread touches it, but Cancel comes from outside.
    QThread thread;
    QObject* worker = new QObject;
    QMutex guard;
    std::unique_ptr<VaultClient> client;
    std::unique_ptr<Workspace> workspace;

    void Drop() {
        workspace.reset();
        const QMutexLocker lock(&guard);
        client.reset();
    }

    /// Runs `work` on the thread, then `done` here with what it returned.
    template <typename Result>
    void Run(VaultViewer* owner, std::function<Result()> work, std::function<void(Result)> done) {
        busy = true;
        error.clear();
        emit owner->Changed();
        const int asked = visit;
        QMetaObject::invokeMethod(worker, [this, owner, asked, work = std::move(work), done = std::move(done)]() {
            std::shared_ptr<Result> result;
            QString problem;
            bool signIn = false;
            try {
                result = std::make_shared<Result>(work());
            } catch (const std::exception& failure) {
                problem = QString::fromUtf8(failure.what());
                const auto* refused = dynamic_cast<const VaultError*>(&failure);
                signIn = refused && refused->What() == VaultError::Kind::SignIn;
            }
            QMetaObject::invokeMethod(owner, [this, owner, asked, result, problem, signIn, done]() {
                if (asked != visit) {
                    return;
                }
                busy = false;
                if (result) {
                    done(std::move(*result));
                } else {
                    error = problem;
                    if (signIn) { // Also when the server ended an old sign-in
                        step = QStringLiteral("signin");
                    }
                }
                emit owner->Changed();
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    }

    void SignIn(VaultViewer* owner);
    void List(VaultViewer* owner);
};

void VaultViewer::State::SignIn(VaultViewer* owner) {
    struct Result {
        QString name;
    };
    Run<Result>(
        owner,
        [this, address = address, name = user.toStdString(), secret = password.toStdString(), root = copies]() {
            Drop();
            {
                const QMutexLocker lock(&guard);
                client = std::make_unique<VaultClient>(address);
            }
            const auto about = client->Connect();
            client->SignIn(name, secret);
            if (const auto problem = NameProblem(about.name)) { // It becomes a folder here.
                throw VaultError("The vault has a name that cannot be used on this device. " + *problem);
            }
            workspace = std::make_unique<Workspace>(*client, about, ToPath(root + QLatin1Char('/') + Q(about.name)), "viewer");
            return Result{Q(about.name)};
        },
        [this, owner](const Result& result) {
            auto settings = Settings();
            settings.setValue(QStringLiteral("server"), server);
            settings.setValue(QStringLiteral("user"), user);
            password.clear();
            title = result.name;
            step = QStringLiteral("files");
            folder = 0;
            searched.clear();
            List(owner);
        });
}

void VaultViewer::State::List(VaultViewer* owner) {
    using Listing = std::pair<std::vector<FolderInfo>, std::vector<FileInfo>>;
    Run<Listing>(
        owner,
        [this, at = folder, text = searched.toStdString()]() {
            auto all = client->Folders();
            const bool isThere = at == 0 || std::ranges::any_of(all, [at](const auto& other) { return other.id == at; });
            return Listing{std::move(all), !text.empty() ? client->Search(text) : client->FilesIn(isThere ? at : 0)};
        },
        [this](Listing listing) {
            folders = std::move(listing.first);
            files = std::move(listing.second);
            if (folder != 0 && std::ranges::none_of(folders, [this](const auto& other) { return other.id == folder; })) {
                folder = 0; // Someone deleted it.
            }
            const auto byName = [](const auto& a, const auto& b) { return Q(a.name).compare(Q(b.name), Qt::CaseInsensitive) < 0; };
            std::ranges::sort(folders, byName);
            std::ranges::sort(files, byName);
        });
}

VaultViewer::VaultViewer(const QString& copies, QObject* parent) : QObject(parent), state_(std::make_unique<State>()) {
    InitVaultResources();
    state_->copies = copies;
    const auto settings = Settings();
    state_->server = settings.value(QStringLiteral("server")).toString();
    state_->user = settings.value(QStringLiteral("user")).toString();
    state_->worker->moveToThread(&state_->thread);
    connect(&state_->thread, &QThread::finished, &state_->thread, [state = state_.get()]() {
        state->Drop(); // The network belongs to the thread.
        delete state->worker;
    }, Qt::DirectConnection);
    state_->thread.setStackSize(16 * 1024 * 1024); // Some systems give a thread little.
    state_->thread.start();
}

VaultViewer::~VaultViewer() {
    {
        const QMutexLocker lock(&state_->guard);
        if (state_->client) {
            state_->client->Cancel();
        }
    }
    state_->thread.quit();
    state_->thread.wait();
}

QString VaultViewer::Step() const { return state_->step; }
bool VaultViewer::Busy() const { return state_->busy; }
QString VaultViewer::Error() const { return state_->error; }
QString VaultViewer::Server() const { return state_->server; }
QString VaultViewer::User() const { return state_->user; }
QString VaultViewer::Fingerprint() const { return state_->address.fingerprint; }
bool VaultViewer::ChangedServer() const { return state_->changedServer; }
QString VaultViewer::Title() const { return state_->title; }
bool VaultViewer::AtTop() const { return state_->folder == 0 && state_->searched.isEmpty(); }

QString VaultViewer::Place() const {
    if (!state_->searched.isEmpty()) {
        return tr("Found for “%1”").arg(state_->searched);
    }
    QStringList path;
    for (Id at = state_->folder; at != 0;) {
        const auto found = std::ranges::find_if(state_->folders, [at](const auto& other) { return other.id == at; });
        if (found == state_->folders.end() || path.size() > 30) {
            break;
        }
        path.prepend(Q(found->name));
        at = found->parent;
    }
    return path.join(QStringLiteral(" / "));
}

QVariantList VaultViewer::Entries() const {
    QVariantList entries;
    if (state_->searched.isEmpty()) {
        for (const auto& folder : state_->folders) {
            if (folder.parent == state_->folder) {
                entries << QVariantMap{{QStringLiteral("id"), QVariant::fromValue<qint64>(folder.id)}, {QStringLiteral("name"), Q(folder.name)},
                                       {QStringLiteral("folder"), true}, {QStringLiteral("detail"), tr("Folder")}, {QStringLiteral("canOpen"), true}};
            }
        }
    }
    for (const auto& file : state_->files) {
        QStringList detail{tr("Version %1").arg(file.version)};
        if (!file.revision.empty()) {
            detail << tr("Revision %1").arg(Q(file.revision));
        }
        detail << Q(NameOf(file.state)) << QLocale().toString(QDateTime::fromSecsSinceEpoch(file.changedAt).date(), QLocale::ShortFormat);
        const QString name = Q(file.name);
        entries << QVariantMap{{QStringLiteral("id"), QVariant::fromValue<qint64>(file.id)}, {QStringLiteral("name"), name},
                               {QStringLiteral("folder"), false}, {QStringLiteral("detail"), detail.join(QStringLiteral("  ·  "))},
                               {QStringLiteral("canOpen"), CanShow(name)}};
    }
    return entries;
}

void VaultViewer::connectTo(const QString& server, const QString& user, const QString& password) {
    if (state_->busy) {
        return;
    }
    state_->server = server.trimmed();
    state_->user = user.trimmed();
    state_->password = password;
    const auto address = ParseAddress(state_->server);
    if (!address || state_->user.isEmpty()) {
        state_->error = address ? tr("Give your user name.") : tr("Give the address of the server, such as 192.168.1.20.");
        emit Changed();
        return;
    }
    state_->address = *address;
    ++state_->visit;
    // The first visit shows who the server is. Later ones must find the same.
    state_->Run<QString>(this, [asked = *address]() { return VaultClient::AskFingerprint(asked); }, [this](const QString& shown) {
        const QString known = Settings().value(KnownKey(state_->address)).toString();
        state_->address.fingerprint = shown;
        state_->changedServer = !known.isEmpty() && known != shown;
        if (known == shown) {
            state_->SignIn(this);
        } else {
            state_->step = QStringLiteral("fingerprint");
        }
    });
}

void VaultViewer::trust() {
    if (state_->step != QLatin1String("fingerprint") || state_->busy) {
        return;
    }
    Settings().setValue(KnownKey(state_->address), state_->address.fingerprint);
    state_->step = QStringLiteral("signin");
    state_->SignIn(this);
}

void VaultViewer::openFolder(qint64 folder) {
    if (state_->busy || state_->step != QLatin1String("files")) {
        return;
    }
    state_->folder = folder;
    state_->searched.clear();
    state_->files.clear();
    state_->List(this);
}

void VaultViewer::goUp() {
    if (!state_->searched.isEmpty()) {
        search({});
        return;
    }
    const auto found = std::ranges::find_if(state_->folders, [this](const auto& other) { return other.id == state_->folder; });
    openFolder(found == state_->folders.end() ? 0 : found->parent);
}

void VaultViewer::search(const QString& text) {
    if (state_->busy || state_->step != QLatin1String("files")) {
        return;
    }
    state_->searched = text.trimmed();
    state_->List(this);
}

void VaultViewer::refresh() {
    if (!state_->busy && state_->step == QLatin1String("files")) {
        state_->List(this);
    }
}

void VaultViewer::openFile(qint64 file) {
    if (state_->busy || state_->step != QLatin1String("files")) {
        return;
    }
    state_->Run<QStringList>(
        this,
        [this, file]() {
            // Nobody works on these copies, so whatever is there may be replaced.
            static_cast<void>(state_->workspace->Get({file}, 0, true));
            const auto asked = state_->client->Files({file});
            QStringList files;
            const auto add = [&](const std::string& path) {
                const QString here = QString::fromStdU16String(state_->workspace->PathOf(path).generic_u16string());
                if (!files.contains(here)) {
                    files << here;
                }
            };
            for (const auto& info : asked) { // The file itself comes first.
                add(info.path);
            }
            for (const auto& item : state_->client->FetchList({file})) {
                add(item.path);
            }
            return files;
        },
        [this](const QStringList& files) { emit FilesReady(files); });
}

void VaultViewer::leave() {
    ++state_->visit;
    {
        const QMutexLocker lock(&state_->guard);
        if (state_->client) {
            state_->client->Cancel();
        }
    }
    QMetaObject::invokeMethod(state_->worker, [state = state_.get()]() {
        if (state->client) {
            state->client->Resume();
            try {
                state->client->SignOut();
            } catch (const std::exception&) {
                // It ends by itself.
            }
        }
        state->Drop();
    }, Qt::QueuedConnection);
    state_->busy = false;
    state_->error.clear();
    state_->password.clear();
    state_->files.clear();
    state_->folders.clear();
    state_->searched.clear();
    state_->folder = 0;
    state_->step = QStringLiteral("signin");
    emit Changed();
}

} // namespace spark3d::ui::vault
