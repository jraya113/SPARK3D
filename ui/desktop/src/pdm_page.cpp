#include "pdm_page.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "file_preview.hpp"
#include "finger_lists.hpp"
#include "own_files.hpp"
#include "pdm_dialogs.hpp"
#include "pdm_branches.hpp"
#include "pdm_comments.hpp"
#include "pdm_copies.hpp"
#include "pdm_model_compare.hpp"
#include "pdm_design_copy.hpp"
#include "pdm_file_menu.hpp"
#include "pdm_finder.hpp"
#include "pdm_instructions.hpp"
#include "pdm_items.hpp"
#include "pdm_mail.hpp"
#include "pdm_manufacturing.hpp"
#include "pdm_orders.hpp"
#include "pdm_pictures.hpp"
#include "pdm_production.hpp"
#include "pdm_rules.hpp"
#include "pdm_property_edit.hpp"
#include "pdm_release_files.hpp"
#include "pdm_storage.hpp"
#include "pdm_structure.hpp"
#include "pdm_tasks.hpp"
#include "pdm_views.hpp"
#include "settings.hpp"
#include "typed_text.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/services/pdm/google_account.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QBoxLayout>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>

#include <algorithm>
#include <map>
#include <set>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr int kLookEvery = 20'000; // Milliseconds
constexpr int kIdRole = PdmFolders::kIdRole;
constexpr int kRest = 350; // Milliseconds that the pointer stays on a file before its preview comes
constexpr std::int64_t kMostForPreview = 100 * 1024 * 1024; // Bytes, of a file and all its parts

enum Column { kName, kType, kFolder, kVersion, kRevision, kState, kUser, kHere, kTime, kBy, kComment, kNumber };

QString Q(const std::string& text) { return QString::fromStdString(text); }
QString Q(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }

QString When(std::int64_t time) {
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(time), QLocale::ShortFormat);
}

QString SizeText(std::int64_t bytes) { return QLocale().formattedDataSize(bytes); }

QString CountText(int files) { return files == 1 ? PdmPage::tr("1 file") : PdmPage::tr("%1 files").arg(files); }

QString StateText(State state) { return Q(NameOf(state)); }

/// What a file is. Other programs' files go by the ending of their name.
QString TypeText(const FileInfo& file) {
    switch (services::pdm::KindOf(file)) {
    case package::OwnFile::Drawing: return PdmPage::tr("Drawing");
    case package::OwnFile::Presentation: return PdmPage::tr("Presentation");
    case package::OwnFile::Assembly: return PdmPage::tr("Assembly");
    case package::OwnFile::None: break;
    default: return PdmPage::tr("Part");
    }
    if (package::IsInstruction(file.name)) {
        return PdmPage::tr("Instruction");
    }
    const QString ending = QFileInfo(Q(file.name)).suffix();
    return ending.isEmpty() ? PdmPage::tr("File") : ending.toUpper();
}

QString HereText(LocalState state) {
    switch (state) {
    case LocalState::Missing: return PdmPage::tr("Not here");
    case LocalState::Current: return PdmPage::tr("Up to date");
    case LocalState::Outdated: return PdmPage::tr("Older version");
    case LocalState::Changed: return PdmPage::tr("Changed, not checked in");
    case LocalState::Unlocked: return PdmPage::tr("Changed without check-out");
    }
    return {};
}

/// The folder of a path in the vault. Empty for the top.
QString FolderOf(const QString& path) {
    const auto slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : path.left(slash);
}

QTableWidgetItem* Cell(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setToolTip(text);
    return item;
}

QTableWidgetItem* Number(qint64 value) {
    auto* item = new QTableWidgetItem;
    item->setData(Qt::DisplayRole, value); // Sorts as a number
    item->setTextAlignment(Qt::AlignCenter);
    return item;
}

/// Shows a time as text, and sorts it as a number.
class TimeItem final : public QTableWidgetItem {
public:
    explicit TimeItem(std::int64_t time) : QTableWidgetItem(When(time)), time_(time) {}
    bool operator<(const QTableWidgetItem& other) const override {
        const auto* time = dynamic_cast<const TimeItem*>(&other);
        return time ? time_ < time->time_ : QTableWidgetItem::operator<(other);
    }

private:
    std::int64_t time_;
};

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

std::string ThisComputer() {
#ifdef Q_OS_ANDROID
    // Every device calls itself localhost there, so this one gets a name of its own.
    auto settings = Settings();
    const QString key = QStringLiteral("pdm/device");
    if (!settings.contains(key)) {
        settings.setValue(key, QStringLiteral("android-%1").arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0')));
    }
    return settings.value(key).toString().toStdString();
#else
    return QSysInfo::machineHostName().toStdString();
#endif
}

/// Where the fingerprint of a server is remembered.
QString KnownKey(const ServerAddress& address) {
    return QStringLiteral("pdm/known/") + QString::fromLatin1(QUrl::toPercentEncoding(ToText(address).toLower()));
}

bool IsCopyOf(const QString& file, const std::filesystem::path& other) {
    return !file.isEmpty() && QFileInfo(file) == QFileInfo(Q(other));
}

} // namespace

PdmPage::PdmPage(PdmHost host, QWidget* parent) : QWidget(parent), host_(std::move(host)) {
    TakeVaultPartsFromFiles();
    setObjectName(QStringLiteral("pdmPage"));
    setAttribute(Qt::WA_StyledBackground);
    Build();
    timer_ = new QTimer(this);
    timer_->setInterval(kLookEvery);
    connect(timer_, &QTimer::timeout, this, &PdmPage::Look);
    connect(&session_, &PdmSession::BusyChanged, this, [this]() {
        const QString busy = session_.Busy();
        busy_->setVisible(!busy.isEmpty());
        busyText_->setText(busy);
        emit StateChanged();
    });
    connect(&session_, &PdmSession::Progress, busyText_, &QLabel::setText);
    finder_ = std::make_unique<PdmFinder>(*this);
    pictures_ = new PdmListPictures(session_, *table_, kIdRole, this);
    pictures_->FitRows();
    connect(showsPictures_, &QToolButton::toggled, this, [this](bool on) {
        pictures_->SetOn(on);
        UseByTouch(rowHeight_);
    });
    releases_ = new PdmReleaseFiles(session_, this);
    connect(releases_, &PdmReleaseFiles::Message, this, &PdmPage::Tell);
    connect(releases_, &PdmReleaseFiles::Made, this, &PdmPage::ReloadSoon);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && isVisible() && session_.IsIdle()) {
            ReloadSoon(); // Another program may have saved a file here.
        }
    });
    Disconnect({});
}

PdmPage::~PdmPage() = default;

QTableWidget* PdmPage::MakeTable(const char* name, const QStringList& headers, int wide, QWidget* parent) {
    auto* table = new QTableWidget(0, static_cast<int>(headers.size()), parent);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 8);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->horizontalHeader()->setSectionResizeMode(wide, QHeaderView::Stretch);
    return table;
}

