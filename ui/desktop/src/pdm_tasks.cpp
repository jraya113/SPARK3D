#include "pdm_tasks.hpp"

#include <QApplication>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QTableWidget>
#include <QToolButton>

#include <algorithm>
#include <iterator>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString ToDo(const Task& task) {
    switch (task.kind) {
    case Task::Kind::ApproveOrder: return QObject::tr("Approve change order %1").arg(task.order);
    case Task::Kind::ReleaseOrder: return QObject::tr("Release change order %1").arg(task.order);
    case Task::Kind::ReworkOrder: return QObject::tr("Change order %1 came back").arg(task.order);
    case Task::Kind::ApproveFile: return QObject::tr("Approve file");
    case Task::Kind::AnswerNote: return QObject::tr("Answer comment");
    }
    return {};
}

} // namespace

PdmTasks::PdmTasks(PdmSession& session, QToolButton& button, QObject* parent) : QObject(parent), session_(session), button_(button) { button_.hide(); }

void PdmTasks::Clear() {
    ++visit_;
    known_.reset();
    button_.hide();
}

void PdmTasks::Look() {
    session_.Run<std::vector<Task>>(
        {}, [](PdmSession::Access& access) { return access.client->Tasks(); },
        [this, visit = visit_](const std::vector<Task>& tasks) {
            if (visit == visit_) {
                Show(tasks);
            }
        },
        [](const PdmSession::Problem&) {}); // An older server does not know them.
}

void PdmTasks::Show(const std::vector<Task>& tasks) {
    button_.setText(tr("Waiting for You: %1").arg(tasks.size()));
    button_.setVisible(!tasks.empty());
    std::vector<Task> fresh;
    if (known_) {
        std::ranges::copy_if(tasks, std::back_inserter(fresh), [this](const Task& task) { return std::ranges::find(*known_, task) == known_->end(); });
    }
    known_ = tasks;
    if (!fresh.empty()) {
        const auto& first = fresh.front();
        emit Message(fresh.size() == 1 ? tr("New for you from %1: %2, %3").arg(Q(first.by), ToDo(first), Q(first.name)) : tr("New for you: %1 things. Click Waiting for You.").arg(fresh.size()));
        QApplication::alert(button_.window());
    }
}

PdmTasksDialog::PdmTasksDialog(PdmSession& session, QWidget* parent) : PdmListDialog("pdmTasksDialog", tr("Waiting for You"), session, parent) {
    about_ = new QLabel(this);
    about_->setObjectName(QStringLiteral("pdmTasksAbout"));
    about_->setWordWrap(true);
    form_->addRow(about_);
    table_ = AddTable("pdmTasks", {tr("To do"), tr("What"), tr("From"), tr("Since"), tr("Comment")});
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    table_->setMinimumHeight(260);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this]() { Take(); });
    form_->addRow(table_);
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmTasksShow", tr("Show"), [this]() { return !Chosen(*table_).empty(); }, [this]() { Take(); });
    row->addStretch();
    form_->addRow(row);
    AddState("pdmTasksState");
    Finish();
    resize(860, 460);
    Load<std::vector<Task>>([](PdmSession::Access& access) { return access.client->Tasks(); }, [this](const std::vector<Task>& tasks) { Show(tasks); }, {});
}

void PdmTasksDialog::Show(const std::vector<Task>& tasks) {
    tasks_ = tasks;
    about_->setText(tasks.empty() ? tr("Nothing waits for you.") : tr("Select a line and click Show to go on with it."));
    table_->setRowCount(0);
    for (std::size_t i = 0; i < tasks_.size(); ++i) {
        const auto& task = tasks_[i];
        AddLine(*table_, {ToDo(task), Q(task.name), Q(task.by), QLocale().toString(QDateTime::fromSecsSinceEpoch(task.since), QLocale::ShortFormat), Q(task.text).simplified()},
                static_cast<Id>(i));
    }
    FitColumns(*table_);
}

void PdmTasksDialog::Take() {
    if (const auto chosen = Chosen(*table_); !chosen.empty()) {
        toShow_ = tasks_[static_cast<std::size_t>(chosen.front())];
        accept();
    }
}

} // namespace spark3d::ui::desktop
