#include "animation_player.hpp"

#include "file_path.hpp"
#include "spark3d/io/avi_writer.hpp"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QOpenGLContext>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <span>
#include <string>

namespace spark3d::ui::desktop {

using document::AnimationAction;

AnimationPlayer::AnimationPlayer(const document::ICommandSession& session, viewport::PictureOptions look, double explodedPercent)
    : session_(session), look_(std::move(look)), explodedPercent_(explodedPercent) {}

void AnimationPlayer::SetAnimation(document::Animation animation) {
    animation_ = std::move(animation);
    copy_.reset();
}

void AnimationPlayer::SetMotion(double seconds, std::function<std::vector<viewport::BodyShift>(double)> shiftsAt) {
    motionSeconds_ = seconds;
    shiftsAt_ = std::move(shiftsAt);
}

QImage AnimationPlayer::At(double seconds, int width, int height) {
    error_.clear();
    const bool movesModel = std::any_of(animation_.actions.begin(), animation_.actions.end(),
                                        [](const auto& action) { return !document::ChangesView(action.kind); });
    if (!copy_ || (movesModel && seconds < shown_)) {
        copy_ = session_.Copy(); // A mechanism has to go through its positions in order.
        shown_ = -1.0;
    }
    if (movesModel && seconds != shown_) {
        if (const auto result = document::ShowAt(*copy_, animation_, seconds); !result.ok) {
            error_ = QString::fromStdString(result.error);
            copy_.reset();
            return {};
        }
        shown_ = seconds;
    }

    auto options = look_;
    options.width = width;
    options.height = height;
    options.camera = viewport::TurnedAndZoomed(look_.camera.value_or(viewport::CameraState{}),
                                               document::ValueAt(animation_, AnimationAction::Kind::TurnView, {}, seconds).value_or(0.0),
                                               document::ValueAt(animation_, AnimationAction::Kind::ZoomView, {}, seconds).value_or(1.0));

    const double apart = 0.01 * document::ValueAt(animation_, AnimationAction::Kind::ExplodeView, {}, seconds).value_or(explodedPercent_);
    if (apart > 0.0) {
        for (auto& shift : options.exploded) {
            auto& by = shift.motion.origin;
            by = {apart * by.x, apart * by.y, apart * by.z};
        }
    } else {
        options.exploded.clear();
    }

    if (std::any_of(animation_.actions.begin(), animation_.actions.end(), [](const auto& action) { return document::ChangesPart(action.kind); })) {
        if (apart <= 0.0) {
            options.trails = false; // Those belong to the exploded view.
        }
        if (!PlaceParts(seconds, options)) {
            return {};
        }
    }

    if (shiftsAt_) {
        options.exploded = shiftsAt_(seconds);
        options.trails = false;
    }

    // The painter has an OpenGL context of its own. Afterwards Qt expects its own one again.
    QOpenGLContext* const current = QOpenGLContext::currentContext();
    QSurface* const surface = current ? current->surface() : nullptr;
    const auto picture = painter_.Draw(*copy_, options);
    if (current) {
        current->makeCurrent(surface);
    }
    if (!picture) {
        error_ = QString::fromStdString(picture.error);
        return {};
    }
    const auto& p = picture.value;
    return QImage(p.rgb.data(), p.width, p.height, static_cast<qsizetype>(p.width) * 3, QImage::Format_RGB888).copy();
}

bool AnimationPlayer::PlaceParts(double seconds, viewport::PictureOptions& options) {
    const auto bodies = copy_->ListBodies();
    std::set<std::string> done;
    for (const auto& action : animation_.actions) {
        if (!document::ChangesPart(action.kind) || !done.insert(action.target).second) {
            continue;
        }
        const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& each) { return each.id == action.target; });
        if (body == bodies.end()) {
            error_ = QCoreApplication::translate("AnimationPlayer", "A part that the animation moves or shows was deleted");
            return false;
        }
        const auto& box = body->bounds;
        const kernel::Vec3 middle{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
        if (auto motion = document::PartMotionAt(animation_, body->id, middle, seconds)) {
            const auto shift = std::find_if(options.exploded.begin(), options.exploded.end(), [&](const auto& each) { return each.bodyId == body->id; });
            if (shift == options.exploded.end()) {
                options.exploded.push_back({body->id, *motion});
            } else {
                const auto& by = shift->motion.origin;
                motion->origin = {motion->origin.x + by.x, motion->origin.y + by.y, motion->origin.z + by.z};
                shift->motion = *motion;
            }
        }
        if (const auto percent = document::ValueAt(animation_, AnimationAction::Kind::ShowPart, body->id, seconds)) {
            std::erase(options.hiddenBodies, body->id);
            if (*percent < 0.5) {
                options.hiddenBodies.push_back(body->id);
            } else if (*percent < 100.0) {
                auto look = std::find_if(options.looks.begin(), options.looks.end(), [&](const auto& each) { return each.bodyId == body->id; });
                if (look == options.looks.end()) {
                    look = options.looks.insert(options.looks.end(), viewport::BodyLook{body->id, {}});
                }
                look->opacity = 0.01 * *percent;
            }
        }
    }
    return true;
}

