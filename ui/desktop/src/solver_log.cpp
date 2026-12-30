#include "solver_log.hpp"

#include <QDockWidget>
#include <QEvent>
#include <QFontDatabase>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QVBoxLayout>

#include <utility>

namespace spark3d::ui::desktop {

namespace {
constexpr int kMostLines = 20000; // A long flow study writes more. The oldest ones go.
constexpr int kEveryMs = 100;
} // namespace

SolverLog::SolverLog(QMainWindow& window)
    : QObject(&window),
      window_(window) {
    timer_.setInterval(kEveryMs);
    connect(&timer_, &QTimer::timeout, this, [this]() {
        TakeLines();
        ShowTime();
    });
}

void SolverLog::Make() {
    if (dock_) {
        return;
    }
    dock_ = new QDockWidget(tr("Solver Log"), &window_);
    dock_->setObjectName(QStringLiteral("solverLogDock"));
    dock_->setAllowedAreas(Qt::BottomDockWidgetArea);
    dock_->setFeatures(QDockWidget::DockWidgetClosable);
    auto* pane = new QWidget(dock_);
    auto* column = new QVBoxLayout(pane);
    column->setContentsMargins(6, 4, 6, 6);
    column->setSpacing(4);
    time_ = new QLabel(pane);
    time_->setObjectName(QStringLiteral("solverLogTime"));
    column->addWidget(time_);
    text_ = new QPlainTextEdit(pane);
    text_->setObjectName(QStringLiteral("solverLogText"));
    text_->setReadOnly(true);
    text_->setMaximumBlockCount(kMostLines);
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text_->setMinimumHeight(110);
    column->addWidget(text_);
    dock_->setWidget(pane);
    window_.addDockWidget(Qt::BottomDockWidgetArea, dock_);
    dock_->hide();
    dock_->installEventFilter(this);
}

bool SolverLog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == dock_ && event->type() == QEvent::Close) { // Its cross
        closedByUser_ = true;
    }
    return QObject::eventFilter(watched, event);
}

void SolverLog::Start(const QString& title) {
    Make();
    {
        const std::lock_guard lock(mutex_);
        waiting_.clear();
    }
    text_->clear();
    title_ = title;
    clock_.start();
    timer_.start();
    ShowTime();
    if (!closedByUser_) {
        dock_->show();
    }
}

void SolverLog::Append(const std::string& line) {
    const std::lock_guard lock(mutex_);
    waiting_ << QString::fromStdString(line).trimmed();
}

void SolverLog::TakeLines() {
    QStringList lines;
    {
        const std::lock_guard lock(mutex_);
        lines = std::exchange(waiting_, {});
    }
    if (!lines.isEmpty()) {
        text_->appendPlainText(lines.join(QLatin1Char('\n'))); // Scrolls along when the end is in sight.
    }
}

void SolverLog::ShowTime() {
    time_->setText(tr("%1: %2 s").arg(title_, QLocale().toString(0.001 * static_cast<double>(clock_.elapsed()), 'f', 1)));
}

void SolverLog::Finish(const QString& outcome) {
    timer_.stop();
    TakeLines();
    ShowTime();
    text_->appendPlainText(outcome);
}

void SolverLog::Show(bool on) {
    Make();
    closedByUser_ = !on;
    dock_->setVisible(on);
}

bool SolverLog::IsShown() const {
    return dock_ && !dock_->isHidden();
}

QString SolverLog::Text() const {
    return text_ ? text_->toPlainText() : QString();
}

} // namespace spark3d::ui::desktop
