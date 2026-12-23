#include "flat_sheet_view.hpp"

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "theme.hpp"

#include <QColor>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using viewport::CameraState;

namespace {

constexpr int kUnfoldMs = 1500;
constexpr int kFoldMs = 900;

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

} // namespace

FlatSheetView::FlatSheetView(viewport::ViewportWidget& view, const QWidget& cover, std::string bodyId,
                             const sheetmetal::FlatPattern& pattern, sheetmetal::SheetMotion motion, Projection inProjection,
                             bool animate)
    : view_(view),
      living_(&view),
      cover_(cover),
      bodyId_(std::move(bodyId)),
      place_(pattern.place),
      motion_(std::move(motion)),
      inProjection_(std::move(inProjection)),
      animate_(animate) {
    for (const auto& bend : pattern.bends) {
        up_.push_back(bend.up);
    }
    view_.FinishTurn();
    before_ = view_.CaptureCameraState();
    view_.SetStandIn(Drawing(0.0));
    play_.setEasingCurve(QEasingCurve::InOutCubic);
    connect(&play_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) { Draw(value.toDouble()); });
    connect(&play_, &QVariantAnimation::finished, this, [this]() {
        if (const auto done = std::exchange(played_, {})) {
            done();
        }
    });
}

FlatSheetView::~FlatSheetView() {
    ending_ = true;
    played_ = {};
    play_.stop();
    if (living_) {
        view_.SetStandIn(std::nullopt);
        view_.TurnTo(before_, animate_);
    }
}

void FlatSheetView::Unfold() {
    if (!animate_) {
        Draw(1.0);
        view_.TurnTo(Above(), false);
        return;
    }
    view_.TurnTo(Beside(), true, [this]() {
        if (ending_) {
            return;
        }
        Play(1.0, kUnfoldMs, [this, beside = view_.CaptureCameraState()]() {
            // Whoever has turned the view meanwhile wants to see it from there.
            if (view_.CaptureCameraState() == beside) {
                view_.TurnTo(Above(), true);
            }
        });
    });
}

void FlatSheetView::Fold(std::function<void()> done) {
    if (!animate_ || shown_ <= 0.0) {
        Draw(0.0);
        done();
        return;
    }
    view_.TurnTo(Beside(), true, [this, done = std::move(done)]() {
        if (!ending_) {
            Play(0.0, kFoldMs, done);
        }
    });
}

void FlatSheetView::ShowAt(double flat) {
    played_ = {};
    play_.stop();
    Draw(flat);
}

void FlatSheetView::Highlight(int bend) {
    if (highlighted_ != bend) {
        highlighted_ = bend;
        view_.SetStandIn(Drawing(shown_));
    }
}

void FlatSheetView::Play(double to, int milliseconds, std::function<void()> done) {
    played_ = {};
    play_.stop();
    played_ = std::move(done);
    play_.setStartValue(shown_);
    play_.setEndValue(to);
    play_.setDuration(milliseconds);
    play_.start();
}

void FlatSheetView::Draw(double flat) {
    if (flat == shown_) {
        return;
    }
    shown_ = flat;
    const auto step = motion_.At(flat);
    view_.MoveStandIn(step.points, step.normals);
    emit Moved(flat);
}

viewport::StandIn FlatSheetView::Drawing(double flat) const {
    auto step = motion_.At(flat);
    viewport::StandIn drawing;
    drawing.bodyId = bodyId_;
    drawing.points = std::move(step.points);
    drawing.normals = std::move(step.normals);
    drawing.triangles = motion_.Triangles();
    drawing.edges = motion_.Edges();
    for (const auto& line : motion_.BendLines()) {
        const QColor color = up_[static_cast<std::size_t>(line.bend)] ? CurrentTheme().accent : CurrentTheme().error;
        drawing.marks.push_back({line.from,
                                 line.to,
                                 {static_cast<std::uint8_t>(color.red()), static_cast<std::uint8_t>(color.green()),
                                  static_cast<std::uint8_t>(color.blue())},
                                 line.bend == highlighted_});
    }
    return drawing;
}

CameraState FlatSheetView::Framed(const CameraState& camera, const std::vector<std::array<float, 3>>& points) const {
    const double width = std::max(1, view_.width());
    const double height = std::max(1, view_.height());
    double left = 0.0;
    double right = 0.0;
    if (cover_.isVisible()) {
        const QRect over(view_.mapFromGlobal(cover_.mapToGlobal(QPoint(0, 0))), cover_.size());
        const QRect hidden = over.intersected(view_.rect());
        if (!hidden.isEmpty() && hidden.width() < 0.6 * width) {
            (hidden.center().x() < 0.5 * width ? left : right) =
                hidden.center().x() < 0.5 * width ? hidden.right() + 1.0 : width - hidden.left();
        }
    }
    std::vector<Vec3> all;
    all.reserve(points.size());
    for (const auto& p : points) {
        all.push_back({p[0], p[1], p[2]});
    }
    CameraState out = viewport::FittingCamera(camera, all, (width - left - right) / height, 0.84);
    // The middle of the free part takes the place of the middle of the view.
    const Vec3 middle{out.focalPoint[0], out.focalPoint[1], out.focalPoint[2]};
    const double aside = 0.5 * (right - left) * viewport::ModelPerPixel(out, height, middle);
    const Vec3 way = viewport::AxesOf(out).right;
    const std::array<double, 3> shift{aside * way.x, aside * way.y, aside * way.z};
    for (std::size_t i = 0; i < 3; ++i) {
        out.position[i] += shift[i];
        out.focalPoint[i] += shift[i];
    }
    return inProjection_(out);
}

CameraState FlatSheetView::Beside() const {
    const CameraState now = view_.CaptureCameraState();
    const Vec3& n = place_.normal;
    const Vec3& x = place_.xDir;
    const Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    Vec3 direction = viewport::DirectionToCamera(before_);
    Vec3 up = viewport::AxesOf(before_).up;
    const double above = Dot(direction, n);
    if (above < 0.3 || above > 0.9) { // From below, along the sheet, or from right above
        direction = {n.x + 0.5 * x.x - 0.9 * y.x, n.y + 0.5 * x.y - 0.9 * y.y, n.z + 0.5 * x.z - 0.9 * y.z};
        up = n;
    }
    std::vector<std::array<float, 3>> points;
    for (const double flat : {0.0, 0.5, 1.0}) {
        const auto step = motion_.At(flat);
        points.insert(points.end(), step.points.begin(), step.points.end());
    }
    return Framed(viewport::FacingCamera(now, place_.origin, direction, up), points);
}

CameraState FlatSheetView::Above() const {
    const Vec3& n = place_.normal;
    const Vec3& x = place_.xDir;
    const Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    return Framed(viewport::FacingCamera(view_.CaptureCameraState(), place_.origin, n, y), motion_.At(1.0).points);
}

} // namespace spark3d::ui::desktop
