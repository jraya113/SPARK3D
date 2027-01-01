// The page Checks of a change order in Spark Vault.
#include "pdm_order_checks.hpp"

#include "beside.hpp"
#include "file_path.hpp"
#include "model_rules.hpp"
#include "pdm_copies.hpp"
#include "theme.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr std::int64_t kMostToFetch = 200 * 1024 * 1024; // Bytes, of a file and all its parts

} // namespace

PdmOrderChecks::PdmOrderChecks(PdmSession& session, QWidget* parent) : QWidget(parent), session_(session) {
    auto* column = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 3, this);
    table_->setObjectName(QStringLiteral("pdmOrderChecks"));
    table_->setHorizontalHeaderLabels({tr("File"), tr("Kind"), tr("What to look at")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setWordWrap(true);
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    connect(table_->horizontalHeader(), &QHeaderView::sectionResized, table_, &QTableWidget::resizeRowsToContents, Qt::QueuedConnection);
    column->addWidget(table_, 1);
    auto* row = new QHBoxLayout;
    button_ = new QPushButton(tr("Check Again"), this);
    button_->setObjectName(QStringLiteral("pdmOrderCheckAgain"));
    button_->setAutoDefault(false);
    connect(button_, &QPushButton::clicked, this, [this]() {
        step_ = Step::Waiting;
        Start();
    });
    row->addWidget(button_);
    state_ = new QLabel(this);
    state_->setObjectName(QStringLiteral("pdmOrderCheckState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    row->addWidget(state_, 1);
    column->addLayout(row);
    SayState();
}

PdmOrderChecks::~PdmOrderChecks() { ++*asked_; }

void PdmOrderChecks::SetFiles(const std::vector<OrderFile>& files) {
    std::vector<Checked> wanted;
    for (const auto& file : files) {
        if (file.action == OrderAction::Release) {
            wanted.push_back({file.file, file.version, QString::fromStdString(file.path)});
        }
    }
    if (wanted != files_) {
        ++*asked_;
        files_ = std::move(wanted);
        step_ = Step::Waiting;
        table_->setRowCount(0);
    }
    SayState();
    if (isVisible()) {
        Start();
    }
}

void PdmOrderChecks::Start() {
    if (step_ != Step::Waiting || files_.empty()) {
        return;
    }
    ++*asked_;
    step_ = Step::Working;
    next_ = 0;
    errors_ = 0;
    warnings_ = 0;
    table_->setRowCount(0);
    Next();
}

void PdmOrderChecks::Next() {
    if (next_ == files_.size()) {
        step_ = Step::Done;
        SayState();
        return;
    }
    SayState();
    Check(files_[next_++], *asked_);
}

void PdmOrderChecks::Check(const Checked& file, int number) {
    const QPointer<PdmOrderChecks> self(this);
    session_.Run<PdmCopies>(
        {},
        [id = file.file, version = file.version](PdmSession::Access& access) {
            const auto list = FetchVersion(*access.client, id, version);
            std::int64_t size = 0;
            for (const auto& item : list) {
                size += item.size;
            }
            return list.empty() || size > kMostToFetch ? PdmCopies{} : CopyAside(*access.files, list);
        },
        [self, file, number](const PdmCopies& copies) {
            if (!self || number != *self->asked_) {
                return;
            }
            if (!copies.folder) {
                self->Took(file, {{tr("The file is too large to be checked here"), false}});
                return;
            }
            DoBeside(
                *self,
                [copies, number, asked = self->asked_, rules = KeptModelRules()]() { return CheckForRelease(copies.file, rules, [&]() { return number == *asked; }, ToPath(copies.folder->path())); },
                [self, file, number](const std::vector<ReleaseFinding>& found) {
                    if (self && number == *self->asked_) {
                        self->Took(file, found);
                    }
                });
        },
        [self, file, number](const PdmSession::Problem& problem) {
            if (self && number == *self->asked_) {
                self->Took(file, {{QString::fromUtf8(problem.what()), true}});
            }
        });
}

void PdmOrderChecks::Took(const Checked& file, const std::vector<ReleaseFinding>& found) {
    for (const auto& one : found) {
        (one.isError ? errors_ : warnings_) += 1;
        const int row = table_->rowCount();
        table_->insertRow(row);
        auto* name = new QTableWidgetItem(file.path.section(QLatin1Char('/'), -1));
        name->setToolTip(file.path);
        table_->setItem(row, 0, name);
        auto* kind = new QTableWidgetItem(one.isError ? tr("Error") : tr("Warning"));
        if (one.isError) {
            kind->setForeground(CurrentTheme().error);
        }
        table_->setItem(row, 1, kind);
        table_->setItem(row, 2, new QTableWidgetItem(one.text));
    }
    table_->resizeColumnToContents(0);
    table_->setColumnWidth(0, std::min(table_->columnWidth(0), 260));
    table_->resizeRowsToContents();
    Next();
}

QString PdmOrderChecks::Said() const {
    if (files_.empty()) {
        return {};
    }
    switch (step_) {
    case Step::Waiting: return tr("The files have not been checked. The page Checks does that.");
    case Step::Working: return tr("The files are still being checked.");
    case Step::Done: break;
    }
    return errors_ + warnings_ == 0 ? tr("The checks found nothing wrong.") : tr("The checks found errors: %1, warnings: %2. See the page Checks.").arg(errors_).arg(warnings_);
}

void PdmOrderChecks::SayState() {
    button_->setEnabled(step_ == Step::Done);
    if (files_.empty()) {
        state_->setText(tr("There are no files to check in this order."));
    } else if (step_ == Step::Working && next_ < files_.size()) {
        state_->setText(tr("Checking file %1 of %2: %3").arg(next_ + 1).arg(files_.size()).arg(files_[next_].path));
    } else if (step_ == Step::Done) {
        state_->setText(errors_ + warnings_ == 0 ? tr("Files checked: %1. Nothing is wrong.").arg(files_.size())
                                                 : tr("Files checked: %1. Errors: %2. Warnings: %3.").arg(files_.size()).arg(errors_).arg(warnings_));
    } else {
        state_->clear();
    }
}

} // namespace spark3d::ui::desktop
