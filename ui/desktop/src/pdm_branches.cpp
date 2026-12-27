// Branches of the PDM tab: a change is tried out beside the main version, and then taken over or dropped.
#include "pdm_branches.hpp"

#include "theme.hpp"

#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString StateText(BranchState state) {
    switch (state) {
    case BranchState::Open: return QObject::tr("Open");
    case BranchState::TakenOver: return QObject::tr("Taken over");
    case BranchState::Dropped: return QObject::tr("Dropped");
    }
    return {};
}

QString Number(int version) { return version == 0 ? QString() : QString::number(version); }

} // namespace

PdmBranchesDialog::PdmBranchesDialog(PdmSession& session, bool mayEdit, std::vector<FileInfo> selected, QWidget* parent)
    : PdmListDialog("pdmBranchesDialog", tr("Branches"), session, parent), mayEdit_(mayEdit), selected_(std::move(selected)) {
    branches_ = AddTable("pdmBranches", {tr("Name"), tr("State"), tr("Files"), tr("Author"), tr("Started")});
    branches_->setSelectionMode(QAbstractItemView::SingleSelection);
    branches_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    branches_->setFixedHeight(150);
    form_->addRow(branches_);
    connect(branches_, &QTableWidget::itemSelectionChanged, this, [this]() {
        if (const auto chosen = Chosen(*branches_); !chosen.empty() && (!shown_ || shown_->id != chosen.front())) {
            Run([branch = chosen.front()](PdmSession::Access&) { return branch; }, {});
        }
    });
    about_ = new QLabel(this);
    about_->setObjectName(QStringLiteral("pdmBranchAbout"));
    about_->setTextFormat(Qt::PlainText);
    about_->setWordWrap(true);
    form_->addRow(about_);
    files_ = AddTable("pdmBranchFiles", {tr("File"), tr("In the branch"), tr("Main at the start"), tr("Main now"),
                                         tr("Checked out by"), tr("When taken over")});
    files_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    files_->setMinimumHeight(220);
    form_->addRow(files_);
    AddButtons();
    AddState("pdmBranchState");
    Finish();
    resize(900, 560);
    Run({}, {});
}

void PdmBranchesDialog::AddButtons() {
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmBranchStart", tr("New from Selected Files..."), [this]() { return mayEdit_ && !selected_.empty(); }, [this]() { Start(); });
    AddButton(*row, "pdmBranchAdd", tr("Add Selected Files"), [this]() { return mayEdit_ && IsOpen() && !selected_.empty(); }, [this]() {
        Run([branch = shown_->id, files = SelectedIds()](PdmSession::Access& access) {
            access.client->AddToBranch(branch, files);
            return branch;
        }, tr("The branch has the files and all their parts now."));
    });
    AddButton(*row, "pdmBranchShow", tr("Show in Vault"), [this]() { return IsOpen(); }, [this]() {
        folderToShow_ = shown_->folder;
        accept();
    });
    const auto canChoose = [this]() {
        const auto chosen = Chosen(*files_);
        return mayEdit_ && IsOpen() && std::ranges::any_of(contents_, [&](const BranchFile& file) {
            return NeedsChoice(file) && std::ranges::find(chosen, file.file) != chosen.end();
        });
    };
    AddButton(*row, "pdmBranchTake", tr("Use from Branch"), canChoose, [this]() { Choose(true); });
    AddButton(*row, "pdmBranchLeave", tr("Keep Main Version"), canChoose, [this]() { Choose(false); });
    AddButton(*row, "pdmBranchTakeOver", tr("Take Over..."), [this]() { return mayEdit_ && IsOpen(); }, [this]() { TakeOver(); });
    AddButton(*row, "pdmBranchDrop", tr("Drop..."), [this]() { return mayEdit_ && IsOpen(); }, [this]() { Drop(); });
    row->addStretch();
    form_->addRow(row);
}

void PdmBranchesDialog::Run(std::function<Id(PdmSession::Access&)> work, const QString& done) {
    Load<Contents>(
        [work = std::move(work)](PdmSession::Access& access) {
            const Id wanted = work ? work(access) : 0;
            Contents contents{access.client->Branches(), std::nullopt, {}};
            auto found = std::ranges::find(contents.branches, wanted, &Branch::id);
            if (found == contents.branches.end()) {
                found = contents.branches.begin();
            }
            if (found != contents.branches.end()) {
                contents.shown = *found;
                if (found->state == BranchState::Open) {
                    contents.files = access.client->FilesOfBranch(found->id);
                }
            }
            return contents;
        },
        [this](const Contents& contents) { Show(contents); }, done);
}

