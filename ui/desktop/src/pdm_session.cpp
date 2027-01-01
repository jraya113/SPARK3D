#include "pdm_session.hpp"

#include "pdm_pictures.hpp"

#ifdef SPARK3D_HAS_DRIVE_VAULT
#include "spark3d/services/pdm/drive_vault.hpp"
#endif

#ifdef SPARK3D_HAS_PDM_SERVER
#include "spark3d/services/pdm/vault_server.hpp"

#include <QProcess>
#endif

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace spark3d::ui::desktop {

using namespace services::pdm;

#ifdef SPARK3D_HAS_PDM_SERVER

namespace {

QString Text(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

/// Runs the server program until it ends.
void RunProgram(const LocalPdmServer& server, const QStringList& arguments, const std::string& input) {
    QProcess process;
    process.setStandardOutputFile(QProcess::nullDevice());
    process.start(Text(server.program), QStringList{QStringLiteral("--vault"), Text(server.vault)} + arguments);
    if (!process.waitForStarted()) {
        throw VaultError("The Spark Vault server is missing. Install this program again. " + process.errorString().toStdString());
    }
    process.write(QByteArray::fromStdString(input));
    process.closeWriteChannel();
    if (!process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QString reason = QString::fromUtf8(process.readAllStandardError()).trimmed().section(QLatin1Char('\n'), -1);
        throw VaultError(reason.isEmpty() ? "The Spark Vault server stopped with an error." : reason.toStdString());
    }
}

} // namespace

ServerAddress LocalPdmServer::Address() const {
    return {QStringLiteral("127.0.0.1"), port, FingerprintOf(vault)};
}

void LocalPdmServer::Create(const std::string& name, const std::string& user, const std::string& password) const {
    RunProgram(*this, {QStringLiteral("--create"), QString::fromStdString(name), QStringLiteral("--administrator"), QString::fromStdString(user)},
               password + "\n");
}

void LocalPdmServer::BackUp(const std::filesystem::path& folder) const {
    RunProgram(*this, {QStringLiteral("--backup"), Text(folder)}, {});
}

void LocalPdmServer::Start() const {
    const auto answers = [this]() {
        try {
            const QString shown = VaultClient::AskFingerprint(Address());
            if (shown != FingerprintOf(vault)) {
                throw VaultError("Another Spark Vault server uses the port " + std::to_string(port) + " of this computer. Stop it, or connect to it.");
            }
            return true;
        } catch (const VaultError& error) {
            if (error.What() == VaultError::Kind::Connection) {
                return false;
            }
            throw;
        }
    };
    if (!Vault::IsVault(vault)) {
        throw VaultError("The vault of this computer is no longer in " + Text(vault).toStdString() + ".");
    }
    if (answers()) {
        return;
    }
    QProcess process;
    process.setProgram(Text(program));
    QStringList arguments{QStringLiteral("--vault"), Text(vault), QStringLiteral("--port"), QString::number(port)};
    // For one computer, it goes when nobody needs it. Others would find it missing.
    if (network) {
        arguments << QStringLiteral("--network");
    } else {
        arguments << QStringLiteral("--stop-when-idle") << QStringLiteral("10");
    }
    process.setArguments(arguments);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* with) {
        with->flags = (with->flags & ~static_cast<unsigned long>(CREATE_NEW_CONSOLE)) | CREATE_NO_WINDOW;
    });
#endif
    if (!process.startDetached()) {
        throw VaultError("The Spark Vault server could not be started. Install this program again.");
    }
    for (int i = 0; i < 100; ++i) {
        if (answers()) {
            return;
        }
        QThread::msleep(100);
    }
    throw VaultError("The Spark Vault server of this computer does not answer. Another program may use its port, " + std::to_string(port) + ".");
}

#else

namespace {
[[noreturn]] void NoServerHere() { throw VaultError("This device cannot keep a vault. Connect to a server instead."); }
} // namespace

ServerAddress LocalPdmServer::Address() const { NoServerHere(); }
void LocalPdmServer::Create(const std::string&, const std::string&, const std::string&) const { NoServerHere(); }
void LocalPdmServer::BackUp(const std::filesystem::path&) const { NoServerHere(); }
void LocalPdmServer::Start() const { NoServerHere(); }

#endif

#ifdef SPARK3D_HAS_DRIVE_VAULT

namespace {

std::unique_ptr<VaultClient> OpenDrive(const DriveLogin& drive, const std::string& computer) {
    return std::make_unique<VaultClient>(std::make_unique<DriveVault>(
        std::make_unique<GoogleDrive>(drive.client, drive.token, GoogleAddresses::Current()),
        DriveVault::Found{drive.vault.id, drive.vault.name, drive.vault.created, drive.vault.first}, drive.lists, computer));
}

} // namespace

