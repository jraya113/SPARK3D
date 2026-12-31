#include "building_clicks.hpp"

#include "building_forms.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QKeyEvent>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace spark3d::ui::desktop {

using bim::Vec3;
using viewport::ViewportWidget;

namespace {

constexpr double kMm = 1000.0; // In a meter
constexpr double kReach = 10.0; // Pixels
constexpr double kSamePlace = 0.001;

double Away(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

kernel::Vec3 InMm(const Vec3& p) {
    return {p.x * kMm, p.y * kMm, p.z * kMm};
}

std::optional<Vec3> Meets(const ViewportWidget& view, const QPointF& at, const kernel::Plane3& plane) {
    const auto found = viewport::PointOnPlane(view.CaptureCameraState(), view.width(), view.height(), {at.x(), at.y()}, plane);
    return found ? std::optional(Vec3{found->x / kMm, found->y / kMm, found->z / kMm}) : std::nullopt;
}

} // namespace

PlanPointer PointerAt(const ViewportWidget& view, const Vec3& place, document::LengthUnit unit) {
    const double pixel = viewport::ModelPerPixel(view.CaptureCameraState(), view.height(), InMm(place));
    const std::vector<double> steps = unit == document::LengthUnit::Inch ? std::vector{12.7, 25.4, 76.2, 152.4, 304.8, 1524.0} : std::vector{10.0, 50.0, 100.0, 500.0, 1000.0, 5000.0};
    const auto step = std::find_if(steps.begin(), steps.end(), [&](double each) { return each >= 3.0 * pixel; });
    return {kReach * pixel / kMm, (step == steps.end() ? steps.back() : *step) / kMm};
}

std::optional<Vec3> OnPlan(const ViewportWidget& view, const QPointF& at, double height) {
    return Meets(view, at, {{0.0, 0.0, height * kMm}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}});
}

BuildingClicks::BuildingClicks(ViewportWidget* view, Kind kind, document::LengthUnit unit) : view_(view), kind_(kind), unit_(unit) {
    if (view_) {
        connect(view_, &ViewportWidget::PlaceClicked, this, [this](double x, double y) {
            if (isOn_) {
                Click({x, y});
            }
        });
    }
}

BuildingClicks::~BuildingClicks() {
    SetOn(false);
}

void BuildingClicks::SetOn(bool on) {
    if (!view_ || on == isOn_) {
        return;
    }
    isOn_ = on;
    view_->SetPlaceClicks(on);
    if (on) {
        view_->installEventFilter(this);
        view_->setMouseTracking(true);
        Show(std::nullopt);
    } else {
        view_->removeEventFilter(this);
        view_->SetGuides({});
    }
}

void BuildingClicks::SetKind(Kind kind) {
    if (kind != kind_) {
        kind_ = kind;
        lines_.clear();
        walls_.clear();
        isOpen_ = false;
        if (isOn_) {
            Show(std::nullopt);
        }
        emit Changed();
    }
}

void BuildingClicks::SetBuilding(const bim::IfcDocument& building, const std::string& level) {
    building_ = building;
    level_ = level;
    snap_.emplace(building_, level_);
    for (auto& line : lines_) {
        for (auto& point : line) {
            point.z = snap_->Height();
        }
    }
    if (isOn_) {
        Show(std::nullopt);
    }
}

std::vector<std::vector<Vec3>> BuildingClicks::Lines() const {
    std::vector<std::vector<Vec3>> out;
    for (const auto& line : lines_) {
        if (line.size() < 2 || (kind_ == Kind::Pairs && line.size() != 2)) {
            continue;
        }
        if (kind_ == Kind::Outlines && line.size() == 2) {
            const auto& [a, b] = std::pair(line[0], line[1]);
            out.push_back({a, {b.x, a.y, a.z}, b, {a.x, b.y, a.z}});
        } else {
            out.push_back(line);
        }
    }
    return out;
}

std::vector<Vec3> BuildingClicks::Points() const {
    std::vector<Vec3> out;
    for (const auto& line : lines_) {
        out.insert(out.end(), line.begin(), line.end());
    }
    return out;
}

