// What the Motion tab saves: a table of all values, and a video.
#include "motion_controller.hpp"

#include "animation_player.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#include <QColor>
#include <QFileInfo>
#include <QProgressDialog>

#include <array>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kFramesPerSecond = 30;
constexpr int kWidth = 1280;
constexpr int kHeight = 720;

std::array<double, 3> Rgb(const QColor& color) {
    return {color.redF(), color.greenF(), color.blueF()};
}

} // namespace

void MotionController::SaveTable() {
    const auto* outcome = Compute();
    if (!outcome) {
        return;
    }
    const QString path = files::SaveFileName(ParameterDialog::HostOr(&workspace_), tr("Save Table"),
                                             QString::fromStdString(outcome->study.name) + QStringLiteral(".csv"), tr("Table (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    const auto text = motion::ToCsv(outcome->result, outcome->curves);
    if (const auto written = WritePickedText(path, "\xEF\xBB\xBF" + QByteArray::fromStdString(text)); !written) { // Excel looks for these three bytes.
        workspace_.Refuse(tr("%1 could not be written: %2").arg(ShownFile(path), QString::fromStdString(written.error)));
        return;
    }
    emit workspace_.StatusMessage(tr("Saved %1.").arg(ShownFile(path)));
}

void MotionController::SaveVideo() {
    const auto* outcome = Compute();
    if (!outcome) {
        return;
    }
    const QString videos = tr("Video (*.avi)");
    const QString pictures = tr("Numbered pictures (*.png)");
    QString chosen;
    QString file = files::SaveFileName(ParameterDialog::HostOr(&workspace_), tr("Save Video"),
                                       QString::fromStdString(outcome->study.name) + QStringLiteral(".avi"),
                                       kCoreCanOpenPickedFiles ? videos + QStringLiteral(";;") + pictures : videos, &chosen);
    if (file.isEmpty()) {
        return;
    }
    const QString ending = QFileInfo(file).suffix().toLower();
    if (!IsFileAddress(file) && ending != QLatin1String("avi") && ending != QLatin1String("png")) {
        file += chosen == pictures ? QStringLiteral(".png") : QStringLiteral(".avi");
    }

    viewport::PictureOptions look;
    look.appearance = workspace_.activeAppearanceId_.toStdString();
    look.looks = workspace_.bodyLooks_;
    look.top = Rgb(CurrentTheme().canvasTop);
    look.bottom = Rgb(CurrentTheme().canvasBottom);
    if (workspace_.viewport_) {
        look.camera = workspace_.viewport_->CaptureCameraState();
    }
    look.hiddenBodies.assign(workspace_.hiddenBodies_.begin(), workspace_.hiddenBodies_.end());
    AnimationPlayer player(workspace_.session_, look);
    player.SetMotion(outcome->result.moments.back().seconds, [this, outcome](double seconds) {
        std::vector<viewport::BodyShift> shifts;
        for (const auto& part : outcome->result.model.PlacesAt(outcome->result.At(seconds))) {
            if (const auto f = workspace_.session_.GetFeature(part.featureId)) {
                shifts.push_back({part.bodyId, document::MotionBetween(f->plane, part.place)});
            }
        }
        return shifts;
    });
    QProgressDialog progress(tr("Drawing the pictures…"), tr("Cancel"), 0, 0, &workspace_);
    progress.setObjectName(QStringLiteral("videoProgress"));
    progress.setWindowTitle(tr("Save Video"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setAutoReset(false);
    const auto saved = WritePickedFile(file, [&](const std::filesystem::path& path) {
        const QString trouble = player.Save(QString::fromStdU16String(path.u16string()), kWidth, kHeight, kFramesPerSecond, [&](int done, int all) {
            progress.setMaximum(all);
            progress.setValue(done); // This also lets the window answer.
            return !progress.wasCanceled();
        });
        return trouble.isEmpty() && !progress.wasCanceled() ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(trouble.toStdString());
    });
    const bool isCanceled = progress.wasCanceled();
    progress.reset();
    if (!saved && !saved.error.empty()) {
        workspace_.Refuse(QString::fromStdString(saved.error));
        return;
    }
    emit workspace_.StatusMessage(isCanceled ? tr("Nothing was saved.") : tr("Saved %1.").arg(ShownFile(file)));
}

} // namespace spark3d::ui::desktop
