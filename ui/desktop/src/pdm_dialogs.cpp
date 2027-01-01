#include "pdm_dialogs.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "pdm_touch_window.hpp"
#include "theme.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr Qt::InputMethodHints kAsTyped = Qt::ImhNoAutoUppercase | Qt::ImhNoPredictiveText;

QLineEdit* AddText(QFormLayout& form, const char* name, const QString& label, const QString& value) {
    auto* field = new QLineEdit(value, form.parentWidget());
    field->setObjectName(QString::fromLatin1(name));
    form.addRow(label, field);
    return field;
}

/// For names that nobody writes in sentences. The keyboard of a tablet would begin them with a capital letter.
QLineEdit* AddLogin(QFormLayout& form, const char* name, const QString& label, const QString& value) {
    auto* field = AddText(form, name, label, value);
    field->setInputMethodHints(field->inputMethodHints() | kAsTyped);
    return field;
}

QLineEdit* AddFolder(QFormLayout& form, const char* name, const QString& label, const QString& value) {
    auto* row = new QWidget(form.parentWidget());
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* field = new QLineEdit(QDir::toNativeSeparators(value), row);
    field->setObjectName(QString::fromLatin1(name));
    line->addWidget(field, 1);
    auto* choose = new QPushButton(QObject::tr("Browse..."), row);
    choose->setAutoDefault(false);
    line->addWidget(choose);
    QObject::connect(choose, &QPushButton::clicked, field, [field, label]() {
        const QString folder = files::ExistingDirectory(field, label, field->text());
        if (!folder.isEmpty()) {
            field->setText(QDir::toNativeSeparators(folder));
        }
    });
    form.addRow(label, row);
    return field;
}

QLineEdit* AddFile(QFormLayout& form, const char* name, const QString& label, const QString& filter) {
    auto* row = new QWidget(form.parentWidget());
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* field = new QLineEdit(row);
    field->setObjectName(QString::fromLatin1(name));
    line->addWidget(field, 1);
    auto* choose = new QPushButton(QObject::tr("Browse..."), row);
    choose->setAutoDefault(false);
    line->addWidget(choose);
    QObject::connect(choose, &QPushButton::clicked, field, [field, label, filter]() {
        const QString file = QFileDialog::getOpenFileName(field, label, field->text(), files::FilterToOpen(filter));
        if (!file.isEmpty()) {
            field->setText(QDir::toNativeSeparators(file));
        }
    });
    form.addRow(label, row);
    return field;
}

QLabel* AddNote(QFormLayout& form, const QString& text) {
    auto* note = new QLabel(text, form.parentWidget());
    note->setWordWrap(true);
    form.addRow(note);
    return note;
}

QString PasswordProblem(const QLineEdit& password, const QLineEdit& again) {
    if (password.text().size() < 8) {
        return QObject::tr("The password needs at least 8 characters.");
    }
    return password.text() == again.text() ? QString() : QObject::tr("The two passwords differ.");
}

QPlainTextEdit* AddComment(QFormLayout& form) {
    auto* comment = new QPlainTextEdit(form.parentWidget());
    comment->setObjectName(QStringLiteral("pdmComment"));
#ifndef Q_OS_ANDROID
    // The keyboard there keeps a word to itself until it is finished, and the field would show both on top of each other.
    comment->setPlaceholderText(QObject::tr("What is new?"));
#endif
    comment->setTabChangesFocus(true);
    comment->setMaximumHeight(80);
    form.addRow(QObject::tr("Comment"), comment);
    return comment;
}

QCheckBox* AddKeep(QFormLayout& form, const QString& text, bool keep) {
    auto* box = new QCheckBox(text, form.parentWidget());
    box->setObjectName(QStringLiteral("pdmKeep"));
    box->setChecked(keep);
    form.addRow(box);
    return box;
}