void PdmBranchesDialog::Start() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New Branch"), tr("Name of the branch"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    Run([files = SelectedIds(), text = name.toStdString()](PdmSession::Access& access) { return access.client->StartBranch(text, files); },
        tr("The branch has the selected files and all their parts. Click Show in Vault to work on them."));
}

std::vector<Id> PdmBranchesDialog::SelectedIds() const {
    std::vector<Id> files;
    for (const auto& file : selected_) {
        files.push_back(file.id);
    }
    return files;
}

void PdmBranchesDialog::TakeOver() {
    bool ok = false;
    const QString comment = QInputDialog::getText(this, tr("Take Over %1").arg(Q(shown_->name)), tr("What is new?"), QLineEdit::Normal, {}, &ok);
    if (!ok) {
        return;
    }
    BranchChoice choice;
    for (const auto& [file, take] : choices_) {
        (take ? choice.take : choice.leave).push_back(file);
    }
    Run([branch = shown_->id, choice, text = comment.trimmed().toStdString()](PdmSession::Access& access) {
        access.client->TakeOver(branch, choice, text);
        return branch;
    }, tr("The main version now has the changes of %1.").arg(Q(shown_->name)));
}

void PdmBranchesDialog::Drop() {
    if (QMessageBox::question(this, tr("Drop Branch"), tr("Drop %1? The main version stays as it is. The files of the branch go to Deleted Files.")
                                                           .arg(Q(shown_->name))) == QMessageBox::Yes) {
        Run([branch = shown_->id](PdmSession::Access& access) {
            access.client->DropBranch(branch);
            return branch;
        }, tr("Dropped %1.").arg(Q(shown_->name)));
    }
}

void PdmBranchesDialog::Choose(bool take) {
    const auto chosen = Chosen(*files_);
    for (const auto& file : contents_) {
        if (NeedsChoice(file) && std::ranges::find(chosen, file.file) != chosen.end()) {
            choices_[file.file] = take;
        }
    }
    ShowFiles();
    UpdateButtons();
}

void PdmBranchesDialog::Show(const Contents& contents) {
    if (!shown_ || !contents.shown || shown_->id != contents.shown->id) {
        choices_.clear();
    }
    shown_ = contents.shown;
    contents_ = contents.files;
    const QSignalBlocker quiet(branches_);
    branches_->setRowCount(0);
    for (const auto& branch : contents.branches) {
        AddLine(*branches_, {Q(branch.name), StateText(branch.state), QString::number(branch.files), Q(branch.author),
                             QLocale().toString(QDateTime::fromSecsSinceEpoch(branch.created), QLocale::ShortFormat)}, branch.id);
        if (shown_ && shown_->id == branch.id) {
            branches_->selectRow(branches_->rowCount() - 1);
        }
    }
    branches_->resizeColumnsToContents();
    if (!shown_) {
        about_->setText(tr("In a branch you try out a change without touching the main version. Select an assembly or parts in the vault first, "
                           "then make a branch from them."));
    } else if (IsOpen()) {
        about_->setText(tr("The files of this branch are in the folder %1/%2 of the vault.").arg(QString::fromLatin1(kBranchFolder), Q(shown_->name)));
    } else {
        about_->setText(tr("This branch is closed. Its files are under Deleted Files."));
    }
    ShowFiles();
}

void PdmBranchesDialog::ShowFiles() {
    files_->setRowCount(0);
    for (const auto& file : contents_) {
        AddLine(*files_, {Q(file.path), Number(file.version), Number(file.baseVersion), Number(file.mainVersion), Q(file.checkedOutBy), ResultOf(file)}, file.file);
        if (NeedsChoice(file) && !choices_.contains(file.file)) {
            files_->item(files_->rowCount() - 1, files_->columnCount() - 1)->setForeground(CurrentTheme().error);
        }
    }
    for (int column = 1; column < files_->columnCount(); ++column) {
        files_->resizeColumnToContents(column);
    }
}

bool PdmBranchesDialog::IsOpen() const { return shown_ && shown_->state == BranchState::Open; }

bool PdmBranchesDialog::NeedsChoice(const BranchFile& file) { return file.change == BranchChange::Both || file.change == BranchChange::Lost; }

QString PdmBranchesDialog::ResultOf(const BranchFile& file) const {
    if (const auto choice = choices_.find(file.file); choice != choices_.end() && NeedsChoice(file)) {
        return choice->second ? tr("New version from the branch") : tr("Main version stays");
    }
    switch (file.change) {
    case BranchChange::Same: return tr("Main version stays");
    case BranchChange::Changed: return tr("New version from the branch");
    case BranchChange::New: return tr("New file");
    case BranchChange::Both: return tr("Both changed: choose one");
    case BranchChange::Lost: return tr("Main file was deleted: choose");
    }
    return {};
}

} // namespace spark3d::ui::desktop
