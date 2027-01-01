#include "background_work.hpp"

#include "parameter_dialog.hpp"
#include "picked_file.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QEventLoop>
#include <QProgressDialog>
#include <QPushButton>
#include <QThread>

#include <exception>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

namespace {

constexpr unsigned long kMoment = 250;        // Milliseconds
constexpr uint kStackSize = 64 * 1024 * 1024; // Work on a model can go deep.

/// Large enough for a finger. A progress dialog places its button by the size hint.
class TouchButton : public QPushButton {
public:
    using QPushButton::QPushButton;
    [[nodiscard]] QSize sizeHint() const override { return QPushButton::sizeHint().expandedTo({96, 44}); }
};

QString Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::desktop::DesktopWorkspace", text);
}

std::unique_ptr<QThread> ThreadFor(const std::function<void()>& work) {
    std::unique_ptr<QThread> thread(QThread::create(work));
    thread->setStackSize(kStackSize);
    return thread;
}

/// Runs `work` to its end while the window still draws itself.
void RunToTheEnd(QWidget* parent, const QString& title, const QString& text, const std::function<void()>& work) {
    const auto thread = ThreadFor(work);
    thread->start();
    if (thread->wait(kMoment)) {
        return;
    }
    QProgressDialog progress(text, QString(), 0, 0, ParameterDialog::HostOr(parent));
    progress.setObjectName(QStringLiteral("writeProgress"));
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    progress.setCancelButton(nullptr);
    // The Escape key and the X of the window would hide it.
    QObject::connect(&progress, &QProgressDialog::canceled, &progress, &QWidget::show, Qt::QueuedConnection);
    QEventLoop loop;
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    progress.show();
    if (!thread->isFinished()) {
        loop.exec();
    }
    thread->wait();
}

} // namespace

bool RunInBackground(QWidget* parent, const QString& title, const QString& text, const QString& objectName,
                     const std::function<void(const std::atomic<bool>&)>& work) {
    std::atomic<bool> canceled = false;
    QWidget* const over = ParameterDialog::HostOr(parent);
    QProgressDialog progress(text, QString(), 0, 0, over);
    if (over != parent) {
        progress.setCancelButton(new TouchButton(Tr("Cancel")));
        progress.setMinimumSize(260, 150); // In less room it would make the button smaller.
    } else {
        progress.setCancelButtonText(Tr("Cancel"));
    }
    progress.setObjectName(objectName);
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    QObject::connect(&progress, &QProgressDialog::canceled, &progress, [&]() {
        canceled = true;
        // A step that has begun cannot be stopped halfway.
        progress.setLabelText(Tr("Stopping…"));
        progress.setCancelButton(nullptr);
        progress.show();
    });
    QEventLoop loop;
    const auto thread = ThreadFor([&]() { work(canceled); });
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    progress.show();
    thread->start();
    loop.exec();
    thread->wait();
    progress.hide();
    return !canceled;
}

void WorkAside(const std::function<void()>& work, const std::function<void()>& say) {
    const auto thread = ThreadFor([&work]() {
        try {
            work();
        } catch (const std::exception& ex) { // Whoever needs the result makes it again and tells the user what is wrong.
            qWarning("Work on another thread failed: %s", ex.what());
        }
    });
    thread->start();
    if (thread->wait(kMoment)) {
        return;
    }
    say();
    QEventLoop loop;
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    if (!thread->isFinished()) {
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    }
    thread->wait();
}

kernel::Result<bool> WriteInBackground(QWidget* parent, const QString& title, const QString& file,
                                       const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write) {
    return WritePickedFile(file, [&](const std::filesystem::path& path) {
        auto written = kernel::Result<bool>::Failure("The file could not be written");
        RunToTheEnd(parent, title, Tr("Writing the file…"), [&]() {
            try {
                written = write(path);
            } catch (const std::exception& ex) { // Nothing else would catch it on this thread.
                written = kernel::Result<bool>::Failure(std::string("The file could not be written: ") + ex.what());
            }
        });
        return written;
    });
}

} // namespace spark3d::ui::desktop