QString FolderProblem(const QLineEdit& folder) {
    if (!QDir::isAbsolutePath(folder.text())) {
        return QObject::tr("Give the whole path of the folder.");
    }
    // Two paths in one, such as "C:\\Copies G:\\Vault", when the old one was not selected before typing
    static const QRegularExpression kSecondDrive(QStringLiteral(R"(.[A-Za-z]:[\\/])"));
    return folder.text().trimmed().contains(kSecondDrive) ? QObject::tr("There are two paths in the field. Give one folder.") : QString();
}

} // namespace

QLineEdit* AddPassword(QFormLayout& form, const char* name, const QString& label) {
    auto* field = AddText(form, name, label, {});
    field->setEchoMode(QLineEdit::Password);
    return field;
}

PdmDialog::PdmDialog(const char* name, const QString& title, const QString& acceptText, QWidget* parent)
    : QDialog(parent), acceptText_(acceptText) {
    setObjectName(QString::fromLatin1(name));
    setWindowTitle(title);
    setMinimumWidth(480);
    auto* column = new QVBoxLayout(this);
    form_ = new QFormLayout;
    column->addLayout(form_);
}

void PdmDialog::Finish() {
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("pdmDialogMessage"));
    message_->setWordWrap(true);
    message_->setStyleSheet(QStringLiteral("color: %1").arg(CurrentTheme().error.name()));
    message_->hide();
    layout()->addWidget(message_);
    auto* buttons = new QDialogButtonBox(this);
    if (acceptText_.isEmpty()) {
        buttons->addButton(QDialogButtonBox::Close);
    } else {
        buttons->addButton(acceptText_, QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
    }
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout()->addWidget(buttons);
}

void PdmDialog::accept() {
    if (const QString problem = Problem(); !problem.isEmpty()) {
        message_->setText(problem);
        message_->show();
        Fit();
        return;
    }
    QDialog::accept();
}

void PdmDialog::showEvent(QShowEvent* event) {
    FitLists(*this);
    MakeRoom();
    QDialog::showEvent(event);
}

void PdmDialog::MakeRoom() {
    layout()->invalidate();
    layout()->activate();
    const QSize most = screen()->availableGeometry().size();
    const int wide = std::max(width(), std::min(layout()->minimumSize().width(), most.width()));
    const int high = layout()->hasHeightForWidth() ? layout()->totalMinimumHeightForWidth(wide) : layout()->minimumSize().height();
    resize(wide, std::max(height(), std::min(high, most.height())));
}

void PdmDialog::Fit() {
    // Texts over several lines need more room than their size hints say.
    layout()->activate();
    const int wide = std::max(isVisible() ? width() : minimumWidth(), sizeHint().width());
    resize(wide, layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(wide) : sizeHint().height());
}

