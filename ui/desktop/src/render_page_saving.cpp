// The finished picture as a file.
#include "render_page.hpp"

#include "picked_file.hpp"
#include "render_page_parts.hpp"

#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>

namespace spark3d::ui::desktop {

using namespace detail;

void RenderPage::SavePicture(const QString& file) {
    if (IsSaving()) {
        return;
    }
    settle_->stop();
    WaitForSnapshot();
    renderer_.Stop();
    prepared_ = Prepare();
    saveFile_ = file;
    saver_ = std::make_unique<render::Renderer>();
    saver_->Start(prepared_, CurrentCamera(), {settings_.width, settings_.height}, settings_.passes);
    saveProgress_->setRange(0, settings_.passes);
    saveProgress_->setValue(0);
    saveProgress_->show();
    cancel_->show();
    save_->setEnabled(false);
    emit Changed(shell::RenderChange::State);
    ShowProgress(tr("Making the picture..."));
    poll_->start();
}

void RenderPage::FinishSaving() {
    if (const int done = saver_->PassesDone(); done != saveProgress_->value()) {
        saveProgress_->setValue(done);
        emit Changed(shell::RenderChange::Progress);
    }
    if (!writing_.valid()) {
        if (saver_->PassesDone() < saver_->PassesWanted() || saver_->IsRunning()) {
            return;
        }
        ShowProgress(tr("Saving the picture..."));
        writing_ = std::async(std::launch::async, [this, file = saveFile_, tone = settings_.tone,
                                                   transparent = settings_.backdrop == render::Backdrop::Transparent]() -> QString {
            const QImage picture = ToImage(saver_->Snapshot(tone), transparent);
            const auto written = WritePickedFile(file, [&picture](const std::filesystem::path& path) {
                QFile out(path);
                const QByteArray ending = QFileInfo(out).suffix().toLower().toLatin1();
                QImageWriter writer(&out, ending.isEmpty() ? QByteArrayLiteral("png") : ending);
                writer.setQuality(writer.format() == "png" ? -1 : 95);
                return writer.write(picture) ? kernel::Result<bool>::Success(true)
                                             : kernel::Result<bool>::Failure(writer.errorString().toStdString());
            });
            return written ? QString() : QString::fromStdString(written.error);
        });
        return;
    }
    if (writing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const QString error = writing_.get();
    const QString file = saveFile_;
    CancelSaving();
    if (error.isEmpty()) {
        emit Message(tr("Saved %1").arg(ShownFile(file)));
        emit Saved(file);
    } else {
        emit Refused(tr("The picture was not saved. %1.").arg(error));
    }
}

void RenderPage::CancelSaving() {
    if (!IsSaving()) {
        return;
    }
    if (writing_.valid()) {
        writing_.wait();
        writing_ = {};
    }
    saver_.reset();
    saveProgress_->hide();
    cancel_->hide();
    save_->setEnabled(true);
    emit Changed(shell::RenderChange::Progress);
    emit Changed(shell::RenderChange::State);
    if (active_) {
        Restart(true, false);
    } else {
        poll_->stop();
    }
}

} // namespace spark3d::ui::desktop