void PdmPage::Build() {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(12, 10, 12, 8);
    auto* top = new QHBoxLayout;
    title_ = new QLabel(this);
    title_->setObjectName(QStringLiteral("homeHeading"));
    top->addWidget(title_, 1);
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("pdmSearch"));
    search_->setPlaceholderText(tr("Search names, comments and properties"));
    search_->setClearButtonEnabled(true);
    search_->setFixedWidth(300);
    showsPictures_ = new QToolButton(this);
    showsPictures_->setObjectName(QStringLiteral("pdmShowsPictures"));
    showsPictures_->setText(tr("Pictures"));
    showsPictures_->setToolTip(tr("Shows a small picture of each file in the list"));
    showsPictures_->setCheckable(true);
    showsPictures_->setChecked(PdmListPictures::IsOn());
    auto* waiting = new QToolButton(this);
    waiting->setObjectName(QStringLiteral("pdmWaitingCount"));
    waiting->setToolTip(tr("Shows what goes on only when you do something"));
    connect(waiting, &QToolButton::clicked, this, [this]() { Do(PdmCommand::Waiting); });
    tasks_ = new PdmTasks(session_, *waiting, this);
    connect(tasks_, &PdmTasks::Message, this, &PdmPage::Tell);
    top->addWidget(waiting);
    top->addWidget(showsPictures_);
    top->addWidget(search_);
    column->addLayout(top);

    welcome_ = new QLabel(this);
    welcome_->setObjectName(QStringLiteral("pdmWelcome"));
    welcome_->setAlignment(Qt::AlignCenter);
    welcome_->setWordWrap(true);
    welcome_->setTextFormat(Qt::PlainText);
    column->addWidget(welcome_, 1);

    auto* content = new QSplitter(Qt::Horizontal, this);
    content_ = content;
    tree_ = new QTreeWidget(content);
    tree_->setObjectName(QStringLiteral("pdmFolders"));
    tree_->setHeaderHidden(true);
    auto* right = new QSplitter(Qt::Vertical, content);
    table_ = MakeTable("pdmTable",
                       {tr("Name"), tr("Type"), tr("Folder"), tr("Version"), tr("Revision"), tr("State"), tr("Checked out by"), tr("On this computer"),
                        tr("Changed"), tr("By"), tr("Comment"), tr("Part number")},
                       kComment, right);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    const int widths[] = {200, 90, 140, 70, 75, 80, 110, 160, 130, 90};
    for (int i = 0; i < kComment; ++i) {
        table_->setColumnWidth(i, widths[i]);
    }
    table_->setColumnWidth(kNumber, 110);
    table_->horizontalHeader()->moveSection(kNumber, kType); // Beside the name
    table_->setSortingEnabled(true);
    table_->sortByColumn(kName, Qt::AscendingOrder);
    table_->viewport()->installEventFilter(this);
    table_->viewport()->setMouseTracking(true);
    auto* below = new QSplitter(Qt::Horizontal, right);
    tabs_ = new QTabWidget(below);
    tabs_->setObjectName(QStringLiteral("pdmDetails"));
    properties_ = MakeTable("pdmProperties", {tr("Property"), tr("Value")}, 1, tabs_);
    properties_->setColumnWidth(0, 180);
    versions_ = MakeTable("pdmVersions", {tr("Version"), tr("Revision"), tr("Date"), tr("By"), tr("Size"), tr("Comment")}, 5, tabs_);
    versions_->setSelectionMode(QAbstractItemView::SingleSelection);
    versions_->setColumnWidth(2, 150);
    const QStringList links{tr("File"), tr("Used version"), tr("Latest version"), tr("Revision"), tr("State"), tr("Quantity")};
    uses_ = MakeTable("pdmUses", links + QStringList{tr("Takes")}, 0, tabs_);
    usedIn_ = MakeTable("pdmUsedIn", links, 0, tabs_);
    history_ = MakeTable("pdmHistory", {tr("Date"), tr("By"), tr("What"), tr("Details")}, 3, tabs_);
    history_->setColumnWidth(0, 150);
    history_->setColumnWidth(2, 160);
    tabs_->addTab(properties_, tr("Properties"));
    tabs_->addTab(versions_, tr("Versions"));
    tabs_->addTab(uses_, tr("Uses"));
    tabs_->addTab(usedIn_, tr("Used In"));
    tabs_->addTab(history_, tr("History"));
    instructions_ = new PdmInstructions(session_, *tabs_, this);
    connect(instructions_, &PdmInstructions::Open, this, &PdmPage::OpenFromVault);
    preview_ = new PdmPreview(below);
    below->setStretchFactor(0, 1);
    below->setSizes({620, 280});
    right->setStretchFactor(0, 3);
    right->setStretchFactor(1, 2);
    content->setStretchFactor(1, 1);
    content->setSizes({210, 900});
    column->addWidget(content, 1);

    busy_ = new QWidget(this);
    auto* line = new QHBoxLayout(busy_);
    line->setContentsMargins(0, 0, 0, 0);
    busyText_ = new QLabel(busy_);
    busyText_->setTextFormat(Qt::PlainText);
    line->addWidget(busyText_, 1);
    auto* bar = new QProgressBar(busy_);
    bar->setRange(0, 0);
    bar->setTextVisible(false);
    bar->setFixedSize(160, 12);
    line->addWidget(bar);
    auto* cancel = new QPushButton(tr("Cancel"), busy_);
    cancel->setObjectName(QStringLiteral("pdmCancel"));
    connect(cancel, &QPushButton::clicked, this, [this]() { session_.Cancel(); });
    line->addWidget(cancel);
    busy_->hide();
    column->addWidget(busy_);

    resting_ = new QTimer(this);
    resting_->setSingleShot(true);
    resting_->setInterval(kRest);
    connect(resting_, &QTimer::timeout, this, [this]() { ShowPreview(pointed_); });

    auto* typing = new QTimer(this);
    typing->setSingleShot(true);
    typing->setInterval(300);
    typed_ = new TypedText(*search_);
    connect(typed_, &TypedText::Changed, typing, qOverload<>(&QTimer::start));
    connect(typing, &QTimer::timeout, this, [this]() {
        const bool any = !typed_->Text().trimmed().isEmpty();
        if (any) {
            view_ = View::Search;
        } else if (view_ == View::Search) {
            view_ = View::Folder;
        } else {
            return;
        }
        Reload();
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* item) {
        if (!item) {
            return;
        }
        const Id id = item->data(0, kIdRole).toLongLong();
        if (id == PdmFolders::kArchive) {
            return; // Only its folders have files.
        }
        view_ = id == PdmFolders::kCheckedOut ? View::CheckedOut : id == PdmFolders::kDeleted ? View::Deleted : id <= PdmFinder::kFound ? View::Found : View::Folder;
        if (view_ == View::Found) {
            finder_->Choose(id);
        }
        folder_ = std::max<Id>(id, 0);
        const QSignalBlocker quiet(search_);
        search_->clear();
        Reload();
    });
    connect(table_, &QTableWidget::itemSelectionChanged, this, &PdmPage::Changed);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        if (table_->itemAt(at)) {
            ShowPdmFileMenu(*this, *table_->viewport(), at);
        }
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this]() {
        if (Can(PdmCommand::Open)) {
            Do(PdmCommand::Open);
        }
    });
}

void PdmPage::UseByTouch(int rowHeight) {
    rowHeight_ = rowHeight;
    const bool touch = rowHeight > 0;
    for (auto* table : {table_, properties_, versions_, uses_, usedIn_, history_}) {
        table->verticalHeader()->setDefaultSectionSize(touch ? rowHeight : table->fontMetrics().height() + 8);
        for (int i = 0; i < table->rowCount(); ++i) {
            table->setRowHeight(i, table->verticalHeader()->defaultSectionSize());
        }
        UseByFinger(*table, touch);
    }
    pictures_->FitRows();
    showsPictures_->setMinimumHeight(touch ? rowHeight : 0);
    table_->viewport()->setMouseTracking(!touch); // A finger does not rest over the list.
    // A finger has no Ctrl key, so each tap adds or takes away one file.
    table_->setSelectionMode(touch ? QAbstractItemView::MultiSelection : QAbstractItemView::ExtendedSelection);
    tree_->setStyleSheet(touch ? QStringLiteral("QTreeView::item { min-height: %1px; }").arg(rowHeight) : QString());
    UseByFinger(*tree_, touch);
    search_->setMinimumHeight(touch ? rowHeight : 0);
    // Narrower, so that the names, the state and who works on a file fit beside the folders.
    table_->setColumnHidden(kBy, touch);
    table_->setColumnHidden(kRevision, touch);
    if (touch) {
        table_->setColumnWidth(kUser, std::max(table_->columnWidth(kUser), table_->horizontalHeader()->sectionSizeHint(kUser)));
    }
}

void PdmPage::Tell(const QString& text) {
    if (!text.isEmpty()) {
        emit Message(text);
    }
}

void PdmPage::Fail(const Problem& problem) {
    whenConnected_ = nullptr;
    const QString reason = QString::fromUtf8(problem.what());
    if (problem.What() == Problem::Kind::SignIn && connected_) {
        Disconnect(reason);
    }
    emit Refused(reason);
}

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
    last.folder = ToPath(settings.value(QStringLiteral("pdm/folder"), DefaultFolder(tr("SPARK3D Copies"))).toString());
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
    const QString copies = settings.value(QStringLiteral("pdm/folder"), DefaultFolder(tr("SPARK3D Copies"))).toString();
    PdmServerDialog dialog(DefaultFolder(tr("SPARK3D Vault")), copies, this);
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
    root_ = root;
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

// ---------------------------------------------------------------------------------------------
// Lists

void PdmPage::ReloadSoon() {
    if (connected_ && !reloadSoon_) {
        reloadSoon_ = true;
        QTimer::singleShot(0, this, [this]() {
            reloadSoon_ = false;
            Reload();
        });
    }
}

void PdmPage::Look() {
    if (!connected_ || looking_ || !session_.IsIdle()) {
        return;
    }
    looking_ = true;
    session_.Run<Id>(
        {}, [](PdmSession::Access& access) { return access.client->LastChange(); },
        [this](Id change) {
            looking_ = false;
            if (change != change_) {
                Reload();
            }
        },
        [this](const Problem& problem) {
            looking_ = false;
            if (connected_) {
                title_->setText(tr("%1 (no connection)").arg(Q(vault_.name)));
                if (problem.What() == Problem::Kind::SignIn) {
                    Fail(problem);
                }
            }
        });
}

void PdmPage::Reload() {
    if (!connected_) {
        return;
    }
    const int number = ++listing_;
    session_.Run<Listing>(
        {},
        [view = view_, folder = folder_, text = typed_->Text().trimmed().toStdString(), find = finder_->Files()](PdmSession::Access& access) {
            Listing listing;
            auto& client = *access.client;
            listing.change = client.LastChange(); // First, so that nothing between the calls is missed
            listing.folders = client.Folders();
            std::vector<FileInfo> files;
            switch (view) {
            case View::Folder:
                if (folder == 0 || std::ranges::any_of(listing.folders, [&](const auto& other) { return other.id == folder; })) {
                    files = client.FilesIn(folder);
                }
                break;
            case View::Search: files = client.Search(text); break;
            case View::Found: files = find(client); break;
            case View::CheckedOut: files = client.CheckedOutFiles(); break;
            case View::Deleted: files = client.DeletedFiles(); break;
            }
            for (auto& file : files) {
                const auto here = view == View::Deleted ? LocalState::Missing : access.files->StateOf(file);
                listing.rows.push_back({std::move(file), here});
            }
            return listing;
        },
        [this, number](const Listing& listing) {
            if (number == listing_) {
                Show(listing);
            }
        },
        [this, number](const Problem& problem) {
            if (number == listing_ && connected_) {
                Fail(problem);
            }
        });
}

