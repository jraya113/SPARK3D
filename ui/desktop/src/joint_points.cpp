// Corners, middles and centers that a click for a constraint or a joint snaps to, and Assemble.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assemble_tool.hpp"
#include "numbered_name.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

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

std::optional<DesktopWorkspace::SnapPoint> DesktopWorkspace::SnapAt(const QPointF& at, const SelectionInfo& item, bool always) const {
    if (!viewport_ || (item.kind != SelectionKind::Face && item.kind != SelectionKind::Edge)) {
        return std::nullopt;
    }
    const auto shape = session_.GetBodyShape(item.bodyId);
    if (!shape) {
        return std::nullopt;
    }
    const auto faces = session_.ListFaces(item.bodyId);
    const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return item.kind == SelectionKind::Face && f.currentIndex == item.occtIndex; });
    const bool isFlat = face != faces.end() && face->info.surfaceType == kernel::FaceSurfaceType::Plane;
    const auto around = item.kind == SelectionKind::Edge ? std::vector<int>{item.occtIndex} : kernel::EdgesOfFace(shape.value, item.occtIndex);
    const auto loose = loose_.find(item.bodyId);
    std::optional<SnapPoint> best;
    double nearest = always ? 1.0e9 : kSnapReach;
    const auto offer = [&](const kernel::Vec3& point, std::string id) {
        const auto drawn = loose == loose_.end() ? point : document::PointIn(loose->second, point);
        const auto pixel = viewport_->PixelOf(drawn);
        if (!pixel) {
            return;
        }
        if (const double away = std::hypot(pixel->x() - at.x(), pixel->y() - at.y()); away < nearest) {
            nearest = away;
            best = SnapPoint{std::move(id), *pixel};
        }
    };
    for (const auto& edge : session_.ListEdges(item.bodyId)) {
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
        if (const auto whole = document::FindHeldItem(session_, item.bodyId, item.subId, true)) {
            offer(whole.value.point, item.subId);
        }
    }
    return best;
}

bool DesktopWorkspace::SnapsToPoints(bool& always) const {
    if (assembleTool_->IsRunning()) {
        always = false;
        return true;
    }
    const auto* panel = ParameterDialog::Current();
    const auto* field = panel ? panel->ActiveField() : nullptr;
    always = field && field->points == PickField::Points::Always;
    return field && field->points != PickField::Points::None;
}

void DesktopWorkspace::WaitForSnap(const QPoint& at) {
    bool always = false;
    if (!SnapsToPoints(always)) {
        HideSnap();
        return;
    }
    if (!snapTimer_) {
        snapTimer_ = new QTimer(this);
        snapTimer_->setSingleShot(true);
        snapTimer_->setInterval(kSnapDelayMs);
        connect(snapTimer_, &QTimer::timeout, this, &DesktopWorkspace::ShowSnap);
    }
    snapPointer_ = at;
    snapTimer_->start();
}

void DesktopWorkspace::ShowSnap() {
    bool always = false;
    const auto snap = viewport_ && SnapsToPoints(always)
                          ? SnapAt(snapPointer_, viewport_->ItemAt(snapPointer_.x(), snapPointer_.y(), viewport_->CurrentSelectionFilter()), always)
                          : std::nullopt;
    if (!snap) {
        HideSnap();
        return;
    }
    if (!snapMark_) {
        snapMark_ = new SnapMark(viewportHost_);
    }
    const QPoint middle = viewport_->mapTo(viewportHost_, snap->pixel.toPoint());
    snapMark_->move(middle - QPoint(snapMark_->width() / 2, snapMark_->height() / 2));
    snapMark_->show();
    snapMark_->raise();
}

void DesktopWorkspace::HideSnap() {
    if (snapTimer_) {
        snapTimer_->stop();
    }
    if (snapMark_) {
        snapMark_->hide();
    }
}

SelectionInfo DesktopWorkspace::Snapped(SelectionInfo item) const {
    bool always = false;
    if (pickedByMouse_ && SnapsToPoints(always)) {
        if (const auto snap = SnapAt(pressedAt_, item, always)) {
            item.subId = snap->itemId;
        }
    }
    return item;
}

SelectionInfo DesktopWorkspace::DatumItem(const std::string& itemId) const {
    const std::string body = document::BodyOfItem(itemId);
    return {SelectionKind::Datum, body, itemId, -1, DatumName(itemId).toStdString()};
}

