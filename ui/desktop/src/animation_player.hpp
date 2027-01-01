#pragma once

#include "spark3d/document/animation.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/render_image.hpp"

#include <QImage>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

namespace spark3d::ui::desktop {

/// Draws the pictures of an animation, on a copy of the document.
class AnimationPlayer {
public:
    /// `look` holds the camera at the beginning, the background, the appearance and the full exploded
    /// view, of which `explodedPercent` is shown while no action changes it.
    AnimationPlayer(const document::ICommandSession& session, viewport::PictureOptions look, double explodedPercent = 0.0);

    void SetAnimation(document::Animation animation);
    [[nodiscard]] const document::Animation& Animation() const { return animation_; }
    /// Shows a motion that was worked out before in place of actions. `shiftsAt` says how far the parts are from their places.
    void SetMotion(double seconds, std::function<std::vector<viewport::BodyShift>(double)> shiftsAt);

    /// The picture at a time, or an empty one. Then Error() says why.
    [[nodiscard]] QImage At(double seconds, int width, int height);
    [[nodiscard]] QString Error() const { return error_; }

    /// Writes an AVI video, or numbered PNG pictures if the name ends with .png. `goOn` gets the
    /// number of finished pictures and of all, and returns false to stop. Leaves no unfinished files.
    /// Returns what went wrong, or an empty text. A stop is no error.
    [[nodiscard]] QString Save(const QString& file, int width, int height, int framesPerSecond, const std::function<bool(int, int)>& goOn);

private:
    /// Moves, turns, shows and hides single bodies. False when one is gone.
    [[nodiscard]] bool PlaceParts(double seconds, viewport::PictureOptions& options);

    const document::ICommandSession& session_;
    viewport::PictureOptions look_;
    double explodedPercent_;
    document::Animation animation_;
    double motionSeconds_ = 0.0;
    std::function<std::vector<viewport::BodyShift>(double)> shiftsAt_;
    std::unique_ptr<document::ICommandSession> copy_;
    double shown_ = -1.0; // The time that the copy shows
    viewport::PicturePainter painter_;
    QString error_;
};

} // namespace spark3d::ui::desktop
