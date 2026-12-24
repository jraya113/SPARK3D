#include "background_work.hpp"

#include "parameter_dialog.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QProgressDialog>
#include <QPushButton>
#include <QThread>

#include <memory>

namespace spark3d::ui::desktop {

namespace {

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
    const std::unique_ptr<QThread> thread(QThread::create([&]() { work(canceled); }));
    thread->setStackSize(kStackSize);
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    progress.show();
    thread->start();
    loop.exec();
    thread->wait();
    progress.hide();
    return !canceled;
}

} // namespace spark3d::ui::desktop