std::optional<bim::SnapPoint> BuildingClicks::PlaceAt(const QPointF& at) const {
    const auto pointed = snap_ ? OnPlan(*view_, at, snap_->Height()) : std::nullopt;
    if (!pointed) {
        return std::nullopt;
    }
    const auto [reach, step] = PointerAt(*view_, *pointed, unit_);
    const std::optional<Vec3> from = isOpen_ ? std::optional(lines_.back().back()) : std::nullopt;
    if (isOpen_) { // The points of this line are not in the building yet.
        for (const auto& own : {lines_.back().front(), lines_.back().back()}) {
            if (Away(own, *pointed) <= reach) {
                return bim::SnapPoint{own, bim::SnapKind::End, {}};
            }
        }
    }
    auto found = snap_->Find(*pointed, reach, step, from);
    if (const double length = from && length_ ? length_() : 0.0; length > 0.0) {
        found.at = bim::AtLength(*from, found.at, length);
        found.helpers.clear();
    }
    return found;
}

std::optional<bim::IfcElement> BuildingClicks::WallUnder(const QPointF& at) const {
    auto part = building_.FindElement(view_->ColoredPartAt(at));
    if (part && !part->hostGlobalId.empty()) {
        part = building_.FindElement(part->hostGlobalId);
    }
    return part && BuildingForms::TakesOpenings(*part) ? part : std::nullopt;
}

std::optional<BuildingClicks::WallPlace> BuildingClicks::WallAt(const QPointF& at) const {
    const auto wall = WallUnder(at);
    if (!wall) {
        return std::nullopt;
    }
    const auto form = *bim::FormOf(*wall);
    const Vec3 a = form.line[0];
    const Vec3 b = form.line[1];
    const double length = Away(a, b);
    const Vec3 way{(b.x - a.x) / length, (b.y - a.y) / length, 0.0};
    auto hit = Meets(*view_, at, {InMm(a), {-way.y, way.x, 0.0}, {way.x, way.y, 0.0}});
    if (!hit) {
        hit = OnPlan(*view_, at, a.z + form.height); // Seen from above
    }
    if (!hit) {
        return std::nullopt;
    }
    const auto [reach, step] = PointerAt(*view_, *hit, unit_);
    const double along = (hit->x - a.x) * way.x + (hit->y - a.y) * way.y;
    const bool isMiddle = std::abs(along - length / 2.0) <= reach;
    return WallPlace{wall->globalId, isMiddle ? length / 2.0 : std::clamp(std::round(along / step) * step, 0.0, length)};
}

void BuildingClicks::Click(const QPointF& at) {
    if (kind_ == Kind::Walls) {
        if (auto place = WallAt(at)) {
            walls_.push_back(std::move(*place));
            emit Changed();
        } else {
            emit Told(BuildingForms::Tr("Click a straight wall."));
        }
        return;
    }
    if (const auto place = PlaceAt(at)) {
        AddPoint(place->at);
        Show(std::nullopt);
        emit Changed();
    } else {
        emit Told(BuildingForms::Tr("Turn the view so that you see the level from above, then click."));
    }
}

void BuildingClicks::AddPoint(const Vec3& at) {
    if (!Draws()) {
        lines_.push_back({at});
        return;
    }
    if (!isOpen_) {
        lines_.push_back({at});
        isOpen_ = true;
        return;
    }
    auto& line = lines_.back();
    if (Away(line.back(), at) < kSamePlace) {
        EndLine();
    } else if (kind_ != Kind::Pairs && line.size() > 2 && Away(line.front(), at) < kSamePlace) {
        if (kind_ == Kind::Chains) {
            line.push_back(line.front());
        }
        EndLine();
    } else {
        line.push_back(at);
        if (kind_ == Kind::Pairs) {
            EndLine();
        }
    }
}

void BuildingClicks::EndLine() {
    isOpen_ = false;
    if (!lines_.empty() && lines_.back().size() < 2) {
        lines_.pop_back();
    }
}

void BuildingClicks::TakeBack() {
    if (!walls_.empty()) {
        walls_.pop_back();
        return;
    }
    if (lines_.empty()) {
        return;
    }
    lines_.back().pop_back();
    isOpen_ = Draws() && !lines_.back().empty();
    if (lines_.back().empty()) {
        lines_.pop_back();
    }
}