PdmConnectDialog::PdmConnectDialog(const PdmSession::Login& last, const QString& localName, const Google& google, QWidget* parent)
    : PdmDialog("pdmConnectDialog", tr("Connect to a Vault"), tr("Connect"), parent), last_(last), localName_(localName), google_(google) {
    place_ = new QComboBox(this);
    place_->setObjectName(QStringLiteral("pdmPlace"));
    place_->addItems({tr("On a Spark Vault server"), tr("In Google Drive")});
    form_->addRow(tr("The vault is"), place_);
    server_ = AddLogin(*form_, "pdmServer", tr("Server"), last.local ? localName_ : ToText(last.address));
    server_->setPlaceholderText(tr("Name or address of the computer with the vault"));
    clientFile_ = AddFile(*form_, "pdmGoogleClient", tr("Google client file"), tr("Client file of Google (*.json)"));
    clientFile_->setPlaceholderText(google.hasClient ? tr("Known already") : tr("The file that you got from Google Cloud"));
    user_ = AddLogin(*form_, "pdmUser", tr("User"), QString::fromStdString(last.user));
    password_ = AddPassword(*form_, "pdmPassword", tr("Password"));
    folder_ = AddFolder(*form_, "pdmFolder", tr("Folder for the copies"), QString::fromStdU16String(last.folder.u16string()));
    otherVault_ = new QCheckBox(tr("Choose another vault, or make a new one"), this);
    otherVault_->setObjectName(QStringLiteral("pdmOtherVault"));
    form_->addRow(otherVault_);
    driveNote_ = AddNote(*form_, tr("No server is needed. You sign in at Google in your web browser, and this program sees only the files in your Google Drive "
                                    "that it made itself. Use the same Google account on all your devices. The user manual says how to get the client file."));
    serverNote_ = AddNote(*form_, tr("No server yet? This program can keep a vault on this computer, for you alone or for others in your network too."));
    setUp_ = new QPushButton(tr("Set Up a Server on This Computer..."), this);
    setUp_->setObjectName(QStringLiteral("pdmSetUp"));
    setUp_->setAutoDefault(false);
    connect(setUp_, &QPushButton::clicked, this, [this]() {
        wantsServer_ = true;
        reject();
    });
    form_->addRow(setUp_);
#ifndef SPARK3D_HAS_DRIVE_VAULT
    form_->setRowVisible(place_, false); // Only a server
#else
    place_->setCurrentIndex(google.first ? 1 : 0);
#endif
#ifdef Q_OS_ANDROID
    form_->setRowVisible(folder_->parentWidget(), false); // Android gives each app its own folder.
#endif
    connect(place_, &QComboBox::currentIndexChanged, this, &PdmConnectDialog::ShowFields);
    Finish();
    ShowFields();
}

void PdmConnectDialog::ShowFields() {
    const bool drive = WantsDrive();
    form_->setRowVisible(server_, !drive);
    form_->setRowVisible(password_, !drive);
    form_->setRowVisible(clientFile_->parentWidget(), drive);
    form_->setRowVisible(otherVault_, drive && google_.hasVault);
    form_->setRowVisible(driveNote_, drive);
#ifdef SPARK3D_HAS_PDM_SERVER
    form_->setRowVisible(serverNote_, !drive);
    form_->setRowVisible(setUp_, !drive);
#else
    form_->setRowVisible(serverNote_, false);
    form_->setRowVisible(setUp_, false);
#endif
    if (auto* label = qobject_cast<QLabel*>(form_->labelForField(user_))) {
        label->setText(drive ? tr("Your name") : tr("User"));
    }
    user_->setPlaceholderText(drive ? tr("Shown beside your changes, the same on all your devices") : QString());
    QLineEdit* next = drive ? (google_.hasClient ? user_ : clientFile_) : user_->text().isEmpty() ? (server_->text().isEmpty() ? server_ : user_) : password_;
    next->setFocus();
    Fit();
}

bool PdmConnectDialog::WantsDrive() const { return place_->currentIndex() == 1; }
bool PdmConnectDialog::WantsOtherVault() const { return otherVault_->isChecked(); }
QString PdmConnectDialog::ClientFile() const {
    const QString file = clientFile_->text().trimmed();
    return file.startsWith(QLatin1String("content:")) ? file : QDir::fromNativeSeparators(file); // Android names files like that.
}

QString PdmConnectDialog::Problem() const {
    if (WantsDrive()) {
        if (clientFile_->text().trimmed().isEmpty() && !google_.hasClient) {
            return tr("Choose the client file that you got from Google Cloud. The user manual says how, under Spark Vault.");
        }
        return user_->text().trimmed().isEmpty() ? tr("Give your name.") : FolderProblem(*folder_);
    }
    if (!(last_.local && server_->text() == localName_) && !ParseAddress(server_->text().trimmed())) {
        return tr("Give the server as a name or an address, such as workshop or 192.168.1.20:47820.");
    }
    if (user_->text().trimmed().isEmpty()) {
        return tr("Give your user name.");
    }
    return FolderProblem(*folder_);
}

