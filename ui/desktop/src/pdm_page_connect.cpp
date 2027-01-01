// Connecting the page of Spark Vault with a vault, in Google Drive or on a server.
#include "pdm_page.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "pdm_dialogs.hpp"
#include "pdm_finder.hpp"
#include "pdm_page_parts.hpp"
#include "pdm_pictures.hpp"
#include "pdm_release_files.hpp"
#include "pdm_tasks.hpp"
#include "settings.hpp"
#include "spark3d/services/pdm/google_account.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QBoxLayout>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using namespace services::pdm;

namespace {

std::filesystem::path ServerProgram() {
#ifdef Q_OS_WIN
    const QString name = QStringLiteral("spark3d-pdm-server.exe");
#else
    const QString name = QStringLiteral("spark3d-pdm-server");
#endif
    const QString other = qEnvironmentVariable("SPARK3D_PDM_SERVER"); // For tests
    return ToPath(other.isEmpty() ? QCoreApplication::applicationDirPath() + QLatin1Char('/') + name : other);
}

QString DefaultFolder(const QString& name) {
#ifdef Q_OS_ANDROID
    constexpr auto kPlace = QStandardPaths::AppDataLocation; // Android keeps apps out of the other folders.
#else
    constexpr auto kPlace = QStandardPaths::DocumentsLocation;
#endif
    return QStandardPaths::writableLocation(kPlace) + QLatin1Char('/') + name;
}

/// A folder that an older version made has the name from when the program was called SPARK3D.
QString OwnFolder(const QString& name, const QString& before) {
    const QString old = DefaultFolder(before);
    return QFileInfo(old).isDir() ? old : DefaultFolder(name);
}

QString CopiesFolder() { return OwnFolder(PdmPage::tr("Spark Designer Copies"), QStringLiteral("SPARK3D Copies")); }

/// Where the fingerprint of a server is remembered.
QString KnownKey(const ServerAddress& address) {
    return QStringLiteral("pdm/known/") + QString::fromLatin1(QUrl::toPercentEncoding(ToText(address).toLower()));
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Connection

void PdmPage::Connect() {
    if (connected_) {
        const auto answer = QMessageBox::question(this, tr("Connect to a Vault"), tr("Leave the vault %1? Files stay checked out.").arg(Q(vault_.name)));
        if (answer != QMessageBox::Yes) {
            return;
        }
        Disconnect({});
    }
    const auto settings = Settings();
    PdmSession::Login last;
    if (const QString vault = settings.value(QStringLiteral("pdm/localVault")).toString(); !vault.isEmpty()) {
        last.local = LocalPdmServer{ServerProgram(), ToPath(vault), settings.value(QStringLiteral("pdm/localPort"), 47820).toInt(),
                                    settings.value(QStringLiteral("pdm/localNetwork")).toBool()};
    }
    const QString localName = tr("This computer");
    if (const QString server = settings.value(QStringLiteral("pdm/server")).toString(); !server.isEmpty()) {
        last.local.reset();
        last.address = ParseAddress(server).value_or(ServerAddress{});
    } else if (!last.local) {
        last.address.host.clear();
    }
    last.user = settings.value(QStringLiteral("pdm/user")).toString().toStdString();
    last.folder = ToPath(settings.value(QStringLiteral("pdm/folder"), CopiesFolder()).toString());
    if (tried_) { // Nobody wants to type all of it again after a wrong password.
        last = *tried_;
        last.drive.reset();
    }
    last.computer = ThisComputer();
    const bool isDrive = tried_ ? tried_->drive.has_value() : settings.value(QStringLiteral("pdm/place")).toString() == QLatin1String("drive");
    const PdmConnectDialog::Google google{isDrive, GoogleAccount::Client().has_value(),
                                          settings.contains(QStringLiteral("pdm/driveVault"))};
    PdmConnectDialog dialog(last, localName, google, this);
    if (dialog.exec() == QDialog::Accepted) {
        PdmSession::Login login = dialog.Entered();
        tried_ = login;
        tried_->password.clear();
        if (!login.drive) {
            CheckServer(std::move(login));
            return;
        }
        try {
            if (const QString file = dialog.ClientFile(); !file.isEmpty()) {
                GoogleAccount::Remember(GoogleClient::Read(ToPath(file)));
            }
        } catch (const Problem& problem) {
            Fail(problem);
            return;
        }
        login.drive->client = GoogleAccount::Client().value_or(GoogleClient{});
        login.drive->lists = ToPath(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/pdm"));
        OpenDrive(std::move(login), dialog.WantsOtherVault());
    } else if (dialog.WantsServer()) {
        SetUpServer();
    } else {
        whenConnected_ = nullptr;
    }
}

void PdmPage::SetUpServer() {
    const auto settings = Settings();
    const QString copies = settings.value(QStringLiteral("pdm/folder"), CopiesFolder()).toString();
    PdmServerDialog dialog(OwnFolder(tr("Spark Designer Vault"), QStringLiteral("SPARK3D Vault")), copies, this);
    if (dialog.exec() != QDialog::Accepted) {
        whenConnected_ = nullptr;
        return;
    }
    PdmSession::Login login;
    login.local = LocalPdmServer{ServerProgram(), ToPath(dialog.Vault()), Settings().value(QStringLiteral("pdm/localPort"), 47820).toInt(), dialog.Network()};
    login.user = dialog.User().toStdString();
    login.password = dialog.Password().toStdString();
    login.folder = ToPath(dialog.Copies());
    login.computer = ThisComputer();
    SignIn(login, dialog.Name());
}

void PdmPage::OpenDrive(PdmSession::Login login, bool choose) {
    login.drive->token = GoogleAccount::Token();
    if (login.drive->token.empty()) {
        SignInToGoogle(login, choose);
        return;
    }
    session_.Run<DriveLogin::Contents>(
        tr("Looking for the vault in Google Drive"),
        [drive = *login.drive](PdmSession::Access& access) { return access.LookInDrive(drive.client, drive.token, {}); },
        [this, login, choose](const DriveLogin::Contents& drive) { ChooseVault(login, drive, choose); },
        [this, login, choose](const Problem& problem) {
            if (problem.What() == Problem::Kind::SignIn) { // It ended, for example because the user took it back at Google.
                GoogleAccount::ForgetToken();
                SignInToGoogle(login, choose);
                return;
            }
            Fail(problem);
        });
}

void PdmPage::SignInToGoogle(const PdmSession::Login& login, bool choose) {
    session_.Run<std::string>(
        tr("Waiting for your sign-in at Google"),
        [this, client = login.drive->client](PdmSession::Access& access) {
            return access.SignInToGoogle(client, [this](const QUrl& page, const QString& code) {
                QMetaObject::invokeMethod(this, [this, page, code]() {
                    if (!code.isEmpty()) {
                        delete code_;
                        code_ = new PdmCodeDialog(page, code, this);
                        connect(code_, &QDialog::rejected, this, [this]() { session_.Cancel(); });
                        code_->open();
                        return;
                    }
                    if (!QDesktopServices::openUrl(page)) {
                        session_.Cancel();
                        emit Refused(tr("The web browser could not be opened."));
                    }
                }, Qt::QueuedConnection);
            });
        },
        [this, login, choose](const std::string& token) {
            delete code_;
            if (!GoogleAccount::RememberToken(token)) {
                Tell(tr("This computer has no safe place for the sign-in, so the program asks again after the next start."));
            }
            OpenDrive(login, choose);
        },
        [this](const Problem& problem) {
            delete code_;
            Fail(problem);
        });
}

void PdmPage::ChooseVault(PdmSession::Login login, const DriveLogin::Contents& drive, bool choose) {
    login.drive->account = drive.account;
    const std::string last = Settings().value(QStringLiteral("pdm/driveVault")).toString().toStdString();
    const auto known = std::ranges::find(drive.vaults, last, &DriveLogin::Place::id);
    if (known != drive.vaults.end() && !choose) {
        login.drive->vault = *known;
        SignIn(login, {});
        return;
    }
    PdmDriveVaultDialog dialog(drive, last, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (const int chosen = dialog.Chosen(); chosen >= 0) {
        login.drive->vault = drive.vaults[static_cast<std::size_t>(chosen)];
        SignIn(login, {});
        return;
    }
    session_.Run<DriveLogin::Contents>(
        tr("Making the vault"),
        [with = *login.drive, name = dialog.Name().toStdString()](PdmSession::Access& access) { return access.LookInDrive(with.client, with.token, name); },
        [this, login](const DriveLogin::Contents& made) mutable {
            login.drive->vault = made.vaults.at(0);
            SignIn(login, {});
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::CheckServer(PdmSession::Login login) {
    if (login.local) {
        SignIn(login, {});
        return;
    }
    // The first visit shows who the server is. Later ones must find the same.
    session_.Run<QString>(
        tr("Looking for the server"), [address = login.address](PdmSession::Access&) { return VaultClient::AskFingerprint(address); },
        [this, login](const QString& shown) mutable {
            const QString key = KnownKey(login.address);
            const QString known = Settings().value(key).toString();
            if (known != shown) {
                QMessageBox box(known.isEmpty() ? QMessageBox::Question : QMessageBox::Warning, tr("Connect to a Vault"),
                                known.isEmpty() ? tr("Is this the right server?") : tr("This is not the server that you used before."),
                                QMessageBox::Yes | QMessageBox::Cancel, this);
                box.setObjectName(QStringLiteral("pdmFingerprint"));
                box.setDefaultButton(QMessageBox::Cancel);
                box.setTextInteractionFlags(Qt::TextSelectableByMouse);
                box.setInformativeText(
                    (known.isEmpty() ? tr("%1 shows this fingerprint. Compare it with the one under Server Info on a computer that is connected, "
                                          "or ask whoever runs the server.")
                                     : tr("%1 shows another fingerprint than before. Someone may be between you and the server, or it was set up "
                                          "again. Go on only if you know why."))
                        .arg(ToText(login.address)) +
                    QStringLiteral("\n\n") + shown);
                box.button(QMessageBox::Yes)->setText(tr("Trust This Server"));
                if (box.exec() != QMessageBox::Yes) {
                    return;
                }
                Settings().setValue(key, shown);
            }
            login.address.fingerprint = shown;
            SignIn(login, {});
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::SignIn(const PdmSession::Login& login, const QString& makeVault) {
    struct Result {
        VaultClient::About vault;
        VaultClient::User me;
        QString root;
        PdmSession::Login login;
    };
    session_.Run<Result>(
        makeVault.isEmpty() ? tr("Connecting") : tr("Making the vault"),
        [login, name = makeVault.toStdString()](PdmSession::Access& access) {
            if (!name.empty()) {
                login.local->Create(name, login.user, login.password);
            }
            access.Open(login);
            return Result{access.vault, access.client->Me(), Q(access.files->Root()), access.login};
        },
        [this](const Result& result) { Connected(result.login, result.vault, result.me, result.root); },
        [this, login](const Problem& problem) {
#ifdef SPARK3D_HAS_PDM_SERVER
            if (login.local && Vault::IsVault(login.local->vault)) {
                Settings().setValue(QStringLiteral("pdm/localVault"), Q(login.local->vault)); // It was made, only not reached yet.
            }
#else
            static_cast<void>(login);
#endif
            Fail(problem);
        });
}

void PdmPage::Connected(const PdmSession::Login& login, const VaultClient::About& vault, const VaultClient::User& me, const QString& root) {
    auto settings = Settings();
    settings.setValue(QStringLiteral("pdm/place"), login.drive ? QStringLiteral("drive") : QStringLiteral("server"));
    if (login.drive) {
        settings.setValue(QStringLiteral("pdm/driveVault"), Q(login.drive->vault.id));
    } else if (login.local) {
        settings.setValue(QStringLiteral("pdm/localVault"), Q(login.local->vault));
        settings.setValue(QStringLiteral("pdm/localPort"), login.local->port);
        settings.setValue(QStringLiteral("pdm/localNetwork"), login.local->network);
        settings.remove(QStringLiteral("pdm/server"));
    } else {
        settings.setValue(QStringLiteral("pdm/server"), ToText(login.address));
    }
    settings.setValue(QStringLiteral("pdm/user"), Q(login.user));
    settings.setValue(QStringLiteral("pdm/folder"), Q(login.folder));
    connected_ = true;
    tried_.reset();
    login_ = login;
    login_.password.clear(); // Only the connection needs it.
    if (login_.drive) {
        login_.drive->token.clear();
        login_.drive->client = {};
    }
    vault_ = vault;
    me_ = me;
    root_ = QDir::fromNativeSeparators(root); // Files are looked for below it by their names.
    view_ = View::Folder;
    folder_ = 0;
    title_->setText(Q(vault.name));
    welcome_->hide();
    content_->show();
    search_->show();
    timer_->start();
    showsPictures_->show();
    Tell(tr("Connected to the vault %1 as %2.").arg(Q(vault.name), Q(me.name)));
    Reload();
    releases_->Look(vault_.id);
}

void PdmPage::Disconnect(const QString& reason) {
    if (connected_) {
        session_.Run<bool>({}, [](PdmSession::Access& access) { access.Close(); return true; }, [](bool) {}, [](const Problem&) {});
    }
    connected_ = false;
    pictures_->Clear();
    releases_->Clear();
    finder_->Clear();
    tasks_->Clear();
    timer_->stop();
    root_.clear();
    folders_.Clear();
    rows_.clear();
    ++listing_;
    ++asked_;
    {
        const QSignalBlocker quietTree(tree_);
        const QSignalBlocker quietTable(table_);
        const QSignalBlocker quietSearch(search_);
        tree_->clear();
        table_->setRowCount(0);
        search_->clear();
    }
    ClearDetails();
    title_->setText(tr("Spark Vault"));
    content_->hide();
    search_->hide();
    showsPictures_->hide();
#if defined(SPARK3D_HAS_PDM_SERVER)
    const QString first = tr("A vault keeps every version of your models, and shows who works on what.\n\n"
                             "Click Connect to open a vault in Google Drive or on a server, or to set one up on this computer.");
#else
    const QString first = tr("A vault keeps every version of your models, and shows who works on what.\n\n"
                             "Tap Connect to open the vault of a computer in your network.");
#endif
    welcome_->setText(reason.isEmpty() ? first
                                       : reason + QStringLiteral("\n\n") + tr("Click Connect to go on."));
    welcome_->show();
    emit StateChanged();
}

void PdmPage::ShowServerInfo() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("pdmServerInfo"));
    dialog.setWindowTitle(login_.drive ? tr("Vault Info") : tr("Server Info"));
    auto* column = new QVBoxLayout(&dialog);
    const bool local = login_.local.has_value();
    const bool drive = login_.drive.has_value();
    QString text = drive ? tr("Vault: %1\nYou: %2\nPlace: Google Drive of %3, in the folder %4\nThis device: %5\nCopies: %6")
                               .arg(Q(vault_.name), Q(me_.name), Q(login_.drive->account), Q(login_.drive->vault.name), Q(login_.computer),
                                    QDir::toNativeSeparators(root_))
                         : tr("Vault: %1\nYou: %2, %3\nServer: %4, version %5\nCopies: %6")
                       .arg(Q(vault_.name), Q(me_.name), Q(NameOf(me_.role)),
                            local ? tr("this computer, port %1").arg(login_.local->port) : ToText(login_.address), Q(vault_.version),
                            QDir::toNativeSeparators(root_));
    if (local && login_.local->network) {
        text += QLatin1Char('\n') + tr("Address for others: %1:%2").arg(QSysInfo::machineHostName()).arg(login_.local->port);
        text += QLatin1Char('\n') + tr("In a web browser, when Vault Settings allow it: https://%1:%2").arg(QSysInfo::machineHostName()).arg(login_.local->port);
    }
    text += QStringLiteral("\n\n") + (drive ? tr("Another device needs the same Google account and the same client file.")
                                            : tr("Fingerprint of the server, for others to compare:") + QLatin1Char('\n') + login_.address.fingerprint);
    auto* label = new QLabel(text, &dialog);
    label->setObjectName(QStringLiteral("pdmServerText"));
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setMinimumWidth(520);
    column->addWidget(label);
    auto* row = new QHBoxLayout;
    std::function<void()> next;
    const auto button = [&](const char* name, const QString& caption, std::function<void()> run) {
        auto* made = new QPushButton(caption, &dialog);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        connect(made, &QPushButton::clicked, &dialog, [&dialog, &next, run = std::move(run)]() {
            next = run;
            dialog.accept();
        });
        row->addWidget(made);
    };
    if (!drive) {
        button("pdmChangePassword", tr("Change Password..."), [this]() {
            PdmPasswordDialog password(Q(me_.name), true, this);
            if (password.exec() == QDialog::Accepted) {
                Send(tr("Changing the password"),
                     [old = password.Old().toStdString(), secret = password.Password().toStdString()](PdmSession::Access& access) {
                         access.client->SetPassword(access.login.user, old, secret);
                         access.login.password = secret;
                     },
                     tr("Your password was changed."));
            }
        });
    }
    button("pdmShowCopies", tr("Show Copies"), [this]() { QDesktopServices::openUrl(QUrl::fromLocalFile(root_)); });
    if (local) {
        button("pdmBackUp", tr("Back Up..."), [this]() {
            const QString parent = files::ExistingDirectory(this, tr("Folder for the Backup"));
            if (parent.isEmpty()) {
                return;
            }
            const QString folder = QStringLiteral("%1/%2 %3").arg(parent, Q(vault_.name), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmm")));
            Send(tr("Backing up the vault"), [to = ToPath(folder)](PdmSession::Access& access) { access.login.local->BackUp(to); },
                 tr("Backed up the vault to %1.").arg(QDir::toNativeSeparators(folder)));
        });
        if (me_.role == Role::Administrator) {
            button("pdmStopServer", tr("Stop Server"), [this]() {
                session_.Run<bool>(tr("Stopping the server"), [](PdmSession::Access& access) { access.client->StopServer(); return true; },
                                   [this](bool) { Disconnect(tr("The server was stopped.")); }, [this](const Problem& problem) { Fail(problem); });
            });
        }
    }
    if (drive) {
        button("pdmSignOutGoogle", tr("Sign Out of Google"), [this]() {
            GoogleAccount::ForgetToken();
            Disconnect(tr("You are signed out of Google on this device."));
        });
    }
    button("pdmDisconnect", tr("Disconnect"), [this]() { Disconnect({}); });
    row->addStretch();
    auto* close = new QPushButton(tr("Close"), &dialog);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    row->addWidget(close);
    column->addLayout(row);
    if (dialog.exec() == QDialog::Accepted && next) {
        next();
    }
}

bool PdmPage::KnowsVault() {
    const auto settings = Settings();
    const auto has = [&settings](const char* key) { return !settings.value(QString::fromLatin1(key)).toString().isEmpty(); };
    return has("pdm/localVault") || has("pdm/server") || has("pdm/driveVault");
}

void PdmPage::ConnectFor(std::function<void()> then) {
    whenConnected_ = std::move(then);
    Connect();
}

} // namespace spark3d::ui::desktop