QString DesktopWorkspace::DatumName(const std::string& itemId) const {
    static const std::map<std::string, const char*, std::less<>> kOrigin{
        {"origin/yz", QT_TR_NOOP("YZ Plane")}, {"origin/xz", QT_TR_NOOP("XZ Plane")}, {"origin/xy", QT_TR_NOOP("XY Plane")},
        {"origin/x", QT_TR_NOOP("X Axis")},    {"origin/y", QT_TR_NOOP("Y Axis")},    {"origin/z", QT_TR_NOOP("Z Axis")},
        {"origin/center", QT_TR_NOOP("Center Point")}};
    const std::string body = document::BodyOfItem(itemId);
    const std::string id = body.empty() ? itemId : itemId.substr(document::PartDatumId(body, {}).size());
    QString name;
    if (const auto known = kOrigin.find(id); known != kOrigin.end()) {
        name = tr(known->second);
    } else if (body.empty()) {
        const auto feature = session_.GetFeature(id);
        name = QString::fromStdString(feature ? feature->name : id);
    } else {
        const auto features = session_.ListFeatures();
        const auto* placed = document::ComponentOfBody(features, body).component;
        name = QString::fromStdString(id);
        if (placed && placed->component) {
            for (const auto& each : placed->component->workFeatures) {
                name = each.id == id ? QString::fromStdString(each.name) : name;
            }
        }
    }
    return body.empty() ? name : tr("%1 of %2").arg(name, NameOfPart(body));
}

bool DesktopWorkspace::TakeDatum(const std::string& itemId) {
    if (assembleTool_->IsRunning()) {
        assembleTool_->Pick(DatumItem(itemId), pressedAt_.toPoint());
        return true;
    }
    auto* panel = ParameterDialog::Current();
    if (!panel || !panel->ActiveField() || !panel->ActiveField()->Takes(SelectionKind::Datum)) {
        return false;
    }
    panel->TakeSelection({DatumItem(itemId)});
    panel->RefreshPicks();
    ShowPrompt();
    return true;
}

void DesktopWorkspace::BuildAssembleTool() {
    assembleTool_ = new AssembleTool(
        {[this](const SelectionInfo& first, const SelectionInfo& second) {
             const auto a = document::FindHeldItem(session_, first.bodyId, first.subId, false);
             const auto b = document::FindHeldItem(session_, second.bodyId, second.subId, false);
             return a && b ? document::SuggestConstraint(a.value, b.value) : document::ConstraintKind::Mate;
         },
         [this](const document::FeatureNode& constraint) {
             auto named = constraint;
             named.name = NumberedName(constraint.name, session_.ListFeatures());
             const auto result = session_.AddFeature(named);
             if (!result.ok) {
                 return QString::fromStdString(result.error);
             }
             Report(result, {});
             assembled_ = session_.ContentId();
             QTimer::singleShot(0, this, &DesktopWorkspace::HintToGround); // After the message of the tool
             return QString();
         },
         [this]() {
             if (session_.ContentId() == assembled_) {
                 ExecuteRegistryCommand(QStringLiteral("edit.undo"));
             }
         },
         [this](const std::vector<SelectionInfo>& items) {
             if (viewport_) {
                 std::vector<SelectionInfo> drawn;
                 std::copy_if(items.begin(), items.end(), std::back_inserter(drawn), [](const auto& item) { return item.kind != SelectionKind::Datum; });
                 showingPicks_ = true;
                 viewport_->SetSelectedItems(drawn);
                 showingPicks_ = false;
             }
         },
         [this]() {
             if (!viewport_) {
                 return;
             }
             if (assembleTool_->IsRunning()) {
                 viewport_->SetWindowSelect(false);
                 viewport_->SetSelectionFilter(viewport::SelectionFilter::FacesAndEdges);
                 viewport_->SetAnnotationsPickable(false);
                 viewport_->SetDatumsPickable(true);
                 UpdateBodyDrags();
                 viewport_->setFocus();
             } else {
                 HideSnap();
                 ResetPicking();
             }
         }},
        viewportHost_);
    connect(assembleTool_, &AssembleTool::Message, this, &DesktopWorkspace::StatusMessage);
}

void DesktopWorkspace::OnAssemble() {
    if (!HasComponents() || !viewport_ || session_.ListBodies().size() < 2) {
        Refuse(tr("Place at least 2 parts first."));
        return;
    }
    FinishTools();
    LeaveExplodedView();
    assembleTool_->SetUnit(Unit());
    assembleTool_->Start();
}

} // namespace spark3d::ui::desktop