PdmSession::Login PdmConnectDialog::Entered() const {
    PdmSession::Login login = last_;
    if (WantsDrive()) {
        login.local.reset();
        login.drive.emplace();
    } else if (!login.local || server_->text() != localName_) {
        login.local.reset();
        login.address = ParseAddress(server_->text().trimmed()).value_or(ServerAddress{});
    }
    login.user = user_->text().trimmed().toStdString();
    login.password = WantsDrive() ? std::string() : password_->text().toStdString();
    login.folder = ToPath(QDir::cleanPath(QDir::fromNativeSeparators(folder_->text())));
    return login;
}

PdmCodeDialog::PdmCodeDialog(const QUrl& page, const QString& code, QWidget* parent)
    : PdmDialog("pdmCodeDialog", tr("Sign In at Google"), tr("Open Google's Page"), parent), page_(page), code_(code) {
    AddNote(*form_, tr("1. Open Google's page here, or type %1 into the browser of any device.\n2. Give this code there, and allow the program its files. "
                       "The code is on the clipboard too.\n3. Come back. The program goes on by itself.").arg(page.toDisplayString(QUrl::RemoveScheme).remove(QStringLiteral("//"))));
    auto* shown = new QLabel(code, this);
    shown->setObjectName(QStringLiteral("pdmGoogleCode"));
    shown->setTextFormat(Qt::PlainText);
    shown->setTextInteractionFlags(Qt::TextSelectableByMouse);
    shown->setAlignment(Qt::AlignCenter);
    QFont large = shown->font();
    large.setPointSizeF(large.pointSizeF() * 2);
    large.setBold(true);
    shown->setFont(large);
    form_->addRow(shown);
    Finish();
    Fit();
    if (auto* clipboard = QGuiApplication::clipboard()) {
        clipboard->setText(code);
    }
}

void PdmCodeDialog::accept() {
    QDesktopServices::openUrl(page_); // The dialog stays until Google has answered.
}

PdmDriveVaultDialog::PdmDriveVaultDialog(const DriveLogin::Contents& drive, const std::string& last, QWidget* parent)
    : PdmDialog("pdmDriveVaultDialog", tr("Vault in Google Drive"), tr("Open"), parent) {
    vaults_ = new QComboBox(this);
    vaults_->setObjectName(QStringLiteral("pdmVaults"));
    for (const auto& vault : drive.vaults) {
        const QDateTime made = QDateTime::fromString(QString::fromStdString(vault.created), Qt::ISODateWithMs).toLocalTime();
        vaults_->addItem(tr("%1, made on %2").arg(QString::fromStdString(vault.name), QLocale().toString(made.date(), QLocale::ShortFormat)));
        if (vault.id == last) {
            vaults_->setCurrentIndex(vaults_->count() - 1);
        }
    }
    vaults_->addItem(tr("A new vault"));
    form_->addRow(tr("Vault"), vaults_);
    name_ = AddText(*form_, "pdmVaultName", tr("Name of the vault"), tr("Models"));
    AddNote(*form_, drive.vaults.empty()
                        ? tr("There is no vault in the Google Drive of %1 yet. If you made one on another device, cancel, and sign in there and here "
                             "with the same Google account and the same client file.").arg(QString::fromStdString(drive.account))
                        : tr("In the Google Drive of %1. Do not rename, move or delete the files of a vault by hand.").arg(QString::fromStdString(drive.account)));
    const auto show = [this]() { form_->setRowVisible(name_, Chosen() < 0); };
    connect(vaults_, &QComboBox::currentIndexChanged, this, show);
    show();
    Finish();
}

int PdmDriveVaultDialog::Chosen() const { return vaults_->currentIndex() == vaults_->count() - 1 ? -1 : vaults_->currentIndex(); }
QString PdmDriveVaultDialog::Name() const { return name_->text().trimmed(); }

