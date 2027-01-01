#include "point_snap.hpp"

#include "assemble_tool.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::EdgePoint;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

constexpr double kSnapReach = 11.0; // In pixels, where a click may also mean the whole face
constexpr int kSnapDelayMs = 40;

/// The dot at the point that a click would take.
class SnapMark final : public QWidget {
public:
    explicit SnapMark(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("snapMark"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        resize(17, 17);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::white, 1.5));
        painter.setBrush(QColor(30, 150, 60));
        painter.drawEllipse(QRectF(2.5, 2.5, 12.0, 12.0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawEllipse(QRectF(6.5, 6.5, 4.0, 4.0));
    }
};

} // namespace

PointSnap::PointSnap(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {}

std::optional<PointSnap::SnapPoint> PointSnap::SnapAt(const QPointF& at, const SelectionInfo& item, bool always) const {
    if (!workspace_.viewport_ || (item.kind != SelectionKind::Face && item.kind != SelectionKind::Edge)) {
        return std::nullopt;
    }
    const auto shape = workspace_.session_.GetBodyShape(item.bodyId);
    if (!shape) {
        return std::nullopt;
    }
    const auto faces = workspace_.session_.ListFaces(item.bodyId);
    const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return item.kind == SelectionKind::Face && f.currentIndex == item.occtIndex; });
    const bool isFlat = face != faces.end() && face->info.surfaceType == kernel::FaceSurfaceType::Plane;
    const auto around = item.kind == SelectionKind::Edge ? std::vector<int>{item.occtIndex} : kernel::EdgesOfFace(shape.value, item.occtIndex);
    const auto loose = workspace_.loose_.find(item.bodyId);
    std::optional<SnapPoint> best;
    double nearest = always ? 1.0e9 : kSnapReach;
    const auto offer = [&](const kernel::Vec3& point, std::string id) {
        const auto drawn = loose == workspace_.loose_.end() ? point : document::PointIn(loose->second, point);
        const auto pixel = workspace_.viewport_->PixelOf(drawn);
        if (!pixel) {
            return;
        }
        if (const double away = std::hypot(pixel->x() - at.x(), pixel->y() - at.y()); away < nearest) {
            nearest = away;
            best = SnapPoint{std::move(id), *pixel};
        }
    };
    for (const auto& edge : workspace_.session_.ListEdges(item.bodyId)) {
        if (std::find(around.begin(), around.end(), edge.currentIndex) == around.end() ||
            (item.kind == SelectionKind::Face && kernel::IsSeam(shape.value, item.occtIndex, edge.currentIndex))) {
            continue;
        }
        const auto& e = edge.info;
        const auto place = [&](const kernel::Vec3& point, EdgePoint which) { offer(point, document::PointOnItem(item.subId, edge.id, which)); };
        // A click on a round edge or a round face means its axis too, and not only the point in the middle.
        if (e.curveType == kernel::EdgeCurveType::Circle && (always || isFlat)) {
            place(e.center, EdgePoint::Center);
        }
        if (!e.closed) {
            place(e.start, EdgePoint::Start);
            place(e.midpoint, EdgePoint::Middle);
            place(e.end, EdgePoint::End);
        }
    }
    if (always) { // A joint in the middle of the face or the edge needs no point of its own.
        if (const auto whole = document::FindHeldItem(workspace_.session_, item.bodyId, item.subId, true)) {
            offer(whole.value.point, item.subId);
        }
    }
    return best;
}

bool PointSnap::SnapsToPoints(bool& always) const {
    if (workspace_.assembleTool_->IsRunning()) {
        always = false;
        return true;
    }
    const auto* panel = ParameterDialog::Current();
    const auto* field = panel ? panel->ActiveField() : nullptr;
    always = field && field->points == PickField::Points::Always;
    return field && field->points != PickField::Points::None;
}

void PointSnap::WaitForSnap(const QPoint& at) {
    bool always = false;
    if (!SnapsToPoints(always)) {
        HideSnap();
        return;
    }
    if (!snapTimer_) {
        snapTimer_ = new QTimer(this);
        snapTimer_->setSingleShot(true);
        snapTimer_->setInterval(kSnapDelayMs);
        connect(snapTimer_, &QTimer::timeout, this, &PointSnap::ShowSnap);
    }
    snapPointer_ = at;
    snapTimer_->start();
}

void PointSnap::ShowSnap() {
    bool always = false;
    const auto snap = workspace_.viewport_ && SnapsToPoints(always)
                          ? SnapAt(snapPointer_, workspace_.viewport_->ItemAt(snapPointer_.x(), snapPointer_.y(), workspace_.viewport_->CurrentSelectionFilter()), always)
                          : std::nullopt;
    if (!snap) {
        HideSnap();
        return;
    }
    if (!snapMark_) {
        snapMark_ = new SnapMark(workspace_.viewportHost_);
    }
    const QPoint middle = workspace_.viewport_->mapTo(workspace_.viewportHost_, snap->pixel.toPoint());
    snapMark_->move(middle - QPoint(snapMark_->width() / 2, snapMark_->height() / 2));
    snapMark_->show();
    snapMark_->raise();
}

void PointSnap::HideSnap() {
    if (snapTimer_) {
        snapTimer_->stop();
    }
    if (snapMark_) {
        snapMark_->hide();
    }
}

SelectionInfo PointSnap::Snapped(SelectionInfo item) const {
    bool always = false;
    if (workspace_.pickedByMouse_ && SnapsToPoints(always)) {
        if (const auto snap = SnapAt(workspace_.pressedAt_, item, always)) {
            item.subId = snap->itemId;
        }
    }
    return item;
}

} // namespace spark3d::ui::desktop