bool BuildingClicks::OnKey(const QKeyEvent& key, bool acts) {
    const bool takesBack = key.key() == Qt::Key_Backspace && !IsEmpty();
    const bool ends = key.key() == Qt::Key_Escape && isOpen_;
    if (!takesBack && !ends) {
        return false; // Esc and Enter belong to the panel.
    }
    if (acts) {
        takesBack ? TakeBack() : EndLine();
        Show(std::nullopt);
        emit Changed();
    }
    return true;
}

bool BuildingClicks::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::MouseMove:
        if (const auto* mouse = static_cast<const QMouseEvent*>(event); mouse->buttons() == Qt::NoButton && kind_ != Kind::Walls) {
            Show(PlaceAt(mouse->position()));
        }
        break;
    case QEvent::ShortcutOverride:
        if (OnKey(*static_cast<const QKeyEvent*>(event), false)) {
            event->accept();
            return true;
        }
        break;
    case QEvent::KeyPress:
        if (OnKey(*static_cast<const QKeyEvent*>(event), true)) {
            return true;
        }
        break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

void BuildingClicks::Show(const std::optional<bim::SnapPoint>& pointed) {
    viewport::Guides guides;
    for (const auto& line : lines_) {
        std::vector<kernel::Vec3> drawn;
        std::transform(line.begin(), line.end(), std::back_inserter(drawn), InMm);
        guides.points.insert(guides.points.end(), drawn.begin(), drawn.end());
        const bool isLast = &line == &lines_.back();
        if (isLast && isOpen_ && pointed) {
            drawn.push_back(InMm(pointed->at));
        } else if (kind_ == Kind::Outlines && !(isLast && isOpen_) && drawn.size() > 2) {
            drawn.push_back(drawn.front());
        }
        if (Draws() && drawn.size() > 1) {
            guides.chosenLines.push_back(std::move(drawn));
        }
    }
    if (pointed) {
        guides.chosenPoints.push_back(InMm(pointed->at));
        for (const auto& helper : pointed->helpers) {
            guides.helperLines.push_back({InMm(helper.from), InMm(helper.to)});
        }
    }
    view_->SetGuides(guides);
    emit Told(Hint(pointed));
}

QString BuildingClicks::Hint(const std::optional<bim::SnapPoint>& pointed) const {
    if (isOpen_ && pointed) {
        const Vec3& from = lines_.back().back();
        const double angle = std::atan2(pointed->at.y - from.y, pointed->at.x - from.x) * 180.0 / std::numbers::pi;
        return BuildingForms::Tr("Length %1, angle %2°").arg(viewport::LengthText(Away(from, pointed->at) * kMm, unit_, 0)).arg(angle < -0.05 ? angle + 360.0 : std::abs(angle), 0, 'f', 1);
    }
    if (byTouch_) {
        switch (kind_) {
        case Kind::Chains: return BuildingForms::Tr("Tap from corner to corner. Two quick taps, or a tap on the last corner, end the line.");
        case Kind::Pairs: return BuildingForms::Tr("Tap the start and the end.");
        case Kind::Points: return BuildingForms::Tr("Tap each place.");
        case Kind::Outlines: return BuildingForms::Tr("Tap the corners, and then the first one again. Two opposite corners make a rectangle. An outline inside another one is a hole.");
        case Kind::Walls: return BuildingForms::Tr("Tap each place in a wall.");
        }
    }
    switch (kind_) {
    case Kind::Chains: return BuildingForms::Tr("Click from corner to corner. Esc or a click on the last corner ends the line, and Backspace takes back a corner.");
    case Kind::Pairs: return BuildingForms::Tr("Click the start and the end. Backspace takes back a click.");
    case Kind::Points: return BuildingForms::Tr("Click each place. Backspace takes back a click.");
    case Kind::Outlines: return BuildingForms::Tr("Click the corners, and then the first one again. Two opposite corners make a rectangle. An outline inside another one is a hole.");
    case Kind::Walls: return BuildingForms::Tr("Click each place in a wall. Backspace takes back a click.");
    }
    return {};
}

} // namespace spark3d::ui::desktop
