#include "plugin_run.hpp"

#include "plugin_controller.hpp"

#include <QThread>

#include <chrono>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr std::chrono::seconds kLongest{120};
constexpr qsizetype kMostPrinted = 600;
constexpr uint kStackSize = 16U * 1024U * 1024U; // Open CASCADE needs more than a thread gets on Windows

} // namespace

PluginRun::PluginRun(const document::ICommandSession& session, QString script, QObject* parent)
    : QObject(parent),
      session_(session),
      script_(std::move(script)) {
    // More than once, because a script that has not begun yet cannot be stopped.
    stopping_.setInterval(20);
    connect(&stopping_, &QTimer::timeout, this, [this]() { job_->runner.Stop(); });
}

PluginRun::~PluginRun() {
    if (thread_) {
        do {
            job_->runner.Stop();
        } while (!thread_->wait(20));
    }
}

void PluginRun::Start(const QString& answers) {
    if (!thread_) {
        Launch(answers);
        return;
    }
    const bool isSame = job_->answers == answers && job_->start == session_.ContentId() && !stopping_.isActive();
    if (isSame) {
        next_.reset();
        return;
    }
    next_ = answers;
    stopping_.start();
}

void PluginRun::Stop() {
    next_.reset();
    if (thread_) {
        stopping_.start();
    }
}

bool PluginRun::IsDone(const QString& answers) const {
    return job_ && !thread_ && !job_->result.stopped && job_->answers == answers && job_->start == session_.ContentId();
}

void PluginRun::Launch(const QString& answers) {
    job_ = std::make_unique<Job>();
    job_->copy = session_.Copy();
    job_->start = job_->copy->ContentId();
    job_->answers = answers;
    thread_.reset(QThread::create([job = job_.get(), script = script_]() {
        const auto print = [job](const QString& text) { job->printed = (job->printed + text + QLatin1Char('\n')).right(kMostPrinted); };
        job->result = job->runner.Run(script, *job->copy, print, {job->answers, kLongest, PluginController::kMostFeatures});
    }));
    connect(thread_.get(), &QThread::finished, this, &PluginRun::End);
    thread_->setStackSize(kStackSize);
    thread_->start(QThread::NormalPriority);
}

void PluginRun::End() {
    stopping_.stop();
    thread_->wait();
    thread_.release()->deleteLater(); // It is what called this.
    if (next_) {
        Launch(*std::exchange(next_, std::nullopt));
        return;
    }
    emit Finished();
}

} // namespace spark3d::ui::desktop