QString PdmDriveVaultDialog::Problem() const {
    const auto problem = Chosen() < 0 ? NameProblem(Name().toStdString()) : std::nullopt;
    return problem ? QString::fromStdString(*problem) : QString();
}

PdmServerDialog::PdmServerDialog(const QString& vault, const QString& copies, QWidget* parent)
    : PdmDialog("pdmServerDialog", tr("Set Up a Server on This Computer"), tr("Set Up"), parent) {
    name_ = AddText(*form_, "pdmVaultName", tr("Name of the vault"), tr("Models"));
    vault_ = AddFolder(*form_, "pdmVaultFolder", tr("Folder of the vault"), vault);
    copies_ = AddFolder(*form_, "pdmFolder", tr("Folder for the copies"), copies);
    user_ = AddLogin(*form_, "pdmUser", tr("Your user name"), QString());
    password_ = AddPassword(*form_, "pdmPassword", tr("Password"));
    again_ = AddPassword(*form_, "pdmPasswordAgain", tr("Password again"));
    network_ = new QCheckBox(tr("Let other computers in the network connect"), this);
    network_->setObjectName(QStringLiteral("pdmNetwork"));
    form_->addRow(network_);
    AddNote(*form_, tr("The vault keeps every version of every file. You work on copies in the other folder. Do not change the folder "
                       "of the vault yourself, and back it up often. The firewall of this computer may ask about other computers."));
    Finish();
    user_->setFocus();
}

QString PdmServerDialog::Problem() const {
    if (const auto problem = NameProblem(name_->text().trimmed().toStdString())) {
        return QString::fromStdString(*problem);
    }
    if (user_->text().trimmed().isEmpty()) {
        return tr("Give your user name.");
    }
    if (const QString problem = PasswordProblem(*password_, *again_); !problem.isEmpty()) {
        return problem;
    }
    for (const auto* folder : {vault_, copies_}) {
        if (const QString problem = FolderProblem(*folder); !problem.isEmpty()) {
            return problem;
        }
    }
    const QString vault = QDir::cleanPath(QDir::fromNativeSeparators(vault_->text())) + QLatin1Char('/');
    const QString copies = QDir::cleanPath(QDir::fromNativeSeparators(copies_->text())) + QLatin1Char('/');
    return vault.startsWith(copies, Qt::CaseInsensitive) || copies.startsWith(vault, Qt::CaseInsensitive)
               ? tr("Keep the vault and the copies in separate folders.")
               : QString();
}

QString PdmServerDialog::Name() const { return name_->text().trimmed(); }
QString PdmServerDialog::User() const { return user_->text().trimmed(); }
QString PdmServerDialog::Password() const { return password_->text(); }
QString PdmServerDialog::Vault() const { return QDir::cleanPath(QDir::fromNativeSeparators(vault_->text())); }
QString PdmServerDialog::Copies() const { return QDir::cleanPath(QDir::fromNativeSeparators(copies_->text())); }
bool PdmServerDialog::Network() const { return network_->isChecked(); }

PdmNewFileDialog::PdmNewFileDialog(const QString& vault, const QString& name, const std::vector<Folder>& folders, Id folder, Check problemWith,
                                   QWidget* parent)
    : PdmDialog("pdmNewFileDialog", tr("Save into the Vault %1").arg(vault), tr("Save"), parent), problemWith_(std::move(problemWith)) {
    name_ = AddText(*form_, "pdmNewName", tr("Name"), name);
    folder_ = new QComboBox(this);
    folder_->setObjectName(QStringLiteral("pdmNewFolder"));
    for (const auto& [id, path] : folders) {
        folder_->addItem(path.isEmpty() ? tr("(top of the vault)") : path, path);
        if (id == folder) {
            folder_->setCurrentIndex(folder_->count() - 1);
        }
    }
    form_->addRow(tr("Folder of the vault"), folder_);
    comment_ = AddComment(*form_);
    keep_ = AddKeep(*form_, tr("Keep the file checked out, to go on working"), true);
    Finish();
    name_->selectAll();
    name_->setFocus();
}

