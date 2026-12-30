// Storage of the Spark Vault tab: checks, repairs and cleans up the files of the vault.
#include "pdm_storage.hpp"

#include "file_dialogs.hpp"
#include "theme.hpp"

#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>

#include <filesystem>
#include <memory>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString Size(std::int64_t bytes) { return QLocale().formattedDataSize(bytes); }

QString Files(std::int64_t count) { return count == 1 ? QObject::tr("1 file") : QObject::tr("%1 files").arg(count); }

} // namespace

PdmStorageDialog::PdmStorageDialog(PdmSession& session, bool isCloud, QWidget* parent)
    : PdmDialog("pdmStorageDialog", tr("Storage of the Vault"), {}, parent), session_(session) {
    summary_ = new QLabel(this);
    summary_->setObjectName(QStringLiteral("pdmStorageSummary"));
    summary_->setTextFormat(Qt::PlainText);
    summary_->setWordWrap(true);
    form_->addRow(summary_);
    problems_ = new QTableWidget(0, 4, this);
    problems_->setObjectName(QStringLiteral("pdmStorageProblems"));
    problems_->setHorizontalHeaderLabels({tr("File"), tr("Version"), tr("Size"), tr("Problem")});
    problems_->verticalHeader()->hide();
    problems_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    problems_->setSelectionBehavior(QAbstractItemView::SelectRows);
    problems_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    problems_->setMinimumHeight(180);
    form_->addRow(problems_);
    auto* row = new QHBoxLayout;
    static_cast<void>(AddButton(*row, "pdmStorageCheck", tr("Check Now"), [this]() {
        Run(tr("Checking the files..."),
            [&session = session_](PdmSession::Access& access) {
                return access.client->CheckStorage([&session](std::int64_t done, std::int64_t all) {
                    emit session.Progress(tr("Checked %1 of %2 files").arg(done).arg(all));
                });
            },
            [this]() { return report_.problems.empty() ? tr("All files are there and undamaged.") : tr("Some files need a repair."); });
    }));
    repair_ = AddButton(*row, "pdmStorageRepair", tr("Repair from This Computer"), [this]() { Repair({}); });
    if (!isCloud) {
        fromBackup_ = AddButton(*row, "pdmStorageBackup", tr("Repair from Backup..."), [this]() {
            const QString folder = files::ExistingDirectory(this, tr("Folder of the Backup"));
            if (!folder.isEmpty()) {
                Repair(folder);
            }
        });
    }
    cleanUp_ = AddButton(*row, "pdmStorageCleanUp", tr("Clean Up..."), [this, isCloud]() {
        const QString after = isCloud ? tr("They go into the bin of Google Drive.") : tr("This cannot be undone.");
        if (QMessageBox::question(this, tr("Clean Up"),
                                  tr("Delete %1 (%2) that no version of any file uses? %3").arg(Files(report_.unused), Size(report_.unusedBytes), after)) !=
            QMessageBox::Yes) {
            return;
        }
        const auto cleaned = std::make_shared<Cleaned>();
        Run(tr("Cleaning up..."),
            [cleaned](PdmSession::Access& access) {
                *cleaned = access.client->CleanUp();
                return access.client->Storage();
            },
            [cleaned]() { return tr("Deleted %1 (%2).").arg(Files(cleaned->files), Size(cleaned->bytes)); });
    });
    row->addStretch();
    form_->addRow(row);
    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("pdmStorageState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    form_->addRow(state_);
    connect(&session_, &PdmSession::Progress, state_, &QLabel::setText);
    Finish();
    resize(680, sizeHint().height());
    Run(tr("Reading the vault..."), [](PdmSession::Access& access) { return access.client->Storage(); }, []() { return QString(); });
}

QPushButton* PdmStorageDialog::AddButton(QHBoxLayout& row, const char* name, const QString& text, std::function<void()> run) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(QString::fromLatin1(name));
    button->setAutoDefault(false);
    connect(button, &QPushButton::clicked, this, std::move(run));
    row.addWidget(button);
    buttons_.append(button);
    return button;
}

void PdmStorageDialog::Run(const QString& doing, std::function<Report(PdmSession::Access&)> work, std::function<QString()> done) {
    Say(doing, false);
    for (auto* button : buttons_) {
        button->setEnabled(false);
    }
    const QPointer<PdmStorageDialog> self(this);
    session_.Run<Report>(
        {}, std::move(work),
        [self, done = std::move(done)](const Report& report) {
            if (self) {
                self->Show(report);
                self->Say(done(), !report.problems.empty());
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->Show(self->report_);
                self->Say(QString::fromUtf8(problem.what()), true);
            }
        });
}

void PdmStorageDialog::Repair(const QString& backup) {
    const auto repaired = std::make_shared<int>(0);
    Run(tr("Looking for the right files..."),
        [repaired, problems = report_.problems, folder = std::filesystem::path(backup.toStdU16String())](PdmSession::Access& access) {
            *repaired = access.files->Repair(problems, folder);
            return access.client->Storage();
        },
        [this, repaired]() {
            if (report_.problems.empty()) {
                return tr("Repaired %1.").arg(Files(*repaired));
            }
            return tr("Repaired %1. The others were not found. Another computer or an older backup may still have them.").arg(Files(*repaired));
        });
}

void PdmStorageDialog::Show(const Report& report) {
    report_ = report;
    QString text = tr("%1 in the vault, %2").arg(Files(report.files), Size(report.bytes));
    if (report.lastCheck == 0) {
        text += QLatin1Char('\n') + tr("Not checked yet");
    } else {
        text += QLatin1Char('\n') + tr("Last check: %1").arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(report.lastCheck), QLocale::ShortFormat));
    }
    if (report.unchecked > 0) {
        text += QLatin1Char('\n') + tr("Not checked for a month: %1").arg(Files(report.unchecked));
    }
    text += QLatin1Char('\n') + tr("Unused uploads: %1, %2").arg(Files(report.unused), Size(report.unusedBytes));
    summary_->setText(text);
    problems_->setRowCount(static_cast<int>(report.problems.size()));
    for (int i = 0; i < problems_->rowCount(); ++i) {
        const auto& problem = report.problems[static_cast<std::size_t>(i)];
        const QStringList cells{QString::fromStdString(problem.path), problem.version > 0 ? QString::number(problem.version) : QString(), Size(problem.size),
                                problem.isMissing ? tr("Missing") : tr("Damaged")};
        for (int column = 0; column < cells.size(); ++column) {
            problems_->setItem(i, column, new QTableWidgetItem(cells[column]));
        }
    }
    for (auto* button : buttons_) {
        button->setEnabled(true);
    }
    repair_->setEnabled(!report.problems.empty());
    if (fromBackup_) {
        fromBackup_->setEnabled(!report.problems.empty());
    }
    cleanUp_->setEnabled(report.unused > 0);
}

void PdmStorageDialog::Say(const QString& text, bool problem) {
    state_->setText(text);
    state_->setStyleSheet(problem ? QStringLiteral("color: %1").arg(CurrentTheme().error.name()) : QString());
}

} // namespace spark3d::ui::desktop