void PdmPage::Show(const Listing& listing) {
    title_->setText(Q(vault_.name));
    if (change_ != listing.change) {
        tasks_->Look();
        releases_->Look(vault_.id); // This computer can make the files of what others release.
    }
    change_ = listing.change;
    folders_.Set(listing.folders, me_.role);
    if (!folders_.Has(folder_)) {
        folder_ = 0; // Someone deleted it.
        ReloadSoon();
    }
    const Id line = view_ == View::CheckedOut ? PdmFolders::kCheckedOut : view_ == View::Deleted ? PdmFolders::kDeleted : view_ == View::Found ? finder_->Line() : folder_;
    folders_.Fill(*tree_, Q(vault_.name), finder_->Lines(), view_ == View::Search ? nullptr : &line);

    const auto selected = SelectedIds();
    {
        const QSignalBlocker quiet(table_);
        table_->setSortingEnabled(false);
        rows_ = listing.rows;
        table_->clearSelection();
        table_->setRowCount(static_cast<int>(rows_.size()));
        table_->setColumnHidden(kFolder, view_ == View::Folder);
        table_->setColumnHidden(kNumber, std::ranges::none_of(rows_, [](const Row& row) { return row.file.properties.contains(kNumberProperty); }));
        for (int i = 0; i < table_->rowCount(); ++i) {
            const auto& [file, here] = rows_[static_cast<std::size_t>(i)];
            auto* name = Cell(Q(file.name));
            name->setData(kIdRole, QVariant::fromValue(file.id));
            table_->setItem(i, kName, name);
            table_->setItem(i, kType, Cell(TypeText(file)));
            table_->setItem(i, kFolder, Cell(FolderOf(Q(file.path))));
            table_->setItem(i, kVersion, Number(file.version));
            auto* revision = Cell(Q(file.revision));
            revision->setTextAlignment(Qt::AlignCenter);
            table_->setItem(i, kRevision, revision);
            table_->setItem(i, kState, Cell(file.stage.empty() ? StateText(file.state) : Q(file.stage)));
            // The same user can have it on another device, where the changes are then.
            const bool isElsewhere = file.checkedOutBy == me_.name && !file.checkedOutBy.empty() && file.checkedOutOn != ThisComputer();
            auto* user = Cell(isElsewhere ? tr("%1 on %2").arg(Q(file.checkedOutBy), Q(file.checkedOutOn)) : Q(file.checkedOutBy));
            if (!file.checkedOutBy.empty()) {
                user->setToolTip(tr("%1 on %2, since %3").arg(Q(file.checkedOutBy), Q(file.checkedOutOn), When(file.checkedOutAt)));
            }
            table_->setItem(i, kUser, user);
            table_->setItem(i, kHere, Cell(HereText(here)));
            table_->setItem(i, kTime, new TimeItem(file.changedAt));
            table_->setItem(i, kBy, Cell(Q(file.changedBy)));
            table_->setItem(i, kComment, Cell(Q(file.comment)));
            const auto number = file.properties.find(kNumberProperty);
            table_->setItem(i, kNumber, Cell(number == file.properties.end() ? QString() : Q(number->second)));
        }
        table_->setSortingEnabled(true);
        auto* selection = table_->selectionModel();
        for (int i = 0; i < table_->rowCount(); ++i) {
            if (std::ranges::count(selected, table_->item(i, kName)->data(kIdRole).toLongLong()) != 0) {
                selection->select(table_->model()->index(i, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
        }
    }
    std::vector<FileInfo> files;
    for (const auto& row : rows_) {
        files.push_back(row.file);
    }
    pictures_->Show(files, MayEditSome());
    Changed();
    if (whenConnected_) {
        QTimer::singleShot(0, this, std::exchange(whenConnected_, nullptr)); // It can ask questions of its own.
    }
}

std::vector<const PdmPage::Row*> PdmPage::Selected() const {
    std::vector<const Row*> selected;
    for (const auto& index : table_->selectionModel()->selectedRows(kName)) {
        const Id id = index.data(kIdRole).toLongLong();
        const auto row = std::ranges::find_if(rows_, [id](const Row& other) { return other.file.id == id; });
        if (row != rows_.end()) {
            selected.push_back(&*row);
        }
    }
    return selected;
}

Role PdmPage::RoleHere() const {
    const auto selected = Selected();
    if (selected.empty()) {
        return view_ == View::Folder ? folders_.RoleIn(folder_) : me_.role;
    }
    Role role = Role::Administrator;
    for (const auto* row : selected) {
        role = std::min(role, folders_.RoleIn(row->file.folder));
    }
    return role;
}

std::vector<Id> PdmPage::SelectedIds() const {
    std::vector<Id> ids;
    for (const auto* row : Selected()) {
        ids.push_back(row->file.id);
    }
    return ids;
}

void PdmPage::Changed() {
    ShowDetails();
    pointed_ = 0;
    resting_->stop();
    ShowPreview(0);
    emit StateChanged();
}

void PdmPage::ClearDetails() {
    details_.reset();
    instructions_->Clear();
    for (auto* table : {properties_, versions_, uses_, usedIn_, history_}) {
        table->setRowCount(0);
    }
}

void PdmPage::ShowDetails() {
    const auto selected = Selected();
    const int number = ++asked_;
    if (selected.size() != 1) {
        ClearDetails();
        return;
    }
    session_.Run<FileDetails>(
        {}, [id = selected.front()->file.id](PdmSession::Access& access) { return access.client->Details(id); },
        [this, number](const FileDetails& details) {
            if (number == asked_) {
                Show(details);
            }
        },
        [this, number](const Problem& problem) {
            if (number == asked_) {
                ClearDetails();
                Fail(problem);
            }
        });
}

bool PdmPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == table_->viewport() && table_->viewport()->hasMouseTracking() &&
        (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave)) {
        Id now = 0;
        if (event->type() == QEvent::MouseMove) {
            const auto* mouse = static_cast<const QMouseEvent*>(event);
            const auto at = table_->indexAt(mouse->position().toPoint());
            now = mouse->buttons() == Qt::NoButton && at.isValid() ? at.siblingAtColumn(kName).data(kIdRole).toLongLong() : Id{0};
        }
        if (now != pointed_) {
            pointed_ = now;
            resting_->start();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PdmPage::ShowPreview(Id file) {
    const auto selected = Selected();
    const Id wanted = file != 0 ? file : selected.size() == 1 ? selected.front()->file.id : Id{0};
    const auto row = std::ranges::find_if(rows_, [wanted](const Row& other) { return other.file.id == wanted; });
    const int number = ++previewed_;
    if (wanted == 0 || row == rows_.end()) {
        previewOf_ = 0;
        preview_->Say({}, rows_.empty() ? QString() : tr("Select a file to see it here."));
        return;
    }
    const QString name = Q(row->file.name);
    const bool isNew = wanted != previewOf_;
    previewOf_ = wanted;
    if (row->file.deleted) {
        preview_->Say(name, tr("Restore the file to see it."));
        return;
    }
    if (!HasPreview(name)) {
        preview_->Say(name, tr("There is no preview for this kind of file."));
        return;
    }
    if (isNew) {
        preview_->Say(name, tr("Getting the file..."));
    }
    struct Found {
        QString key;
        std::vector<FetchItem> list;
        std::int64_t size = 0;
    };
    const auto fail = [this, number, name](const Problem& problem) {
        if (number == previewed_) {
            preview_->Say(name, tr("No preview. %1").arg(QString::fromUtf8(problem.what())));
        }
    };
    session_.Run<Found>(
        {},
        [wanted](PdmSession::Access& access) {
            Found found;
            found.list = access.client->FetchList({wanted});
            QCryptographicHash all(QCryptographicHash::Sha256);
            for (const auto& item : found.list) {
                all.addData(QByteArray::fromStdString(item.path + '\n' + item.content + '\n'));
                found.size += item.size;
            }
            found.key = QString::fromLatin1(all.result().toHex());
            return found;
        },
        [this, number, name, fail](const Found& found) {
            if (number != previewed_ || preview_->ShowKnown(name, found.key)) {
                return;
            }
            if (found.list.empty() || found.size > kMostForPreview) {
                preview_->Say(name, tr("This is too large for a preview. Open it to see it."));
                return;
            }
            session_.Run<PdmCopies>(
                {},
                [list = found.list](PdmSession::Access& access) { return CopyAside(*access.files, list); },
                [this, number, name, key = found.key](const PdmCopies& copies) {
                    if (number == previewed_) {
                        preview_->Make(name, key, copies);
                    }
                },
                fail);
        },
        fail);
}

void PdmPage::Show(const FileDetails& details) {
    const auto fill = [](QTableWidget* table, std::size_t count, const auto& row) {
        table->setRowCount(static_cast<int>(count));
        for (int i = 0; i < table->rowCount(); ++i) {
            int column = 0;
            for (auto* item : row(static_cast<std::size_t>(i))) {
                table->setItem(i, column++, item);
            }
        }
    };
    using Cells = std::vector<QTableWidgetItem*>;
    const int shown = versions_->currentRow() >= 0 && details_ && details_->file.id == details.file.id
                          ? versions_->item(versions_->currentRow(), 0)->data(Qt::DisplayRole).toInt()
                          : 0;
    details_ = details;
    instructions_->Show(details);
    const auto& file = details_->file;
    std::vector<std::pair<QString, QString>> facts{{tr("Path in the vault"), Q(file.path)}};
    const auto here = [this](const std::string& path) {
        const QString copy = HerePath(path);
        const QString place = QDir::toNativeSeparators(copy);
        return QFileInfo::exists(copy) ? place : tr("%1 (not on this device yet)").arg(place);
    };
    facts.emplace_back(tr("File on this device"), here(file.path));
    facts.emplace_back(tr("Size"), SizeText(file.size));
    for (const auto& [name, value] : file.properties) {
        facts.emplace_back(Q(name), Q(value));
    }
    if (!details_->releases.empty()) { // The newest comes first.
        const auto& release = details_->releases.front();
        QStringList names;
        for (const auto& made : release.files) {
            names << Q(made.name);
        }
        facts.emplace_back(tr("Files for production"), names.isEmpty() ? tr("None for revision %1").arg(Q(release.revision)) : names.join(QStringLiteral(", ")));
    }
    for (const auto& part : details_->uses) {
        facts.emplace_back(tr("Uses %1").arg(Q(part.path).section(QLatin1Char('/'), -1)), here(part.path));
    }
    fill(properties_, facts.size(), [&](std::size_t i) {
        Cells cells{Cell(facts[i].first), Cell(facts[i].second)};
        cells[0]->setToolTip(facts[i].first);
        cells[1]->setToolTip(facts[i].second); // Paths can be longer than the column.
        return cells;
    });
    fill(versions_, details_->versions.size(), [&](std::size_t i) {
        const auto& version = details_->versions[i];
        return Cells{Number(version.number), Cell(Q(version.revision) + (version.released ? tr(" (released)") : QString())), Cell(When(version.time)),
                     Cell(Q(version.author)), Cell(SizeText(version.size)), Cell(Q(version.comment))};
    });
    for (int i = 0; i < versions_->rowCount(); ++i) {
        if (versions_->item(i, 0)->data(Qt::DisplayRole).toInt() == shown) {
            versions_->selectRow(i);
        }
    }
    for (auto [table, links] : {std::pair{uses_, &details_->uses}, std::pair{usedIn_, &details_->usedIn}}) {
        fill(table, links->size(), [&, list = links](std::size_t i) {
            const auto& link = (*list)[i];
            Cells cells{Cell(Q(link.path)), Number(link.version), Number(link.latest), Cell(Q(link.revision)), Cell(StateText(link.state)),
                        Cell(QuantityText(link.quantity))};
            if (list == &details_->uses) {
                cells.push_back(Cell(FollowText(link)));
            }
            return cells;
        });
    }
    fill(history_, details_->history.size(), [&](std::size_t i) {
        const auto& event = details_->history[i];
        return Cells{Cell(When(event.time)), Cell(Q(event.user)), Cell(Q(event.action)), Cell(Q(event.detail))};
    });
    emit StateChanged();
}

// ---------------------------------------------------------------------------------------------
// Commands

bool PdmPage::Can(PdmCommand command) const {
    if (!session_.Busy().isEmpty()) {
        return false;
    }
    if (command == PdmCommand::Connect) {
        return true;
    }
    if (!connected_) {
        return false;
    }
    const auto selected = Selected();
    const bool any = !selected.empty();
    const bool one = selected.size() == 1;
    const bool deleted = view_ == View::Deleted;
    const auto all = [&](const auto& test) { return any && !deleted && std::ranges::all_of(selected, test); };
    const auto isMine = [this](const Row* row) { return row->file.checkedOutBy == me_.name; };
    const auto inState = [&](State state) { return all([state](const Row* row) { return row->file.state == state && row->file.checkedOutBy.empty(); }); };
    const auto mayMove = [&, role = RoleHere()](State to) {
        return all([&](const Row* row) { return row->file.checkedOutBy.empty() && Vault::MayMove(row->file.state, to, role); });
    };
    switch (command) {
    case PdmCommand::Connect:
    case PdmCommand::ServerInfo:
    case PdmCommand::Orders:
    case PdmCommand::Branches:
    case PdmCommand::Find:
    case PdmCommand::Waiting:
    case PdmCommand::Items:
    case PdmCommand::Refresh: return true;
    case PdmCommand::Users: return me_.role == Role::Administrator && !vault_.isCloud;
    case PdmCommand::FolderRights: return me_.role == Role::Administrator && !vault_.isCloud && view_ == View::Folder && folder_ != 0;
    case PdmCommand::Archive: return view_ == View::Folder && folders_.MayArchive(folder_);
    case PdmCommand::OwnState: return MayEdit() && all([](const Row* row) { return row->file.checkedOutBy.empty(); });
    case PdmCommand::VaultSettings:
    case PdmCommand::Storage: return me_.role == Role::Administrator;
    case PdmCommand::ProductionFiles: return one && !deleted && services::pdm::KindOf(selected.front()->file) != package::OwnFile::None;
    case PdmCommand::AddFiles:
    case PdmCommand::NewFolder: return MayEdit() && view_ == View::Folder;
    case PdmCommand::AddDocument: return MayEdit() && view_ == View::Folder;
    case PdmCommand::GetLatest: return any && !deleted;
    case PdmCommand::GetVersion: return one && !deleted;
    case PdmCommand::CheckOut: return MayEdit() && inState(State::InWork);
    case PdmCommand::CheckIn: return MayEdit() && all(isMine);
    case PdmCommand::UndoCheckOut:
        return MayEdit() && all([&](const Row* row) { return isMine(row) || (me_.role == Role::Administrator && !row->file.checkedOutBy.empty()); });
    case PdmCommand::Open: return one && !deleted;
    case PdmCommand::Place: return one && !deleted && package::IsModel(services::pdm::KindOf(selected.front()->file));
    case PdmCommand::ToInWork: return mayMove(State::InWork);
    case PdmCommand::ToReview: return mayMove(State::InReview);
    case PdmCommand::Release: return mayMove(State::Released);
    case PdmCommand::Obsolete: return mayMove(State::Obsolete);
    case PdmCommand::NewRevision: return MayEdit() && inState(State::Released);
    case PdmCommand::Rename: return MayEdit() && (one || (!any && folder_ != 0)) && !deleted;
    case PdmCommand::Move: return MayEdit() && one && !deleted;
    case PdmCommand::CopyDesign:
    case PdmCommand::EditProperties: return MayEdit() && any && !deleted;
#ifdef SPARK3D_HAS_SHAPE_FILES
    case PdmCommand::SameShape: return selected.size() <= 1 && !deleted;
#else
    case PdmCommand::SameShape: return false;
#endif
    case PdmCommand::Delete: return MayEdit() && (any || folder_ != 0) && !deleted;
    case PdmCommand::Restore: return MayEdit() && one && deleted;
    case PdmCommand::ShareView: return MayEdit() && !vault_.isCloud;
    case PdmCommand::Mail:
    case PdmCommand::SharedViews: return !vault_.isCloud;
    case PdmCommand::RollBack: return MayEdit() && one && !deleted && inState(State::InWork);
    case PdmCommand::ManufacturingList:
    case PdmCommand::PartsList: return one && !deleted && selected.front()->file.usesModels;
    case PdmCommand::WhatChanged: return one && !deleted && PdmModelCompareDialog::Takes(selected.front()->file);
    case PdmCommand::Comments:
    case PdmCommand::WhereUsed: return one && !deleted;
    case PdmCommand::PartVersions:
        return MayEdit() && one && !deleted && selected.front()->file.usesModels && (inState(State::InWork) || isMine(selected.front()));
    }
    return false;
}

void PdmPage::Do(PdmCommand command) {
    if (!Can(command)) {
        return;
    }
    const auto ids = SelectedIds();
    const auto count = static_cast<int>(ids.size());
    switch (command) {
    case PdmCommand::Connect:
        whenConnected_ = nullptr;
        Connect();
        break;
    case PdmCommand::Users: {
        PdmUsersDialog dialog(session_, this);
        dialog.exec();
        Reload();
        break;
    }
    case PdmCommand::ServerInfo: ShowServerInfo(); break;
    case PdmCommand::AddFiles: {
        std::vector<std::filesystem::path> files;
        for (const auto& file : files::OpenFileNames(this, tr("Add Files to the Vault"))) {
            files.push_back(ToPath(file));
        }
        if (!files.empty()) {
            AddFiles(files, {});
        }
        break;
    }
    case PdmCommand::AddDocument: {
        if (host_.documentFile().isEmpty() && PlaceForNew() == NewFile::Ready) {
            SaveNew(this);
            break;
        }
        if ((host_.documentFile().isEmpty() || host_.isModified()) && !host_.save()) {
            return;
        }
        const QString file = host_.documentFile();
        if (!file.isEmpty()) {
            AddFiles({ToPath(file)}, file);
        }
        break;
    }
    case PdmCommand::NewFolder: {
        const QString name = QInputDialog::getText(this, tr("New Folder"), tr("Name of the folder")).trimmed();
        if (!name.isEmpty()) {
            Send(tr("Making the folder"), [parent = folder_, text = name.toStdString()](PdmSession::Access& access) { access.client->AddFolder(parent, text); },
                 tr("Made the folder %1.").arg(name));
        }
        break;
    }
    case PdmCommand::GetLatest:
        Fetch(tr("Getting files"), [ids](Workspace& files) { return files.Get(ids); }, tr("Got %1, with all parts.").arg(CountText(count)));
        break;
    case PdmCommand::GetVersion: PickVersion(false); break;
    case PdmCommand::CheckOut:
        Fetch(tr("Checking out"), [ids](Workspace& files) { return files.CheckOut(ids); }, tr("Checked out %1.").arg(CountText(count)));
        break;
    case PdmCommand::CheckIn: CheckIn(); break;
    case PdmCommand::UndoCheckOut:
        if (QMessageBox::question(this, tr("Undo Check-Out"),
                                  tr("Give back %1? Changes since the check-out are lost.").arg(CountText(count))) == QMessageBox::Yes) {
            Fetch(tr("Undoing the check-out"), [ids](Workspace& files) { return files.UndoCheckOut(ids); }, tr("Gave back %1.").arg(CountText(count)), {},
                  true);
        }
        break;
    case PdmCommand::Open: UseSelected(host_.open); break;
    case PdmCommand::Place: UseSelected(host_.place); break;
    case PdmCommand::ToInWork: ChangeState(State::InWork); break;
    case PdmCommand::ToReview: ChangeState(State::InReview); break;
    case PdmCommand::Release: ChangeState(State::Released); break;
    case PdmCommand::Obsolete: ChangeState(State::Obsolete); break;
    case PdmCommand::NewRevision:
        if (const auto comment = AskComment(tr("New Revision"), tr("What is the new revision for?"))) {
            Send(tr("Starting the revision"),
                 [ids, text = comment->toStdString()](PdmSession::Access& access) { access.client->Revise(ids, text); },
                 tr("Started a new revision of %1. Check out what you want to change.").arg(CountText(count)));
        }
        break;
    case PdmCommand::Refresh:
        Reload();
        releases_->Look(vault_.id);
        break;
    case PdmCommand::Rename: Rename(); break;
    case PdmCommand::Move: Move(); break;
    case PdmCommand::CopyDesign: CopyDesign(); break;
    case PdmCommand::EditProperties: EditProperties(); break;
    case PdmCommand::Comments: ShowComments(Selected().front()->file); break;
    case PdmCommand::Waiting: ShowTasks(); break;
    case PdmCommand::WhatChanged: PdmModelCompareDialog(session_, Selected().front()->file, this).exec(); break;
    case PdmCommand::Items: PdmItemsDialog(session_, MayEditSome(), this).exec(); break;
    case PdmCommand::ManufacturingList: PdmManufacturingDialog(session_, Selected().front()->file, MayEditSome(), this).exec(); break;
    case PdmCommand::Find:
        if (finder_->Ask(this)) {
            ShowFound();
        } else {
            Reload(); // The saved searches can be others now.
        }
        break;
    case PdmCommand::SameShape:
        if (finder_->AskSameShape(count == 0 ? std::nullopt : std::optional(Selected().front()->file), this)) {
            ShowFound();
        }
        break;
    case PdmCommand::Delete: Delete(); break;
    case PdmCommand::Restore:
        Send(tr("Restoring"), [id = ids.front()](PdmSession::Access& access) { access.client->RestoreFile(id); },
             tr("Restored %1.").arg(Q(Selected().front()->file.path)));
        break;
    case PdmCommand::RollBack: PickVersion(true); break;
    case PdmCommand::ShareView: ShareView(); break;
    case PdmCommand::SharedViews: ShowViews(0); break;
    case PdmCommand::PartsList:
    case PdmCommand::WhereUsed: {
        using Kind = PdmStructureDialog::Kind;
        PdmStructureDialog dialog(session_, Selected().front()->file, command == PdmCommand::PartsList ? Kind::Parts : Kind::WhereUsed, MayEdit(), this);
        dialog.exec();
        break;
    }
    case PdmCommand::PartVersions: SetPartVersions(); break;
    case PdmCommand::Branches:
    case PdmCommand::Orders: {
        std::vector<FileInfo> files;
        if (view_ != View::Deleted) {
            for (const Row* row : Selected()) {
                files.push_back(row->file);
            }
        }
        if (command == PdmCommand::Branches) {
            PdmBranchesDialog dialog(session_, MayEditSome(), std::move(files), this);
            dialog.exec();
            if (dialog.FolderToShow() != 0) {
                GoTo(dialog.FolderToShow());
            } else {
                Reload();
            }
            break;
        }
        PdmOrdersDialog dialog(session_, folders_.HighestRole(), std::move(files), this);
        dialog.exec();
        Reload();
        releases_->Look(vault_.id);
        break;
    }
    case PdmCommand::ProductionFiles: {
        PdmProductionDialog dialog(session_, *releases_, Selected().front()->file, RoleHere() >= Role::Approver, this);
        dialog.exec();
        break;
    }
    case PdmCommand::VaultSettings: ShowSettings(); break;
    case PdmCommand::Mail: PdmMailDialog(session_, me_.role == Role::Administrator, this).exec(); break;
    case PdmCommand::FolderRights:
        PdmFolderRightsDialog(session_, folder_, folders_.Path(folder_), this).exec();
        Reload();
        break;
    case PdmCommand::Archive: ArchiveFolder(); break;
    case PdmCommand::OwnState: SetOwnState(); break;
    case PdmCommand::Storage: {
        PdmStorageDialog dialog(session_, vault_.isCloud, this);
        dialog.exec();
        Reload();
        break;
    }
    }
}

void PdmPage::UseSelected(std::function<void(const QString& file)> use) {
    if (!Can(PdmCommand::Open)) {
        return;
    }
    const auto& file = Selected().front()->file;
    // Its parts can be missing although the file itself is here.
    Fetch(tr("Getting %1").arg(Q(file.name)), [ids = SelectedIds()](Workspace& files) { return files.Get(ids); }, {},
          [local = HerePath(file.path), use = std::move(use)]() { use(local); });
}

void PdmPage::OpenFromVault(Id file, const QString& path) {
    Fetch(tr("Getting %1").arg(path), [file](Workspace& files) { return files.Get({file}); }, {},
          [this, path]() { host_.open(root_ + QLatin1Char('/') + path); });
}

void PdmPage::Ask(std::function<std::string(PdmSession::Access&)> work, std::function<void(const std::string&)> done, std::function<void(const QString&)> failed) {
    session_.Run<std::string>({}, std::move(work), std::move(done), [failed = std::move(failed)](const Problem& problem) { failed(QString::fromUtf8(problem.what())); });
}

void PdmPage::DescribeShapes(const std::vector<std::string>& endings, std::function<std::string(const std::filesystem::path&)> describe,
                             std::function<bool(const std::string&)> isKnown, std::function<void(const std::vector<ShapeInfo>&)> done,
                             std::function<void(const QString&)> failed) {
    session_.Run<std::vector<ShapeInfo>>(
        tr("Looking at the shapes in the vault"),
        [this, endings, describe = std::move(describe), isKnown = std::move(isKnown), mayStore = MayEditSome()](PdmSession::Access& access) {
            auto shapes = access.client->Shapes(endings);
            std::map<std::string, std::string> fresh; // By contents, because copies of a file have the same
            std::map<std::string, std::string> unsaved;
            const auto save = [&]() {
                if (mayStore && !unsaved.empty()) {
                    access.client->StoreShapes(unsaved);
                }
                unsaved.clear();
            };
            const QTemporaryDir folder;
            if (!folder.isValid()) {
                throw VaultError("There is no place for temporary files. " + folder.errorString().toStdString());
            }
            for (std::size_t i = 0; i < shapes.size(); ++i) {
                auto& shape = shapes[i];
                emit ShapeProgress(static_cast<int>(i), static_cast<int>(shapes.size()));
                if (isKnown(shape.shape)) {
                    continue;
                }
                auto known = fresh.find(shape.content);
                if (known == fresh.end()) {
                    const auto name = std::filesystem::path(std::u8string(shape.path.begin(), shape.path.end())).extension();
                    auto copy = ToPath(folder.path()) / ("shape" + std::to_string(i));
                    copy += name;
                    access.client->Download(shape.content, copy);
                    known = fresh.emplace(shape.content, describe(copy)).first;
                    unsaved.insert(*known);
                    std::error_code left;
                    std::filesystem::remove(copy, left);
                    if (unsaved.size() >= 20) {
                        save(); // Stopping the search does not lose these.
                    }
                }
                shape.shape = known->second;
            }
            save();
            return shapes;
        },
        std::move(done), [failed = std::move(failed)](const Problem& problem) { failed(QString::fromUtf8(problem.what())); });
}

void PdmPage::SetPartVersions() {
    session_.Run<FileDetails>(
        tr("Reading the parts"), [id = SelectedIds().front()](PdmSession::Access& access) { return access.client->Details(id); },
        [this](const FileDetails& assembly) {
            PdmPartVersionsDialog dialog(assembly, this);
            if (dialog.exec() != QDialog::Accepted || dialog.Changes().empty()) {
                return;
            }
            Send(tr("Setting the versions"),
                 [id = assembly.file.id, changes = dialog.Changes()](PdmSession::Access& access) {
                     for (const auto& change : changes) {
                         access.client->SetFollow(id, {change.part}, change.follow, change.version);
                     }
                 },
                 tr("Set the versions of the parts of %1. Get Latest brings them to this computer.").arg(Q(assembly.file.name)));
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::ShareView() {
    QString problem;
    const QByteArray view = host_.makeView(problem);
    if (view.isEmpty()) {
        emit Refused(problem);
        return;
    }
    PdmShareDialog dialog(host_.viewName(), login_.local && !login_.local->network, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    session_.Run<SharedView>(
        tr("Sharing the view"),
        [view, name = dialog.Name().toStdString(), days = dialog.Days()](PdmSession::Access& access) {
            QTemporaryFile file;
            if (!file.open() || file.write(view) != view.size() || !file.flush()) {
                throw VaultError("The view cannot be written. " + file.errorString().toStdString());
            }
            const std::string content = QCryptographicHash::hash(view, QCryptographicHash::Sha256).toHex().toStdString();
            access.client->Upload(ToPath(file.fileName()), content);
            return access.client->ShareView(name, content, days);
        },
        [this](const SharedView& shared) {
            Tell(tr("Shared the view %1. Copy its link and send it to others.").arg(Q(shared.name)));
            ShowViews(shared.id);
        },
        [this](const Problem& failed) { Fail(failed); });
}

void PdmPage::ShowViews(Id select) {
    PdmViewsDialog dialog(session_, login_, select, this);
    dialog.exec();
}

void PdmPage::ShowSettings() {
    using Read = std::pair<VaultSettings, std::vector<UserInfo>>;
    session_.Run<Read>(
        tr("Reading the settings"),
        [hasServer = !login_.drive](PdmSession::Access& access) {
            return Read{access.client->Settings(), hasServer ? access.client->Users() : std::vector<UserInfo>{{access.client->Me().name, Role::Administrator, true}}};
        },
        [this](const Read& read) {
            PdmVaultChoices choices{folders_.Choices(), {}, !login_.drive};
            for (const auto& user : read.second) {
                if (user.active && user.role >= Role::Approver) {
                    choices.makers << Q(user.name);
                }
            }
            PdmVaultSettingsDialog dialog(read.first, std::move(choices), this);
            if (dialog.exec() == QDialog::Accepted) {
                Send(tr("Saving the settings"), [wanted = dialog.Settings()](PdmSession::Access& access) { access.client->ChangeSettings(wanted); },
                     tr("Saved the settings of the vault."));
            }
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::TakeNumbers(PdmSession::Access& access) {
    const auto numbered = access.files->TakeNumbered();
    if (!numbered.empty()) {
        QMetaObject::invokeMethod(this, [this, numbered]() {
            const auto modified = OpenChanges();
            // Even with a number of its own, an assembly on show holds parts that just got theirs.
            const QString shown = host_.documentFile();
            const bool usesParts = !shown.isEmpty() && package::OwnFileAt(ToPath(shown)) == package::OwnFile::Assembly && Workspace::Find(ToPath(shown));
            for (const auto& open : host_.openFiles(false)) {
                if (((usesParts && open == shown) || std::ranges::any_of(numbered, [&](const auto& file) { return IsCopyOf(open, file); })) &&
                    !modified.contains(std::filesystem::weakly_canonical(ToPath(open)))) {
                    host_.reload(open, open);
                }
            }
        }, Qt::QueuedConnection);
    }
}

void PdmPage::Send(const QString& title, std::function<void(PdmSession::Access&)> work, const QString& done) {
    session_.Run<bool>(
        title, [work = std::move(work)](PdmSession::Access& access) { work(access); return true; },
        [this, done](bool) {
            Tell(done);
            Reload();
        },
        [this](const Problem& problem) {
            Fail(problem);
            Reload();
        });
}

std::set<std::filesystem::path> PdmPage::OpenChanges(const std::set<QString>& except) const {
    std::set<std::filesystem::path> changed;
    for (const auto& file : host_.openFiles(true)) {
        if (std::ranges::none_of(except, [&](const QString& other) { return QFileInfo(file) == QFileInfo(other); })) {
            changed.insert(std::filesystem::weakly_canonical(ToPath(file)));
        }
    }
    return changed;
}

void PdmPage::Fetch(const QString& title, std::function<Workspace::Fetched(Workspace&)> work, const QString& done, std::function<void()> after,
                    bool dropChanges) {
    std::set<QString> dropped;
    if (dropChanges) {
        for (const auto* row : Selected()) {
            dropped.insert(HerePath(row->file.path));
        }
    }
    session_.Run<Workspace::Fetched>(
        title,
        [this, title, work = std::move(work), open = OpenChanges(dropped)](PdmSession::Access& access) {
            auto& files = *access.files;
            files.Protect(open);
            files.SetProgress([this, title](const std::string& file, int number, int all) {
                emit session_.Progress(tr("%1: %2 (%3 of %4)").arg(title, Q(file)).arg(number).arg(all));
            });
            return work(files);
        },
        [this, done, after = std::move(after), dropChanges](const Workspace::Fetched& fetched) {
            Took(fetched, done, dropChanges);
            Reload();
            if (after) {
                after();
            }
        },
        [this](const Problem& problem) {
            Fail(problem);
            Reload();
        });
}

void PdmPage::Took(const Workspace::Fetched& fetched, const QString& done, bool dropChanges) {
    for (const auto& [from, to] : fetched.moved) {
        host_.moved(Q(from), Q(to));
    }
    const auto modified = OpenChanges();
    for (const auto& open : host_.openFiles(false)) {
        if (std::ranges::any_of(fetched.changed, [&](const auto& file) { return IsCopyOf(open, file); }) &&
            (dropChanges || !modified.contains(std::filesystem::weakly_canonical(ToPath(open))))) {
            host_.reload(open, open);
        }
    }
    if (!fetched.changed.empty()) {
        host_.updateParts();
    }
    if (!fetched.kept.empty()) {
        QStringList kept;
        for (const auto& file : fetched.kept) {
            kept << Q(file);
        }
        Tell(tr("These files were changed on this computer and stay as they are: %1.").arg(kept.join(QStringLiteral(", "))));
    } else {
        Tell(done);
    }
}

void PdmPage::AddFiles(const std::vector<std::filesystem::path>& files, const QString& document) {
    using Plan = std::vector<Workspace::NewFile>;
    session_.Run<Plan>(
        tr("Looking for the parts"),
        [files, folder = folders_.Path(folder_).toStdString()](PdmSession::Access& access) { return access.files->PlanAdd(files, folder); },
        [this, document](const Plan& plan) {
            std::vector<PdmCheckInDialog::Row> rows;
            for (const auto& file : plan) {
                rows.push_back({file.known ? tr("%1 (already in the vault)").arg(Q(file.path)) : Q(file.path)});
            }
            PdmCheckInDialog dialog(tr("Add to the Vault"), tr("Add"), rows, !document.isEmpty(), this);
            if (dialog.exec() != QDialog::Accepted) {
                return;
            }
            QString copy; // Where the document is from now on
            for (const auto& file : plan) {
                if (IsCopyOf(document, file.source)) {
                    copy = root_ + QLatin1Char('/') + Q(file.path);
                }
            }
            const QString done = tr("Added %1.").arg(CountText(static_cast<int>(plan.size())));
            session_.Run<bool>(
                tr("Adding files"),
                [this, plan, comment = dialog.Comment().toStdString(), keep = dialog.Keeps()](PdmSession::Access& access) {
                    access.files->Add(plan, comment, keep);
                    TakeNumbers(access);
                    return true;
                },
                [this, document, copy, done](bool) {
                    if (!copy.isEmpty() && !OpenChanges().contains(std::filesystem::weakly_canonical(ToPath(document)))) {
                        host_.reload(document, copy);
                    }
                    Tell(copy.isEmpty() ? done : done + QLatin1Char(' ') + tr("You now work on the copy in %1.").arg(QDir::toNativeSeparators(copy)));
                    Reload();
                },
                [this](const Problem& problem) {
                    Fail(problem);
                    Reload();
                });
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::CheckIn() {
    std::vector<FileInfo> chosen;
    for (const auto* row : Selected()) {
        if (row->file.checkedOutOn != ThisComputer()) {
            emit Refused(tr("%1 is checked out on the computer %2. Check it in there.").arg(Q(row->file.path), Q(row->file.checkedOutOn)));
            return;
        }
        chosen.push_back(row->file);
    }
    for (const auto& file : chosen) {
        if (!host_.saveFile(HerePath(file.path))) {
            return;
        }
    }
    session_.Run<std::vector<FileInfo>>(
        tr("Looking for changed parts"), [ids = SelectedIds()](PdmSession::Access& access) { return access.files->CheckedOutParts(ids); },
        [this, chosen](const std::vector<FileInfo>& parts) {
            std::vector<PdmCheckInDialog::Row> rows;
            for (const auto& file : chosen) {
                rows.push_back({Q(file.path)});
            }
            for (const auto& file : parts) {
                rows.push_back({Q(file.path), true});
            }
            PdmCheckInDialog dialog(tr("Check In"), tr("Check In"), rows, false, this);
            if (dialog.exec() != QDialog::Accepted) {
                return;
            }
            auto all = chosen;
            all.insert(all.end(), parts.begin(), parts.end());
            std::vector<Id> ids;
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (!dialog.IsChosen(static_cast<int>(i))) {
                    continue;
                }
                if (!host_.saveFile(HerePath(all[i].path))) {
                    return;
                }
                ids.push_back(all[i].id);
            }
            struct Result {
                std::vector<std::string> added;
                std::vector<std::string> unchanged;
            };
            session_.Run<Result>(
                tr("Checking in"),
                [this, ids, comment = dialog.Comment().toStdString(), keep = dialog.Keeps()](PdmSession::Access& access) {
                    Result result;
                    result.added = access.files->CheckIn(ids, comment, keep, &result.unchanged);
                    TakeNumbers(access);
                    return result;
                },
                [this, count = static_cast<int>(ids.size())](const Result& result) {
                    const auto list = [](const std::vector<std::string>& files) {
                        QStringList names;
                        for (const auto& file : files) {
                            names << Q(file);
                        }
                        return names.join(QStringLiteral(", "));
                    };
                    QString done = tr("Checked in %1.").arg(CountText(count));
                    if (!result.added.empty()) {
                        done += QLatin1Char(' ') + tr("New in the vault: %1.").arg(list(result.added));
                    }
                    if (!result.unchanged.empty()) {
                        done += QLatin1Char(' ') + tr("No changes, so no new version and no comment: %1.").arg(list(result.unchanged));
                    }
                    Tell(done);
                    Reload();
                },
                [this](const Problem& problem) {
                    Fail(problem);
                    Reload();
                });
        },
        [this](const Problem& problem) { Fail(problem); });
}

std::optional<QString> PdmPage::AskComment(const QString& title, const QString& text) {
    bool ok = false;
    const QString comment = QInputDialog::getText(this, title, text, QLineEdit::Normal, {}, &ok);
    return ok ? std::optional(comment.trimmed()) : std::nullopt;
}

void PdmPage::ChangeState(State state) {
    const auto ids = SelectedIds();
    const QString name = StateText(state);
    const QString question = state == State::Released   ? tr("Released files are locked. Comment on the release:")
                             : state == State::Obsolete ? tr("Obsolete files should no longer be used. Why?")
                                                        : tr("Comment:");
    const auto comment = AskComment(tr("Change State to %1").arg(name), question);
    if (comment) {
        Send(tr("Changing the state"), [ids, state, text = comment->toStdString()](PdmSession::Access& access) { access.client->SetState(ids, state, text); },
             tr("Changed the state of %1 to %2.").arg(CountText(static_cast<int>(ids.size())), name));
        if (state == State::Released) {
            releases_->Look(vault_.id);
        }
    }
}

void PdmPage::SetOwnState() {
    const auto ids = SelectedIds();
    session_.Run<VaultSettings>(
        tr("Reading the settings"), [](PdmSession::Access& access) { return access.client->Settings(); },
        [this, ids](const VaultSettings& settings) {
            if (settings.stages.empty()) {
                emit Refused(tr("This vault has only the usual states. An administrator adds others under Vault Settings."));
                return;
            }
            const QString count = CountText(static_cast<int>(ids.size()));
            PdmStageDialog dialog(settings.stages, tr("Sets the state of %1.").arg(count), this);
            if (dialog.exec() == QDialog::Accepted) {
                Send(tr("Changing the state"), [ids, stage = dialog.Stage(), text = dialog.Comment()](PdmSession::Access& access) { access.client->SetStage(ids, stage, text); },
                     tr("Changed the state of %1.").arg(count));
                releases_->Look(vault_.id);
            }
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::ArchiveFolder() {
    const Id archived = folders_.ArchivedWith(folder_);
    const Id folder = archived != 0 ? archived : folder_;
    const QString path = folders_.Path(folder);
    const QString question = archived != 0 ? tr("Bring the folder %1 back from the archive?").arg(path)
                                           : tr("Archive the folder %1? Nobody can change its files until it is brought back, and searches leave them out.").arg(path);
    if (QMessageBox::question(this, tr("Archive"), question) == QMessageBox::Yes) {
        Send(tr("Moving the folder"), [folder, on = archived == 0](PdmSession::Access& access) { access.client->SetArchived(folder, on); },
             archived != 0 ? tr("Brought %1 back.").arg(path) : tr("Archived %1. It is under Archive at the left.").arg(path));
    }
}

void PdmPage::PickVersion(bool rollBack) {
    const auto file = Selected().front()->file;
    const int marked = versions_->currentRow() >= 0 && !versions_->selectedItems().isEmpty()
                           ? versions_->item(versions_->currentRow(), 0)->data(Qt::DisplayRole).toInt()
                           : 0;
    session_.Run<FileDetails>(
        tr("Reading the versions"), [id = file.id](PdmSession::Access& access) { return access.client->Details(id); },
        [this, rollBack, marked, file](const FileDetails& details) {
            QStringList list;
            int current = 0;
            std::vector<int> numbers;
            for (const auto& version : details.versions) {
                if (rollBack && version.number == file.version) {
                    continue; // That is what the file is already.
                }
                if (version.number == marked) {
                    current = static_cast<int>(numbers.size());
                }
                numbers.push_back(version.number);
                list << tr("%1 - %2, %3  %4").arg(version.number).arg(When(version.time), Q(version.author), Q(version.comment));
            }
            if (numbers.empty()) {
                emit Refused(tr("%1 has only one version.").arg(Q(file.path)));
                return;
            }
            bool ok = false;
            const QString title = rollBack ? tr("Roll Back") : tr("Get Version");
            const QString text = rollBack ? tr("Make a new version of %1 that is the same as version:").arg(Q(file.name))
                                          : tr("Get %1, with its parts as they were, in version:").arg(Q(file.name));
            const QString answer = QInputDialog::getItem(this, title, text, list, current, false, &ok);
            if (!ok) {
                return;
            }
            const int version = numbers[static_cast<std::size_t>(std::max<qsizetype>(0, list.indexOf(answer)))];
            if (rollBack) {
                const std::string comment = tr("Same as version %1").arg(version).toStdString();
                Fetch(tr("Rolling back"), [id = file.id, version, comment](Workspace& files) {
                    return files.RollBack(id, version, comment);
                }, tr("The newest version of %1 is now the same as version %2.").arg(Q(file.name)).arg(version));
            } else {
                Fetch(tr("Getting version %1").arg(version), [id = file.id, version](Workspace& files) { return files.Get({id}, version); },
                      tr("%1 is now here in version %2. Get Latest brings the newest one back.").arg(Q(file.name)).arg(version));
            }
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::Rename() {
    const auto selected = Selected();
    bool ok = false;
    if (selected.empty()) {
        const QString old = folders_.Path(folder_).section(QLatin1Char('/'), -1);
        const QString name = QInputDialog::getText(this, tr("Rename Folder"), tr("New name"), QLineEdit::Normal, old, &ok).trimmed();
        if (ok && !name.isEmpty() && name != old) {
            Send(tr("Renaming"), [id = folder_, text = name.toStdString()](PdmSession::Access& access) { access.client->RenameFolder(id, text); },
                 tr("Renamed the folder to %1.").arg(name));
        }
        return;
    }
    const auto file = selected.front()->file;
    const QString old = Q(file.name);
    const QString name = QInputDialog::getText(this, tr("Rename File"), tr("New name"), QLineEdit::Normal, old, &ok).trimmed();
    if (ok && !name.isEmpty() && name != old) {
        Fetch(tr("Renaming"), [id = file.id, text = name.toStdString()](Workspace& files) { return files.Rename(id, text); },
              tr("Renamed %1 to %2.").arg(old, name));
    }
}

void PdmPage::Move() {
    const auto file = Selected().front()->file;
    QStringList list{tr("(top of the vault)")};
    std::map<QString, Id> ids{{list.front(), 0}};
    for (const auto& [folder, path] : folders_.Choices()) {
        list << path;
        ids[path] = folder;
    }
    bool ok = false;
    const QString target = QInputDialog::getItem(this, tr("Move File"), tr("Move %1 to the folder").arg(Q(file.name)), list, 0, false, &ok);
    if (ok) {
        Fetch(tr("Moving"), [id = file.id, folder = ids[target]](Workspace& files) { return files.Move(id, folder); }, tr("Moved %1.").arg(Q(file.name)));
    }
}

void PdmPage::CopyDesign() {
    std::vector<FileInfo> files;
    for (const Row* row : Selected()) {
        files.push_back(row->file);
    }
    PdmDesignCopyDialog dialog(session_, files, this);
    dialog.exec();
    if (dialog.Copied().empty()) {
        return;
    }
    const auto file = std::make_shared<FileInfo>();
    if (Wait(tr("Looking for the copy"), [file, path = dialog.Copied()](PdmSession::Access& access) { *file = access.client->FilesAt({path}).at(0); })) {
        return;
    }
    GoTo(file->folder);
    Tell(tr("The new design is in the vault: %1").arg(Q(file->path)));
}

void PdmPage::EditProperties() {
    const auto save = [this](const PdmPropertyDialog::Changes& changes, const std::string& comment) {
        const auto fetched = std::make_shared<Workspace::Fetched>();
        const auto problem = Wait(tr("Changing properties"), [fetched, changes, comment, open = OpenChanges()](PdmSession::Access& access) {
            access.files->Protect(open);
            *fetched = access.files->ChangeProperties(changes, comment);
        });
        if (!problem) {
            Took(*fetched, tr("Changed the properties of %1.").arg(CountText(static_cast<int>(changes.size()))), false);
        }
        return problem.value_or(QString());
    };
    PdmPropertyDialog dialog(session_, SelectedIds(), save, this);
    dialog.exec();
    Reload();
}

void PdmPage::ShowFound() {
    const QSignalBlocker quiet(search_);
    search_->clear();
    view_ = View::Found;
    folder_ = 0;
    Reload();
}

void PdmPage::ShowComments(const FileInfo& file) {
    PdmCommentsDialog dialog(session_, file, this);
    dialog.exec();
    Reload();
}

void PdmPage::ShowTasks() {
    PdmTasksDialog tasks(session_, this);
    tasks.exec();
    const auto task = tasks.ToShow();
    if (!task) {
        return;
    }
    if (task->order != 0) {
        PdmOrdersDialog dialog(session_, folders_.HighestRole(), {}, this, task->order);
        dialog.exec();
        Reload();
        releases_->Look(vault_.id);
        return;
    }
    session_.Run<std::vector<FileInfo>>(
        tr("Reading the vault"), [id = task->file](PdmSession::Access& access) { return access.client->Files({id}); },
        [this, isNote = task->kind == Task::Kind::AnswerNote](const std::vector<FileInfo>& files) {
            if (files.empty()) {
                return;
            }
            GoTo(files.front().folder);
            if (isNote) {
                ShowComments(files.front());
            }
            session_.Run<bool>({}, [](PdmSession::Access&) { return true; }, [this, id = files.front().id](bool) { // After the list is there
                for (int i = 0; i < table_->rowCount(); ++i) {
                    if (table_->item(i, kName)->data(kIdRole).toLongLong() == id) {
                        table_->selectRow(i);
                    }
                }
            }, [](const Problem&) {});
        },
        [this](const Problem& problem) { Fail(problem); });
}

void PdmPage::GoTo(Id folder) {
    const QSignalBlocker quiet(search_);
    search_->clear();
    view_ = View::Folder;
    folder_ = folder;
    Reload();
}

void PdmPage::Delete() {
    const auto ids = SelectedIds();
    if (ids.empty()) {
        const QString path = folders_.Path(folder_);
        if (QMessageBox::question(this, tr("Delete Folder"), tr("Delete the empty folder %1?").arg(path)) == QMessageBox::Yes) {
            Send(tr("Deleting"), [id = folder_](PdmSession::Access& access) { access.client->DeleteFolder(id); }, tr("Deleted the folder %1.").arg(path));
        }
        return;
    }
    const int count = static_cast<int>(ids.size());
    if (QMessageBox::question(this, tr("Delete Files"),
                              tr("Delete %1 from the vault? All versions are kept under Deleted Files, and Restore brings them back.").arg(CountText(count))) == QMessageBox::Yes) {
        Send(tr("Deleting"), [ids](PdmSession::Access& access) { access.client->DeleteFiles(ids); }, tr("Deleted %1.").arg(CountText(count)));
    }
}

std::optional<QString> PdmPage::Wait(const QString& title, std::function<void(PdmSession::Access&)> work) {
    QEventLoop wait;
    std::optional<QString> reason;
    session_.Run<bool>(
        title,
        [work = std::move(work)](PdmSession::Access& access) {
            work(access);
            return true;
        },
        [&](bool) { wait.quit(); },
        [&](const Problem& problem) {
            reason = QString::fromUtf8(problem.what());
            Fail(problem);
            wait.quit();
        });
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    wait.exec(QEventLoop::ExcludeUserInputEvents);
    QGuiApplication::restoreOverrideCursor();
    return reason;
}

std::optional<QString> PdmPage::CheckOutForSave(Id file) {
    const auto reason = Wait(tr("Checking out"), [file, open = OpenChanges()](PdmSession::Access& access) {
        auto others = open;
        for (const auto& info : access.client->Files({file})) {
            others.erase(access.files->PathOf(info.path));
            if (access.files->StateOf(info) == LocalState::Outdated) {
                throw Problem("The vault has another version of " + info.path + " than the one you changed. Save your changes under another name.");
            }
        }
        access.files->Protect(others);
        static_cast<void>(access.files->CheckOut({file}));
    });
    Reload();
    return reason;
}

bool PdmPage::KnowsVault() {
    const auto settings = Settings();
    const auto has = [&settings](const char* key) { return !settings.value(QString::fromLatin1(key)).toString().isEmpty(); };
    return has("pdm/localVault") || has("pdm/server") || has("pdm/driveVault");
}

PdmPage::NewFile PdmPage::PlaceForNew() const {
    if (!connected_) {
        return KnowsVault() ? NewFile::NotConnected : NewFile::NoVault;
    }
    if (!MayEdit()) {
        return NewFile::MayNotAdd;
    }
    std::error_code failed;
    const auto root = std::filesystem::weakly_canonical(ToPath(root_), failed);
    const bool all = std::ranges::all_of(host_.usedFiles(), [&](const QString& file) {
        const auto place = std::filesystem::weakly_canonical(ToPath(file), failed).lexically_relative(root);
        return !place.empty() && *place.begin() != "..";
    });
    return all ? NewFile::Ready : NewFile::UsesOthers;
}

void PdmPage::ConnectFor(std::function<void()> then) {
    whenConnected_ = std::move(then);
    Connect();
}

PdmPage::Id PdmPage::FolderForNew() const {
    const auto inVault = [this](const std::vector<QString>& files) {
        std::vector<QString> paths;
        for (const auto& file : files) {
            if (const QString path = QDir::fromNativeSeparators(file); path.startsWith(root_ + QLatin1Char('/'), Qt::CaseInsensitive)) {
                paths.push_back(path.mid(root_.size() + 1));
            }
        }
        return paths;
    };
    return folders_.PlaceForNew(inVault(host_.usedFiles()), inVault(host_.openFiles(false)), lastSaved_).value_or(folder_);
}

bool PdmPage::SaveNew(QWidget* parent) {
    std::vector<PdmNewFileDialog::Folder> folders{{0, QString()}};
    for (const auto& [folder, path] : folders_.Choices()) {
        folders.push_back({folder, path});
    }
    const auto placeOf = [this](const QString& name, const QString& folder) {
        const QString file = host_.withEnding(name);
        if (folder.isEmpty()) {
            return file;
        }
        return QString(folder + QLatin1Char('/') + file);
    };
    const auto problemWith = [&](const QString& name, const QString& folder) -> QString {
        if (!connected_) { // A look at another name can have ended it.
            return tr("The vault is no longer connected. Connect again in the Spark Vault tab.");
        }
        if (const auto problem = services::pdm::NameProblem(host_.withEnding(name).toStdString())) {
            return Q(*problem);
        }
        const std::string place = placeOf(name, folder).toStdString();
        // Other files can still ask for the old name, and would then find the new file.
        auto names = package::OldNamesOf(place);
        names.insert(names.begin(), place);
        for (const auto& each : names) {
            if (QFileInfo::exists(HerePath(each))) {
                return tr("%1 is there already. Choose another name.").arg(Q(each));
            }
        }
        std::vector<FileInfo> taken;
        const auto reason = Wait(tr("Looking at the name"), [&](PdmSession::Access& access) { taken = access.client->FilesAt(names); });
        return reason ? *reason : taken.empty() ? QString() : tr("The vault has a file %1 already. Choose another name.").arg(Q(taken.front().path));
    };
    PdmNewFileDialog dialog(VaultName(), host_.newName(), folders, FolderForNew(), problemWith, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    const QString place = placeOf(dialog.Name(), dialog.FolderPath());
    const QString file = HerePath(place.toStdString());
    if (!QDir().mkpath(QFileInfo(file).absolutePath())) {
        QMessageBox::critical(parent, tr("Save"), tr("The folder %1 cannot be made.").arg(QDir::toNativeSeparators(QFileInfo(file).absolutePath())));
        return false;
    }
    if (!host_.saveAs(file)) {
        return false;
    }
    lastSaved_ = dialog.FolderPath();
    std::size_t others = 0; // Parts that were in the folder and not in the vault yet
    const auto reason = Wait(tr("Adding files"), [&](PdmSession::Access& access) {
        const auto plan = access.files->PlanAdd({ToPath(file)}, {});
        others = static_cast<std::size_t>(std::ranges::count(plan, false, &Workspace::NewFile::known)) - 1;
        access.files->Add(plan, dialog.Comment().toStdString(), dialog.Keeps());
        TakeNumbers(access);
    });
    if (reason) {
        QMessageBox::warning(parent, tr("Save"), tr("%1 is saved on this device, but it is not in the vault yet. %2 Try again with Add This Document in the Spark Vault tab.")
                                                     .arg(QDir::toNativeSeparators(file), *reason));
    } else {
        const QString done = tr("Saved %1 into the vault %2.").arg(place, VaultName());
        Tell(others == 0 ? done : done + QLatin1Char(' ') + tr("Parts that it uses went along: %1.").arg(others));
    }
    Reload();
    return true;
}

} // namespace spark3d::ui::desktop