QString PdmNewFileDialog::Problem() const { return Name().isEmpty() ? tr("Type a name.") : problemWith_(Name(), FolderPath()); }
QString PdmNewFileDialog::Name() const { return name_->text().trimmed(); }
QString PdmNewFileDialog::FolderPath() const { return folder_->currentData().toString(); }
QString PdmNewFileDialog::Comment() const { return comment_->toPlainText().trimmed(); }
bool PdmNewFileDialog::Keeps() const { return keep_->isChecked(); }

PdmCheckInDialog::PdmCheckInDialog(const QString& title, const QString& acceptText, const std::vector<Row>& rows, bool keep, QWidget* parent)
    : PdmDialog("pdmCheckInDialog", title, acceptText, parent) {
    files_ = new QTableWidget(static_cast<int>(rows.size()), 1, this);
    files_->setObjectName(QStringLiteral("pdmFiles"));
    files_->horizontalHeader()->hide();
    files_->verticalHeader()->hide();
    files_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    files_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    files_->setSelectionMode(QAbstractItemView::NoSelection);
    files_->setShowGrid(false);
    for (int i = 0; i < files_->rowCount(); ++i) {
        const auto& row = rows[static_cast<std::size_t>(i)];
        auto* item = new QTableWidgetItem(row.path);
        item->setCheckState(Qt::Checked);
        item->setFlags(row.optional ? Qt::ItemIsEnabled | Qt::ItemIsUserCheckable : Qt::ItemIsEnabled);
        files_->setItem(i, 0, item);
    }
    form_->addRow(files_);
    comment_ = AddComment(*form_);
    keep_ = AddKeep(*form_, tr("Keep the files checked out, to go on working"), keep);
    Finish();
    comment_->setFocus();
}

bool PdmCheckInDialog::IsChosen(int row) const { return files_->item(row, 0)->checkState() == Qt::Checked; }
QString PdmCheckInDialog::Comment() const { return comment_->toPlainText().trimmed(); }
bool PdmCheckInDialog::Keeps() const { return keep_->isChecked(); }

PdmPasswordDialog::PdmPasswordDialog(const QString& user, bool own, QWidget* parent)
    : PdmDialog("pdmPasswordDialog", tr("Password of %1").arg(user), tr("Change"), parent) {
    if (own) {
        old_ = AddPassword(*form_, "pdmOldPassword", tr("Old password"));
    }
    password_ = AddPassword(*form_, "pdmPassword", tr("New password"));
    again_ = AddPassword(*form_, "pdmPasswordAgain", tr("Password again"));
    Finish();
}

QString PdmPasswordDialog::Problem() const { return PasswordProblem(*password_, *again_); }
QString PdmPasswordDialog::Old() const { return old_ ? old_->text() : QString(); }
QString PdmPasswordDialog::Password() const { return password_->text(); }

