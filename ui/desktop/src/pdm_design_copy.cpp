// Copy Design of the Spark Vault tab: an assembly with its parts and drawings becomes a new design.
#include "pdm_design_copy.hpp"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr int kFile = 0; // Columns
constexpr int kCopy = 1;

QString Q(const std::string& text) { return QString::fromStdString(text); }

/// "Pump copy" for "Pump/pump.SPARK", and for "Pump.SPARK" at the top of the vault
QString FolderFor(const FileInfo& file) {
    const QString path = Q(file.path);
    const QString folder = path.section(QLatin1Char('/'), 0, -2);
    return QObject::tr("%1 copy").arg(folder.isEmpty() ? path.section(QLatin1Char('.'), 0, -2) : folder);
}

} // namespace

PdmDesignCopyDialog::PdmDesignCopyDialog(PdmSession& session, const std::vector<FileInfo>& selected, QWidget* parent)
    : PdmListDialog("pdmDesignCopyDialog", tr("Copy Design"), session, parent) {
    auto* about = new QLabel(tr("Checked files become new files in work, with their own part numbers and versions. "
                                "The copy uses the other files together with the old design."), this);
    about->setWordWrap(true);
    form_->addRow(about);
    AddFields(selected.front());
    files_ = AddTable("pdmDesignFiles", {tr("File"), tr("Copy")});
    files_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    files_->horizontalHeader()->setSectionResizeMode(kCopy, QHeaderView::Stretch);
    files_->setMinimumHeight(260);
    files_->setWordWrap(false);
    form_->addRow(files_);
    connect(files_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) { Edited(*item); });
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmDesignCopyButton", tr("Copy"), [this]() { return std::ranges::any_of(design_, &DesignFile::isCopied); }, [this]() { Copy(); });
    row->addStretch();
    form_->addRow(row);
    AddState("pdmDesignState");
    Finish();
    resize(900, 640);
    std::vector<Id> ids;
    for (const auto& file : selected) {
        ids.push_back(file.id);
    }
    Load<Design>([ids](PdmSession::Access& access) { return access.client->DesignOf(ids); },
                 [this](const Design& design) {
                     design_ = design;
                     Update();
                     files_->resizeColumnToContents(kFile);
                     files_->setColumnWidth(kFile, std::min(files_->columnWidth(kFile) + 12, 420));
                 },
                 {});
}

void PdmDesignCopyDialog::AddFields(const FileInfo& first) {
    const auto add = [this](const char* name, const QString& label, const QString& tip) {
        auto* line = new QLineEdit(this);
        line->setObjectName(QString::fromLatin1(name));
        line->setToolTip(tip);
        form_->addRow(label, line);
        return line;
    };
    folder_ = add("pdmDesignFolder", tr("New folder"), tr("In the vault, with / between folders. Missing folders are made"));
    folder_->setText(FolderFor(first));
    find_ = add("pdmDesignFind", tr("Find in the names"), tr("Leave it empty to keep the names"));
    replace_ = add("pdmDesignReplace", tr("Replace with"), {});
    comment_ = add("pdmDesignComment", tr("Comment"), {});
    for (auto* line : {folder_, find_, replace_}) {
        connect(line, &QLineEdit::textChanged, this, [this]() { Update(); });
    }
}

void PdmDesignCopyDialog::Update() {
    QStringList folders = folder_->text().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (auto& folder : folders) {
        folder = folder.trimmed();
    }
    NameCopies(design_, {folders.join(QLatin1Char('/')).toStdString(), find_->text().toStdString(), replace_->text().toStdString()});
    if (!files_) {
        return;
    }
    const QSignalBlocker quiet(files_);
    files_->setRowCount(0);
    for (auto& file : design_) {
        if (const auto own = ownPaths_.find(file.file.file); own != ownPaths_.end()) {
            file.path = own->second;
        }
        AddLine(*files_, {Q(file.file.path), file.isCopied ? Q(file.path) : tr("Uses the same file")}, file.file.file);
        const int row = files_->rowCount() - 1;
        files_->item(row, kFile)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        files_->item(row, kFile)->setCheckState(file.isCopied ? Qt::Checked : Qt::Unchecked);
        if (!file.isCopied) {
            files_->item(row, kCopy)->setFlags(Qt::ItemIsSelectable);
        }
    }
    UpdateButtons();
}

void PdmDesignCopyDialog::Edited(QTableWidgetItem& item) {
    const auto row = static_cast<std::size_t>(item.row());
    if (row >= design_.size()) {
        return;
    }
    const Id file = design_[row].file.file;
    if (item.column() == kFile) {
        ChooseCopy(design_, file, item.checkState() == Qt::Checked);
    } else if (const QString path = item.text().trimmed(); path.isEmpty()) {
        ownPaths_.erase(file);
    } else {
        ownPaths_[file] = path.toStdString();
    }
    // Not while the list still works with this line
    QMetaObject::invokeMethod(this, [this]() { Update(); }, Qt::QueuedConnection);
}

void PdmDesignCopyDialog::Copy() {
    Load<std::vector<std::string>>(
        [design = design_, comment = comment_->text().trimmed().toStdString()](PdmSession::Access& access) {
            auto paths = CopyDesign(*access.client, *access.files, design, comment);
            static_cast<void>(access.files->TakeNumbered()); // Nobody has the new files open.
            return paths;
        },
        [this](const std::vector<std::string>& paths) {
            copied_ = paths.front();
            accept();
        },
        {});
    Say(tr("Copying the files..."), false);
}

} // namespace spark3d::ui::desktop
