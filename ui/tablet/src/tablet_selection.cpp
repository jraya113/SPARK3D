// What the user picks on the tablet, and what can be done with it.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "spark3d/ui/tablet/touch_sizes.hpp"
#include "tablet_bridge_parts.hpp"

#include <QGuiApplication>
#include <QStyleHints>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::tablet {

using namespace detail;

using document::FeatureType;
using viewport::SelectionKind;

namespace {

/// The distance on the screen between a point and the line from `a` to `b`.
double DistanceTo(const viewport::ScreenPoint& at, const viewport::ScreenPoint& a, const viewport::ScreenPoint& b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double squared = dx * dx + dy * dy;
    const double along = squared > 0.0 ? std::clamp(((at.x - a.x) * dx + (at.y - a.y) * dy) / squared, 0.0, 1.0) : 0.0;
    return std::hypot(at.x - a.x - along * dx, at.y - a.y - along * dy);
}

} // namespace

SelectionKind TabletBridge::Kind() const {
    return items_.empty() ? SelectionKind::None : items_.back().kind;
}

std::vector<std::string> TabletBridge::SelectedIds() const {
    std::vector<std::string> ids;
    for (const auto& item : items_) {
        ids.push_back(item.kind == SelectionKind::Body ? item.bodyId : item.subId);
    }
    return ids;
}

QString TabletBridge::SelectionKindString() const {
    if (!sketchId_.empty()) {
        return QStringLiteral("sketch");
    }
    if (!datumId_.empty()) {
        return QStringLiteral("datum");
    }
    switch (Kind()) {
    case SelectionKind::Face: return QStringLiteral("face");
    case SelectionKind::Edge: return QStringLiteral("edge");
    case SelectionKind::Body: return QStringLiteral("body");
    case SelectionKind::Area:
    case SelectionKind::Vertex:
    case SelectionKind::Sketch:
    case SelectionKind::Datum:
    case SelectionKind::None: break;
    }
    return QStringLiteral("none");
}

QString TabletBridge::SelectionLabel() const {
    if (!sketchId_.empty()) {
        const auto sketch = session_.GetFeature(sketchId_);
        return sketch ? QString::fromStdString(sketch->name) : QString();
    }
    if (const auto datum = session_.GetFeature(datumId_); datum && !datumId_.empty()) {
        return QString::fromStdString(datum->name);
    }
    const auto count = items_.size();
    switch (Kind()) {
    case SelectionKind::Face:
        return count == 1 ? tr("Face") : tr("%1 faces").arg(count);
    case SelectionKind::Edge:
        return count == 1 ? tr("Edge") : tr("%1 edges").arg(count);
    case SelectionKind::Body:
        if (viewOnly_ && count == 1) {
            for (const auto& body : session_.ListBodies()) {
                if (body.id == items_.front().bodyId) {
                    return QString::fromStdString(body.name.empty() ? body.id : body.name);
                }
            }
        }
        return count == 1 ? tr("Body") : tr("%1 bodies").arg(count);
    case SelectionKind::Area:
    case SelectionKind::Vertex:
    case SelectionKind::Sketch:
    case SelectionKind::Datum:
    case SelectionKind::None: break;
    }
    return {};
}

QString TabletBridge::SelectionBody() const {
    return items_.size() == 1 ? QString::fromStdString(items_.front().bodyId) : QString();
}

QString TabletBridge::SelectionSize() const {
    return items_.size() == 1 ? viewport::ShortSize(session_, items_.front()) : QString();
}