PdmUsersDialog::PdmUsersDialog(PdmSession& session, QWidget* parent)
    : PdmDialog("pdmUsersDialog", tr("Users of the Vault"), {}, parent), session_(session) {
    resize(560, 420);
    table_ = new QTableWidget(0, 3, this);
    table_->setObjectName(QStringLiteral("pdmUsers"));
    table_->setHorizontalHeaderLabels({tr("User"), tr("May"), tr("Can sign in")});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->setColumnWidth(1, 220);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    form_->addRow(table_);
    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text, auto run) {
        auto* made = new QPushButton(text, this);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        connect(made, &QPushButton::clicked, this, run);
        row->addWidget(made);
    };
    button("pdmAddUser", tr("Add User..."), [this]() {
        const QString name = QInputDialog::getText(this, tr("Add User"), tr("User name"), QLineEdit::Normal, {}, nullptr, {}, kAsTyped).trimmed();
        if (name.isEmpty()) {
            return;
        }
        PdmPasswordDialog password(name, false, this);
        if (password.exec() == QDialog::Accepted) {
            Send([user = UserInfo{name.toStdString(), Role::Editor, true}, secret = password.Password().toStdString()](
                     PdmSession::Access& access) { access.client->AddUser(user, secret); },
                 tr("Added %1. Tell them the password, and they can change it under Server Info.").arg(name));
        }
    });
    button("pdmResetPassword", tr("New Password..."), [this]() {
        const int line = table_->currentRow();
        if (line < 0) {
            Say(tr("Select a user first."), true);
            return;
        }
        const QString name = table_->item(line, 0)->text();
        PdmPasswordDialog password(name, false, this);
        if (password.exec() == QDialog::Accepted) {
            Send([user = name.toStdString(), secret = password.Password().toStdString()](PdmSession::Access& access) {
                access.client->SetPassword(user, {}, secret);
                if (user == access.login.user) {
                    access.login.password = secret;
                }
            }, tr("Changed the password of %1.").arg(name));
        }
    });
    row->addStretch();
    form_->addRow(row);
    state_ = AddNote(*form_, {});
    state_->setObjectName(QStringLiteral("pdmUsersState"));
    Finish();
    Load();
}

void PdmUsersDialog::Say(const QString& text, bool problem) {
    state_->setText(text);
    QString style;
    if (problem) {
        style = QStringLiteral("color: %1").arg(CurrentTheme().error.name());
    }
    state_->setStyleSheet(style);
}

void PdmUsersDialog::Load() {
    const QPointer<PdmUsersDialog> self(this);
    session_.Run<std::vector<UserInfo>>(
        {}, [](PdmSession::Access& access) { return access.client->Users(); },
        [self](const std::vector<UserInfo>& users) {
            if (self) {
                self->Show(users);
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->Say(QString::fromUtf8(problem.what()), true);
            }
        });
}

void PdmUsersDialog::Send(std::function<void(PdmSession::Access&)> work, const QString& done) {
    const QPointer<PdmUsersDialog> self(this);
    session_.Run<bool>(
        {}, [work = std::move(work)](PdmSession::Access& access) { work(access); return true; },
        [self, done](bool) {
            if (self) {
                self->Say(done, false);
                self->Load();
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->Say(QString::fromUtf8(problem.what()), true);
                self->Load(); // Shows again what the server has
            }
        });
}

void PdmUsersDialog::Show(const std::vector<UserInfo>& users) {
    const QStringList roles{tr("View and get files"), tr("Change files"), tr("Change and release files"), tr("Do everything")};
    table_->setRowCount(0);
    table_->setRowCount(static_cast<int>(users.size()));
    for (int i = 0; i < table_->rowCount(); ++i) {
        const auto& user = users[static_cast<std::size_t>(i)];
        const QString name = QString::fromStdString(user.name);
        table_->setItem(i, 0, new QTableWidgetItem(name));
        auto* role = new QComboBox(table_);
        role->setObjectName(QStringLiteral("role:") + name);
        role->addItems(roles);
        role->setCurrentIndex(static_cast<int>(user.role));
        table_->setCellWidget(i, 1, role);
        auto* active = new QCheckBox(table_);
        active->setObjectName(QStringLiteral("active:") + name);
        active->setChecked(user.active);
        table_->setCellWidget(i, 2, active);
        const auto change = [this, user, role, active, name]() {
            UserInfo changed = user;
            changed.role = static_cast<Role>(role->currentIndex());
            changed.active = active->isChecked();
            Send([changed](PdmSession::Access& access) { access.client->ChangeUser(changed); }, tr("Changed %1.").arg(name));
        };
        connect(role, &QComboBox::activated, this, change);
        connect(active, &QCheckBox::clicked, this, change);
    }
}

} // namespace spark3d::ui::desktop
