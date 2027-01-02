#include "pdm_page.hpp"

#include "pdm_copies.hpp"
#include "pdm_file_menu.hpp"
#include "pdm_finder.hpp"
#include "pdm_instructions.hpp"
#include "pdm_page_parts.hpp"
#include "pdm_pictures.hpp"
#include "pdm_release_files.hpp"
#include "pdm_tasks.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_link.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"
#include "typed_text.hpp"

#include <QBoxLayout>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using namespace services::pdm;

namespace {

constexpr int kLookEvery = 20'000; // Milliseconds
constexpr int kRest = 350; // Milliseconds that the pointer stays on a file before its preview comes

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

void PdmPage::BuildLists(QVBoxLayout* column) {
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
}

void PdmPage::BuildBusyLine(QVBoxLayout* column) {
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
}

void PdmPage::ConnectLists() {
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

    BuildLists(column);

    BuildBusyLine(column);

    resting_ = new QTimer(this);
    resting_->setSingleShot(true);
    resting_->setInterval(kRest);
    connect(resting_, &QTimer::timeout, this, [this]() { ShowPreview(pointed_); });

    ConnectLists();
}

void PdmPage::UseByTouch(int rowHeight) {
    rowHeight_ = rowHeight;
    const bool touch = rowHeight > 0;
    for (auto* table : {table_, properties_, versions_, uses_, usedIn_, history_}) {
        table->verticalHeader()->setDefaultSectionSize(touch ? rowHeight : table->fontMetrics().height() + 8);
        for (int i = 0; i < table->rowCount(); ++i) {
            table->setRowHeight(i, table->verticalHeader()->defaultSectionSize());
        }
        ui::touch::UseByFinger(*table, touch);
    }
    pictures_->FitRows();
    showsPictures_->setMinimumHeight(touch ? rowHeight : 0);
    table_->viewport()->setMouseTracking(!touch); // A finger does not rest over the list.
    // A finger has no Ctrl key, so each tap adds or takes away one file.
    table_->setSelectionMode(touch ? QAbstractItemView::MultiSelection : QAbstractItemView::ExtendedSelection);
    tree_->setStyleSheet(touch ? QStringLiteral("QTreeView::item { min-height: %1px; }").arg(rowHeight) : QString());
    ui::touch::UseByFinger(*tree_, touch);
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
    emit VaultRead();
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

} // namespace spark3d::ui::desktop
