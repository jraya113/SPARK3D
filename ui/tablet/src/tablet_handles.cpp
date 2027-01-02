// The arrows and turning knobs of an edit.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "context_actions.hpp"
#include "tablet_bridge_parts.hpp"

#include <QTimer>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <vector>

namespace spark3d::ui::tablet {

using namespace detail;

using viewport::SelectionKind;

namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kTurnRadius = 140.0; // Of the turning knobs around the center, in view pixels

kernel::Vec3 Cross(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// From the center to the turning knob of an axis. The three knobs lie apart from each other and
/// from the arrows in the home view.
kernel::Vec3 KnobDirection(const kernel::Vec3& axis, double degrees) {
    constexpr double kHalf = std::numbers::sqrt2 / 2.0;
    kernel::Vec3 start{kHalf, -kHalf, 0.0};
    if (std::abs(axis.x) > 0.999) {
        start = {0.0, -kHalf, kHalf};
    } else if (std::abs(axis.y) > 0.999) {
        start = {kHalf, 0.0, kHalf};
    } else if (std::abs(axis.z) < 0.999) {
        const double level = std::hypot(axis.x, axis.y);
        start = {axis.y / level, -axis.x / level, 0.0};
    }
    const double angle = degrees / kDegrees;
    return Plus(Plus({}, start, std::cos(angle)), Cross(axis, start), std::sin(angle));
}

/// The nearest round step that a finger can still hit at this zoom.
double RoundToStep(double value, double mmPerPixel) {
    constexpr double kPixelsPerStep = 1.5;
    double step = 0.01;
    for (const double wider : {0.05, 0.1, 0.5, 1.0, 5.0, 10.0, 50.0, 100.0}) {
        if (step >= mmPerPixel * kPixelsPerStep) {
            break;
        }
        step = wider;
    }
    return std::round(value / step) * step;
}

QString UnitText(EditHandle::Unit unit, double value, document::LengthUnit length) {
    switch (unit) {
    case EditHandle::Unit::Length:
        return viewport::LengthText(value, length);
    case EditHandle::Unit::Angle:
        return TabletBridge::tr("%1°").arg(viewport::NumberText(value, 2));
    case EditHandle::Unit::Factor:
        return TabletBridge::tr("%1 ×").arg(viewport::NumberText(value));
    }
    return {};
}

} // namespace

// --- Values ---

void TabletBridge::StartDefaultEdit() {
    EditKind kind = EditKind::None;
    if (viewOnly_ || measuring_ || PanelOpen() || Exploded()) {
        kind = EditKind::None;
    } else if (!sketchId_.empty()) {
        kind = EditKind::ExtrudeSketch;
    } else if (Kind() == SelectionKind::Edge) {
        kind = EditKind::Fillet;
    } else if (Kind() == SelectionKind::Body) {
        kind = EditKind::MoveBody;
    } else if (Kind() == SelectionKind::Face && CanOffset(session_, items_)) {
        kind = EditKind::OffsetFace;
    }
    StartEdit(kind);
}

void TabletBridge::StartEdit(EditKind kind) {
    activeHandle_ = 0;
    if (kind != EditKind::None && Exploded()) {
        kind = EditKind::None;
        ShowToast(tr("Choose Exploded View again to put the parts together first."));
    }
    if (kind == EditKind::None) {
        edit_.Finish();
    } else {
        EditTarget target;
        target.sketchId = sketchId_;
        if (Kind() == SelectionKind::Body) {
            target.bodyIds = SelectedIds();
        } else if (!items_.empty()) {
            target.bodyId = items_.back().bodyId;
            target.subIds = SelectedIds();
        }
        if (const auto error = edit_.Start(kind, target); !error.empty()) {
            ShowToast(QString::fromStdString(error));
        }
    }
    emit EditUpdated();
    emit HandleUpdated();
}

QString TabletBridge::EditText() const {
    return edit_.Active() ? UnitText(HandleAt(activeHandle_).unit, EditValue(), document::UnitOf(session_)) : QString();
}

int TabletBridge::HandleCount() const {
    return static_cast<int>(edit_.Handles().size()) + (section_ ? 1 : 0);
}

EditHandle TabletBridge::HandleAt(int handle) const {
    const auto index = static_cast<std::size_t>(handle);
    if (index < edit_.Handles().size()) {
        return edit_.Handles()[index];
    }
    if (section_ && index == edit_.Handles().size()) {
        // Beside the middle of the model, but on the plane
        const auto axis = section_->Axis();
        EditHandle out{{}, axis};
        kernel::Vec3 middle{};
        for (const auto base : {viewport::SectionCut::Base::Side, viewport::SectionCut::Base::Front,
                                viewport::SectionCut::Base::Top}) {
            const auto cut = viewport::MiddleCut(session_, base, BuildingBox(viewport_));
            middle = Plus(middle, cut.Axis(), cut.offset);
        }
        const kernel::Vec3 from = section_->base == viewport::SectionCut::Base::Face ? section_->face.origin : kernel::Vec3{};
        out.base = Plus(middle, axis, Dot(Plus(from, middle, -1.0), axis));
        return out;
    }
    return {};
}

double TabletBridge::HandleValue(int handle) const {
    const auto index = static_cast<std::size_t>(handle);
    return section_ && index == edit_.Handles().size() ? section_->offset : edit_.Value(index);
}

kernel::Vec3 TabletBridge::HandleBase(int handle) const {
    const auto own = HandleAt(handle);
    kernel::Vec3 at = own.base;
    if (static_cast<std::size_t>(handle) >= edit_.Handles().size()) {
        return Plus(at, own.direction, HandleValue(handle));
    }
    // All handles of an edit go where the arrows have moved to.
    for (std::size_t i = 0; i < edit_.Handles().size(); ++i) {
        const auto& other = edit_.Handles()[i];
        if (other.unit != EditHandle::Unit::Angle) {
            at = Plus(at, other.direction, other.perUnit * edit_.Value(i));
        }
    }
    return at;
}

std::optional<viewport::ScreenPoint> TabletBridge::OnScreen(const kernel::Vec3& point) const {
    return viewport::ProjectToScreen(camera_, viewSize_.width(), viewSize_.height(), point);
}

viewport::ScreenPoint TabletBridge::ScreenPerMm(const kernel::Vec3& base, const kernel::Vec3& direction) const {
    const double mmPerPixel = viewport::ModelPerPixel(camera_, viewSize_.height(), base);
    const double reach = 10.0 * mmPerPixel;
    const auto from = OnScreen(base);
    const auto to = OnScreen(Plus(base, direction, reach));
    if (mmPerPixel <= 0.0 || !from || !to) {
        return {};
    }
    const viewport::ScreenPoint perMm{(to->x - from->x) / reach, (to->y - from->y) / reach};
    constexpr double kShortest = 0.15;
    return std::hypot(perMm.x, perMm.y) * mmPerPixel > kShortest ? perMm : viewport::ScreenPoint{};
}

QVariantMap TabletBridge::ShowHandle(int handle) const {
    const auto index = static_cast<std::size_t>(handle);
    const bool isSection = index >= edit_.Handles().size();
    const auto own = HandleAt(handle);
    const double value = HandleValue(handle);
    const bool turns = own.unit == EditHandle::Unit::Angle;
    static const char* const kNames[] = {
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move along X"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move along Y"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move along Z"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn around X"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn around Y"),
        QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Turn around Z")};
    const bool many = !isSection && edit_.Handles().size() > 1;
    const bool moves = edit_.Kind() == EditKind::MoveBody;
    QVariantMap out{{QStringLiteral("visible"), false},
                    {QStringLiteral("kind"), isSection ? QStringLiteral("section")
                                             : turns   ? QStringLiteral("turn")
                                                       : QStringLiteral("arrow")},
                    {QStringLiteral("x"), 0.0},
                    {QStringLiteral("y"), 0.0},
                    {QStringLiteral("angle"), 0.0},
                    {QStringLiteral("name"), isSection                                    ? tr("Section position")
                                             : many && moves && index < std::size(kNames) ? tr(kNames[index])
                                                                                          : tr("Exact value")},
                    {QStringLiteral("value"), own.unit == EditHandle::Unit::Length ? value / document::MillimetersIn(document::UnitOf(session_)) : value},
                    {QStringLiteral("unit"), turns                                  ? tr("deg")
                                             : own.unit == EditHandle::Unit::Factor ? tr("times")
                                                                                    : QString::fromLatin1(document::SymbolOf(document::UnitOf(session_)))},
                    {QStringLiteral("text"), UnitText(own.unit, value, document::UnitOf(session_))},
                    // Six labels at once would hide the model.
                    {QStringLiteral("labeled"), !many || (handle == activeHandle_ && edit_.HasResult())}};
    if (viewSize_.isEmpty() || PageOpen()) {
        return out;
    }
    auto at = HandleBase(handle);
    viewport::ScreenPoint along{};
    if (turns) {
        const auto knob = KnobDirection(own.direction, value);
        const double radius = kTurnRadius * viewport::ModelPerPixel(camera_, viewSize_.height(), at);
        const auto center = OnScreen(at);
        at = Plus(at, knob, radius);
        const auto place = OnScreen(at);
        if (!center || !place || std::hypot(place->x - center->x, place->y - center->y) < 0.35 * kTurnRadius) {
            return out; // It would cover the arrows.
        }
        along = ScreenPerMm(at, Cross(own.direction, knob));
        if (along.x == 0.0 && along.y == 0.0) {
            along = {-(place->y - center->y), place->x - center->x};
        }
    } else {
        along = ScreenPerMm(at, own.direction);
        if (along.x == 0.0 && along.y == 0.0) {
            if (many) {
                return out; // The other arrows and a turn of the view are better than a guess.
            }
            along = {0.0, -1.0};
        }
    }
    if (const auto place = OnScreen(at)) {
        out[QStringLiteral("visible")] = true;
        out[QStringLiteral("x")] = place->x;
        out[QStringLiteral("y")] = place->y;
        out[QStringLiteral("angle")] = std::atan2(along.y, along.x) * kDegrees;
    }
    return out;
}

QVariantList TabletBridge::Handles() const {
    QVariantList out;
    for (int i = 0; i < HandleCount(); ++i) {
        out << ShowHandle(i);
    }
    return out;
}

void TabletBridge::handlePress(int handle, double x, double y) {
    if (handle < 0 || handle >= HandleCount()) {
        pressHandle_ = -1;
        return;
    }
    ShowPendingValue(); // It belongs to the handle that was dragged before.
    pressHandle_ = handle;
    pressAt_ = {x, y};
    pressValue_ = HandleValue(handle);
    pressTurn_ = 0.0;
    const auto own = HandleAt(handle);
    const auto base = HandleBase(handle);
    if (own.unit != EditHandle::Unit::Angle) {
        pressScale_ = ScreenPerMm(base, own.direction);
        if (pressScale_.x == 0.0 && pressScale_.y == 0.0) {
            // Along the line of sight, dragging up counts.
            const double mmPerPixel = viewport::ModelPerPixel(camera_, viewSize_.height(), base);
            pressScale_ = {0.0, mmPerPixel > 0.0 ? -1.0 / mmPerPixel : 0.0};
        }
        return;
    }
    const auto center = OnScreen(base);
    const auto forward = viewport::AxesOf(camera_).forward;
    const double facing = Dot(forward, own.direction);
    constexpr double kEdgeOn = 0.3;
    if (center && std::abs(facing) > kEdgeOn) {
        pressCenter_ = *center;
        pressTurn_ = facing < 0.0 ? -1.0 : 1.0; // The angle on the screen grows clockwise.
        pressAngle_ = std::atan2(y - center->y, x - center->x) * kDegrees;
        return;
    }
    // Seen from the side, the finger drags the front of the turning body.
    auto along = ScreenPerMm(base, Cross(forward, own.direction));
    const double length = std::hypot(along.x, along.y);
    const double pixelsPerDegree = kTurnRadius / kDegrees;
    pressScale_ = length > 0.0 ? viewport::ScreenPoint{along.x / length * pixelsPerDegree, along.y / length * pixelsPerDegree}
                               : viewport::ScreenPoint{};
}

void TabletBridge::handleMove(double x, double y) {
    lastTap_.reset();
    if (pressHandle_ < 0 || pressHandle_ >= HandleCount()) {
        return;
    }
    const auto own = HandleAt(pressHandle_);
    double value = 0.0;
    if (pressTurn_ != 0.0) {
        const double angle = std::atan2(y - pressCenter_.y, x - pressCenter_.x) * kDegrees;
        pressValue_ += pressTurn_ * std::remainder(angle - pressAngle_, 360.0);
        pressAngle_ = angle;
        value = std::round(pressValue_);
    } else {
        const double lengthSquared = pressScale_.x * pressScale_.x + pressScale_.y * pressScale_.y;
        if (lengthSquared <= 0.0) {
            return;
        }
        const double moved = ((x - pressAt_.x) * pressScale_.x + (y - pressAt_.y) * pressScale_.y) / lengthSquared;
        value = own.unit == EditHandle::Unit::Angle
                    ? std::round(pressValue_ + moved)
                    : RoundToStep(pressValue_ + moved / own.perUnit, 1.0 / (std::sqrt(lengthSquared) * own.perUnit));
    }
    if (section_ && static_cast<std::size_t>(pressHandle_) == edit_.Handles().size()) {
        setHandleValue(pressHandle_, value);
        return;
    }
    activeHandle_ = pressHandle_;
    pendingValue_ = value;
    if (!previewTimer_->isActive()) {
        previewTimer_->start(0);
    }
}

void TabletBridge::setHandleValue(int handle, double value) {
    if (section_ && static_cast<std::size_t>(handle) == edit_.Handles().size()) {
        section_->offset = value;
        ApplySection();
        return;
    }
    if (handle >= 0 && handle < HandleCount()) {
        ShowPendingValue();
        activeHandle_ = handle;
    }
    setEditValue(value);
}

void TabletBridge::typeHandleValue(int handle, double value) {
    const bool isLength = HandleAt(handle).unit == EditHandle::Unit::Length;
    setHandleValue(handle, isLength ? value * document::MillimetersIn(document::UnitOf(session_)) : value);
}

void TabletBridge::setEditValue(double value) {
    if (!edit_.Active()) {
        ShowToast(tr("Tap a face or edge first."));
        return;
    }
    if (value < 0.0 && !edit_.AllowsNegative()) {
        ShowToast(tr("This value cannot be negative."));
        return;
    }
    pendingValue_ = value;
    ShowPendingValue();
}

bool TabletBridge::ShowPendingValue() {
    if (!pendingValue_ || !edit_.Active()) {
        pendingValue_.reset();
        return true;
    }
    const double value = *pendingValue_;
    const double before = EditValue();
    pendingValue_.reset();
    const auto error = edit_.SetValue(value, static_cast<std::size_t>(activeHandle_));
    if (EditValue() != before) {
        SyncViews();
    }
    emit EditUpdated();
    emit HandleUpdated();
    emit DocumentUpdated();
    if (const QString reason = QString::fromStdString(error); !reason.isEmpty()) {
        ShowToast(reason);
        return false;
    }
    return true;
}

void TabletBridge::SyncViews() {
    syncing_ = true;
    if (viewport_) {
        viewport_->SyncDocument(session_);
    }
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SyncDocument(session_);
    }
#endif
    syncing_ = false;
}

void TabletBridge::CommitEdit() {
    ShowPendingValue();
    if (!edit_.Finish()) {
        emit EditUpdated();
        emit HandleUpdated();
        return;
    }
    // The edge or sketch may be used up now, and the viewport knows.
    items_ = viewport_ ? viewport_->SelectedItems() : std::vector<viewport::SelectionInfo>{};
    sketchId_.clear();
    emit EditUpdated();
    emit HandleUpdated();
    emit SelectionUpdated();
    emit DocumentMutated();
    UpdateDocument();
}

void TabletBridge::finishEdit() {
    CommitEdit();
    ClearSelection();
}

void TabletBridge::cancelEdit() {
    pendingValue_.reset();
    const bool shown = edit_.HasResult();
    edit_.Cancel();
    if (shown) {
        SyncViews();
    }
    ClearSelection();
    emit DocumentUpdated();
}

} // namespace spark3d::ui::tablet