QString AnimationPlayer::Save(const QString& file, int width, int height, int framesPerSecond, const std::function<bool(int, int)>& goOn) {
    const auto text = [](const char* source) { return QCoreApplication::translate("AnimationPlayer", source); };
    const QFileInfo info(file);
    const bool pictures = info.suffix().compare(QLatin1String("png"), Qt::CaseInsensitive) == 0;
    const int count = static_cast<int>(std::ceil((shiftsAt_ ? motionSeconds_ : document::DurationOf(animation_)) * framesPerSecond)) + 1;
    copy_.reset(); // Every video of the same animation then comes out the same.

    // Until everything is written, a video has another name, so that an older one stays if this fails.
    const QString unfinished = file + QStringLiteral(".part");
    QStringList written;
    QString problem;
    bool stopped = false;
    {
        std::optional<io::AviWriter> video;
        if (!pictures) {
            auto made = io::AviWriter::Create(ToPath(unfinished), width, height, framesPerSecond);
            if (!made) {
                return QString::fromStdString(made.error);
            }
            video = std::move(made.value);
            written << unfinished;
        }
        for (int i = 0; i < count && problem.isEmpty() && !stopped; ++i) {
            const QImage image = At(static_cast<double>(i) / framesPerSecond, width, height);
            if (image.isNull()) {
                problem = error_;
            } else if (pictures) {
                const QString name = QStringLiteral("%1/%2_%3.png").arg(info.path(), info.completeBaseName()).arg(i + 1, 5, 10, QLatin1Char('0'));
                if (QFile::exists(name)) {
                    problem = text("The folder already has pictures with this name. Choose another name.");
                } else {
                    written << name;
                    if (!image.save(name, "PNG")) {
                        problem = text("The pictures could not be written");
                    }
                }
            } else {
                QByteArray jpeg;
                QBuffer buffer(&jpeg);
                if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "JPEG", 92)) {
                    problem = text("The pictures of the video could not be made");
                } else {
                    problem = QString::fromStdString(video->AddFrame(
                        std::span(reinterpret_cast<const std::uint8_t*>(jpeg.constData()), static_cast<std::size_t>(jpeg.size()))));
                }
            }
            stopped = problem.isEmpty() && !goOn(i + 1, count);
        }
        if (video && problem.isEmpty() && !stopped) {
            problem = QString::fromStdString(video->Finish());
        }
    }
    if (problem.isEmpty() && !stopped) {
        if (pictures || ((!QFile::exists(file) || QFile::remove(file)) && QFile::rename(unfinished, file))) {
            return {};
        }
        problem = text("The video could not be written. Another program may be using the file.");
    }
    for (const auto& name : written) {
        QFile::remove(name);
    }
    return problem;
}

} // namespace spark3d::ui::desktop