void TabletBridge::AdoptSelection() {
    items_ = viewport_->SelectedItems();
    sketchId_.clear();
    datumId_.clear();
    UpdateMeasurement();
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::UpdateSelection(const viewport::SelectionInfo&) {
    if (syncing_ || !shown_ || !viewport_ || viewport_->SelectedItems() == items_) {
        return;
    }
    if (!PanelOpen()) {
        CommitEdit();
    }
    AdoptSelection();
}

void TabletBridge::Picked(const viewport::SelectionInfo& item, double x, double y, bool twice) {
    // Looking up the item and showing it as selected takes a moment that is not the person's.
    const auto restart = qScopeGuard([this]() {
        if (lastTap_) {
            sinceTap_.restart();
        }
    });
    if (PanelOpen()) {
        if (!twice && viewport_) {
            viewport_->ClickItem(item);
        }
        return;
    }
    if (measuring_) {
        PickedForMeasuring(item, twice);
        return;
    }
    if (viewOnly_) {
        const bool again = !twice && items_ == std::vector{item};
        Select(item.kind == SelectionKind::None || again ? std::vector<viewport::SelectionInfo>{} : std::vector{item});
        return;
    }
    if (const auto sketch = twice ? std::string() : SketchAt(x, y, item); !sketch.empty()) {
        SelectSketch(sketch);
        return;
    }
    if (item.kind == SelectionKind::None) {
        ClearSelection();
        if (viewport_ && !twice) {
            viewport_->ClickColoredPart(x, y);
        }
        return;
    }
    // The first tap of two may have taken the body out again.
    if (!twice || std::find(items_.begin(), items_.end(), item) == items_.end()) {
        Select(viewport::Toggled(items_, item));
    }
}

void TabletBridge::DatumPicked(const std::string& id, const viewport::SelectionInfo& item, double x, double y) {
    if (PanelOpen() ? viewport_ && viewport_->DatumsPickable() : viewport_ && !measuring_ && !viewOnly_ && SketchAt(x, y, item).empty()) {
        const bool again = datumId_ == id;
        if (!PanelOpen()) {
            ClearSelection();
            if (again) {
                return;
            }
            datumId_ = id;
        }
        const bool before = std::exchange(syncing_, true);
        viewport_->PickDatum(id); // Tells the desktop, which offers it to an open panel
        syncing_ = before;
        emit SelectionUpdated();
        return;
    }
    Picked(item, x, y, false);
}

void TabletBridge::PickedForMeasuring(const viewport::SelectionInfo& item, bool twice) {
    if (item.kind == SelectionKind::None) {
        Select({});
        return;
    }
    auto items = items_;
    if (twice && !items.empty() && items.back().bodyId == item.bodyId) {
        items.pop_back(); // The face or edge that the first tap of the two picked
    }
    if (std::erase(items, item) == 0) {
        if (items.size() == 2) {
            items.erase(items.begin());
        }
        items.push_back(item);
    }
    Select(std::move(items));
}

std::string TabletBridge::SketchAt(double x, double y, const viewport::SelectionInfo& behind) const {
    if (behind.kind == SelectionKind::Edge || behind.kind == SelectionKind::Body) {
        return {};
    }
    const auto face = behind.kind == SelectionKind::Face ? session_.GetFacePlane(behind.bodyId, behind.subId)
                                                         : kernel::Result<kernel::Plane3>{};
    if (behind.kind == SelectionKind::Face && !face) {
        return {};
    }
    std::string nearest;
    double best = PickRadius();
    for (const auto& sketch : viewport::CaptureSketches(session_)) {
        const auto feature = session_.GetFeature(sketch.id);
        if (!feature || !feature->sketch) {
            continue;
        }
        if (face) {
            // In front of a body only a sketch that lies on the face shows for certain.
            const auto& [origin, normal, xDir] = feature->plane;
            const double off = Dot(Plus(origin, face.value.origin, -1.0), face.value.normal);
            if (std::abs(off) > 1.0e-4 || std::abs(Dot(normal, face.value.normal)) < 0.9999) {
                continue;
            }
        }
        const bool closed = document::IsClosedProfile(*feature->sketch);
        bool inside = false;
        double distance = 2.0 * PickRadius();
        for (const auto& line : sketch.lines) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                const auto a = OnScreen(line[i - 1]);
                const auto b = OnScreen(line[i]);
                if (!a || !b) {
                    continue;
                }
                distance = std::min(distance, DistanceTo({x, y}, *a, *b));
                if ((a->y > y) != (b->y > y) && x < a->x + (y - a->y) / (b->y - a->y) * (b->x - a->x)) {
                    inside = !inside;
                }
            }
        }
        if (inside && closed) {
            distance = std::min(distance, 0.5 * PickRadius());
        }
        if (distance < best) {
            best = distance;
            nearest = sketch.id;
        }
    }
    return nearest;
}

void TabletBridge::ClearSelection() {
    pendingValue_.reset();
    Select({});
}

void TabletBridge::SelectSketch(const std::string& id) {
    CommitEdit();
    ClearSelection();
    sketchId_ = id;
    StartDefaultEdit();
    emit SelectionUpdated();
}

