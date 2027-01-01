#include "pdm_instructions.hpp"

#include "spark3d/package/instruction_link.hpp"

#include <QDateTime>
#include <QHeaderView>
#include <QLocale>
#include <QTabWidget>
#include <QTableWidget>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

enum Column { kPath,
              kMadeFrom,
              kVersion,
              kState,
              kChanged,
              kBy };

QString Q(const std::string& text) { return QString::fromStdString(text); }

} // namespace

PdmInstructions::PdmInstructions(PdmSession& session, QTabWidget& tabs, QObject* parent) : QObject(parent), session_(session), tabs_(tabs) {
    const QStringList titles{tr("Work instruction"), tr("Made from version"), tr("Version"), tr("State"), tr("Changed"), tr("By")};
    table_ = new QTableWidget(0, static_cast<int>(titles.size()), &tabs_);
    table_->setObjectName(QStringLiteral("pdmInstructions"));
    table_->setHorizontalHeaderLabels(titles);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(table_->fontMetrics().height() + 8);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table_->horizontalHeader()->setSectionResizeMode(kPath, QHeaderView::Stretch);
    table_->setColumnWidth(kMadeFrom, 170);
    table_->setColumnWidth(kChanged, 130);
    tabs_.setTabVisible(tabs_.addTab(table_, tr("Instructions")), false);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row) {
        const auto* item = table_->item(row, kPath);
        emit Open(item->data(Qt::UserRole).toLongLong(), item->text());
    });
}

void PdmInstructions::Clear() {
    ++asked_;
    table_->setRowCount(0);
    tabs_.setTabVisible(tabs_.indexOf(table_), false);
}

void PdmInstructions::Show(const FileDetails& details) {
    std::vector<Id> ids;
    for (const auto& user : details.usedIn) {
        if (package::IsInstruction(user.path)) {
            ids.push_back(user.file);
        }
    }
    if (ids.empty()) {
        Clear();
        return;
    }
    const int number = ++asked_;
    session_.Run<std::vector<FileInfo>>(
        {}, [ids](PdmSession::Access& access) { return access.client->Files(ids); },
        [this, number, latest = details.file.version](const std::vector<FileInfo>& files) {
            if (number == asked_) {
                Fill(files, latest);
            }
        },
        [this, number](const PdmSession::Problem&) {
            if (number == asked_) {
                Clear(); // Used In shows them, too.
            }
        });
}

void PdmInstructions::Fill(const std::vector<FileInfo>& files, int latest) {
    table_->setRowCount(static_cast<int>(files.size()));
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto& file = files[static_cast<std::size_t>(row)];
        const auto made = file.properties.find(kMadeFromProperty);
        const QString version = made == file.properties.end() ? QString() : Q(made->second);
        const bool isOlder = !version.isEmpty() && version.toInt() < latest;
        const QString cells[] = {Q(file.path),
                                 isOlder ? tr("%1, the latest is %2").arg(version).arg(latest) : version,
                                 QString::number(file.version),
                                 Q(file.stage.empty() ? NameOf(file.state) : file.stage),
                                 QLocale().toString(QDateTime::fromSecsSinceEpoch(file.changedAt), QLocale::ShortFormat),
                                 Q(file.changedBy)};
        int column = 0;
        for (const auto& text : cells) {
            auto* item = new QTableWidgetItem(text);
            item->setToolTip(text);
            table_->setItem(row, column++, item);
        }
        table_->item(row, kPath)->setData(Qt::UserRole, QVariant::fromValue<qlonglong>(file.id));
        if (isOlder) {
            auto* item = table_->item(row, kMadeFrom);
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
            item->setToolTip(tr("The model changed after this instruction was made. Look whether the instruction is still right."));
        }
    }
    tabs_.setTabVisible(tabs_.indexOf(table_), !files.empty());
}

} // namespace spark3d::ui::desktop