DriveLogin::Contents PdmSession::Access::LookInDrive(const GoogleClient& with, const std::string& token, const std::string& name) {
    GoogleDrive drive(with, token, GoogleAddresses::Current());
    struct Asking { // Cancel reaches the drive only as long as it is here.
        Access& access;
        Asking(Access& to, GoogleDrive& asked) : access(to) {
            const std::lock_guard lock(access.guard);
            access.asked = &asked;
            asked.SetCancelled(access.stopped);
        }
        ~Asking() {
            const std::lock_guard lock(access.guard);
            access.asked = nullptr;
        }
    } const asking(*this, drive);
    DriveLogin::Contents contents{drive.Account(), {}};
    for (const auto& found : name.empty() ? DriveVault::List(drive) : std::vector{DriveVault::Make(drive, name)}) {
        contents.vaults.push_back({found.id, found.name, found.created, found.first});
    }
    return contents;
}

#else

namespace {
[[noreturn]] void NoDriveHere() { throw VaultError("This device cannot use a vault in Google Drive. Connect to a server instead."); }
std::unique_ptr<VaultClient> OpenDrive(const DriveLogin&, const std::string&) { NoDriveHere(); }
} // namespace

DriveLogin::Contents PdmSession::Access::LookInDrive(const GoogleClient&, const std::string&, const std::string&) { NoDriveHere(); }

#endif

std::string PdmSession::Access::SignInToGoogle(const GoogleClient& with, const std::function<void(const QUrl&, const QString&)>& show) const {
    const auto isStopped = [this]() { return stopped.load(); };
    if (UsesGoogleCode()) {
        return SignInToGoogleWithCode(with, GoogleAddresses::Current(), show, isStopped);
    }
    return services::pdm::SignInToGoogle(with, GoogleAddresses::Current(), [&show](const QUrl& page) { show(page, {}); }, isStopped);
}

bool UsesGoogleCode() {
#ifdef Q_OS_ANDROID
    return true; // Google does not send the browser of a phone or tablet back to an app like this one.
#else
    return qEnvironmentVariableIsSet("SPARK3D_GOOGLE_CODE"); // For tests
#endif
}

void PdmSession::Access::Open(const Login& with) {
    Close();
    login = with;
    if (login.local) {
        login.local->Start();
        login.address = login.local->Address();
    }
    {
        const std::lock_guard lock(guard);
        client = login.drive ? OpenDrive(*login.drive, login.computer) : std::make_unique<VaultClient>(login.address);
    }
    try {
        vault = client->Connect();
        client->SignIn(login.user, login.password);
        if (const auto problem = NameProblem(vault.name)) { // It becomes a folder here
            throw VaultError("The vault has a name that cannot be used on this computer. " + *problem);
        }
        const std::u8string name(vault.name.begin(), vault.name.end());
        files = std::make_unique<Workspace>(*client, vault, login.folder / name, login.computer);
        files->SetPainter([](const std::filesystem::path& file) { return SmallPicture(file); });
    } catch (const VaultError&) {
        const std::lock_guard lock(guard);
        client.reset();
        throw;
    }
}

void PdmSession::Access::Close() {
    if (client) {
        try {
            client->SignOut();
        } catch (const VaultError&) {
            // It ends by itself.
        }
    }
    files.reset();
    const std::lock_guard lock(guard);
    client.reset();
}

PdmSession::PdmSession(QObject* parent) : QObject(parent), worker_(new QObject) {
    worker_->moveToThread(&thread_);
    // The network belongs to the thread, so it ends there.
    connect(&thread_, &QThread::finished, &thread_, [this]() {
        access_.files.reset();
        access_.client.reset();
        delete worker_;
    }, Qt::DirectConnection);
    thread_.setObjectName(QStringLiteral("PDM"));
    thread_.setStackSize(64 * 1024 * 1024); // Reading a model can go deep, and some systems give a thread little.
    thread_.start();
}

PdmSession::~PdmSession() {
    jobs_.clear();
    Cancel();
    thread_.quit();
    thread_.wait();
}

void PdmSession::Cancel() {
    const std::lock_guard lock(access_.guard);
    access_.stopped = true;
    if (access_.asked) {
        access_.asked->SetCancelled(true);
    }
    if (access_.client) {
        access_.client->Cancel();
    }
}

bool PdmSession::Repair(const Problem& error) {
    auto& client = *access_.client;
    const auto& login = access_.login;
    if (login.drive) {
        return false; // It has renewed what it could.
    }
    if (error.What() == Problem::Kind::SignIn) {
        client.SignIn(login.user, login.password);
        return true;
    }
    if (error.What() == Problem::Kind::Connection && login.local) {
        login.local->Start();
        client.SignIn(login.user, login.password);
        return true;
    }
    return false;
}

void PdmSession::Next() {
    if (running_ || jobs_.empty()) {
        return;
    }
    const Job job = std::move(jobs_.front());
    jobs_.pop_front();
    running_ = true;
    runningTitle_ = job.title;
    emit BusyChanged();
    QMetaObject::invokeMethod(worker_, [this, run = job.run]() {
        auto after = run();
        QMetaObject::invokeMethod(this, [this, after = std::move(after)]() {
            running_ = false;
            runningTitle_.clear();
            after(); // May add the next job
            emit BusyChanged();
            Next();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

QString PdmSession::Busy() const {
    if (!runningTitle_.isEmpty()) {
        return runningTitle_;
    }
    for (const auto& job : jobs_) {
        if (!job.title.isEmpty()) {
            return job.title;
        }
    }
    return {};
}

} // namespace spark3d::ui::desktop