void TabletBridge::selectItem(const QString& id) {
    const std::string wanted = id.toStdString();
    CommitEdit();
    if (session_.GetBodyShape(wanted)) {
        const viewport::SelectionInfo body{SelectionKind::Body, wanted, {}, -1, wanted};
        if (PanelOpen() || viewOnly_) {
            Picked(body, 0.0, 0.0, false);
        } else {
            // The list picks bodies one after the other, like taps on the model.
            Select(Kind() == SelectionKind::Body && !measuring_ ? viewport::Toggled(items_, body)
                                                                : std::vector{body});
        }
    } else if (session_.GetFeature(wanted)) {
        SelectSketch(wanted);
    }
}

void TabletBridge::pointWith(bool fine) {
    if (finePointer_ == fine) {
        return;
    }
    finePointer_ = fine;
    if (host_) {
        host_->PointWith(fine ? shell::Pointer::Fine : shell::Pointer::Finger);
    }
    if (viewport_ && shown_) {
        viewport_->SetPickRadius(PickRadius());
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SetPickRadius(PickRadius());
    }
#endif
}

void TabletBridge::tap(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::Tap, x, y);
        return;
    }
    lastTap_ = QPointF(x, y);
    sinceTap_.start();
    PickAt(x, y, false);
}

bool TabletBridge::secondTap(double x, double y) {
    const auto first = std::exchange(lastTap_, std::nullopt);
    if (!first || sinceTap_.elapsed() > QGuiApplication::styleHints()->mouseDoubleClickInterval() ||
        std::hypot(x - first->x(), y - first->y()) > kDoubleTapReach) {
        return false;
    }
    doubleTap(first->x(), first->y());
    return true;
}

void TabletBridge::doubleTap(double x, double y) {
    if (PageOpen()) {
        host_->TouchPage(shell::PageTouch::DoubleTap, x, y);
        return;
    }
    PickAt(x, y, true);
}

void TabletBridge::tapWhenLifted(double x, double y, bool twice, bool fine) {
    QTimer::singleShot(0, this, [this, x, y, twice, fine]() {
        pointWith(fine);
        if (twice) {
            doubleTap(x, y);
        } else {
            tap(x, y);
        }
    });
}

void TabletBridge::PickAt(double x, double y, bool twice) {
    using viewport::SelectionFilter;
    SelectionFilter filter = SelectionFilter::FacesAndEdges;
    if (PanelOpen()) {
        // Of two quick taps at one place, the second one ends a line, as with the mouse.
        if (viewport_ && viewport_->ClickPlace(x, y)) {
            QGuiApplication::inputMethod()->hide(); // The first field of the panel has the keyboard.
            return;
        }
        filter = viewport_ ? viewport_->CurrentSelectionFilter() : filter;
    } else {
        ShowPendingValue();
        if (edit_.HasResult()) {
            // A tap keeps the result and starts anew.
            finishEdit();
        }
        // Once a body is selected, taps pick more bodies.
        if (twice || (!measuring_ && (viewOnly_ || Kind() == SelectionKind::Body))) {
            filter = SelectionFilter::Bodies;
        }
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->PickAt(x, y, filter, twice); // Answers through Picked
        return;
    }
#endif
    if (viewport_) {
        const auto item = viewport_->ItemAt(x, y, filter);
        if (const std::string datum = twice ? std::string() : viewport_->DatumAt(x, y, item); !datum.empty()) {
            DatumPicked(datum, item, x, y);
            return;
        }
        Picked(item, x, y, twice);
    }
}

void TabletBridge::DeleteFace() {
    if (Kind() == SelectionKind::Face) {
        Changed(session_.DeleteFacesAndHeal(items_.back().bodyId, SelectedIds()),
                items_.size() == 1 ? tr("Deleted the face.") : tr("Deleted the faces."));
    }
}

void TabletBridge::Combine(kernel::BooleanOp op, const QString& success) {
    if (Kind() != SelectionKind::Body || items_.size() < 2) {
        ShowToast(tr("Select two or more bodies first."));
        return;
    }
    const auto bodies = SelectedIds();
    document::FeatureNode f;
    f.type = FeatureType::CombineBodies;
    f.name = "Combine";
    f.booleanOp = op;
    f.targetBodyId = bodies.front();
    f.toolBodyIds.assign(bodies.begin() + 1, bodies.end());
    const auto result = session_.AddFeature(f);
    Changed(result, success);
    if (result.ok) {
        Select({{SelectionKind::Body, f.targetBodyId, {}, -1, f.targetBodyId}});
    }
}

} // namespace spark3d::ui::tablet
