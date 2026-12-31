#include "building_view.hpp"

#include "building_clicks.hpp"
#include "building_forms.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QKeyEvent>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using bim::Vec3;
using viewport::ViewportWidget;

namespace {

constexpr double kMm = 1000.0; // In a meter
constexpr double kGrab = 10.0; // Pixels around an end
constexpr double kCut = 1.2;   // Height of the cut of a plan, as usual in drawings

kernel::Vec3 InMm(const Vec3& p) {
    return {p.x * kMm, p.y * kMm, p.z * kMm};
}

Vec3 Plus(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

double Away(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// The line of a part between its ends, or the edge of its bounds seen from above
std::vector<Vec3> LineOf(const bim::IfcElement& part) {
    if (const auto form = bim::FormOf(part); form && form->line.size() == 2) {
        return form->line;
    }
    const auto& b = part.bounds;
    return {b.min, {b.max.x, b.min.y, b.min.z}, {b.max.x, b.max.y, b.min.z}, {b.min.x, b.max.y, b.min.z}, b.min};
}

} // namespace

void BuildingDrag::SetView(ViewportWidget* view) {
    if (view_) {
        view_->removeEventFilter(this);
    }
    view_ = view;
    grip_.reset();
    snap_.reset();
    if (view_) {
        view_->installEventFilter(this);
    }
}

std::vector<Vec3> BuildingDrag::EndsOf(const bim::IfcDocument& building) const {
    const auto selected = host_.selected();
    const auto part = selected.size() == 1 ? building.FindElement(selected.front()) : std::nullopt;
    if (!part || (part->type != bim::IfcElementType::Wall && part->type != bim::IfcElementType::Beam && part->type != bim::IfcElementType::Duct &&
                  part->type != bim::IfcElementType::Pipe)) {
        return {};
    }
    const auto form = bim::FormOf(*part);
    return form && form->line.size() == 2 ? form->line : std::vector<Vec3>{};
}

void BuildingDrag::ShowEnds() {
    const auto* building = view_ && !ParameterDialog::Current() ? host_.building() : nullptr;
    viewport::Guides guides;
    for (const auto& end : building ? EndsOf(*building) : std::vector<Vec3>{}) {
        guides.points.push_back(InMm(end));
    }
    if (view_ && (hasGuides_ || !guides.points.empty())) {
        hasGuides_ = !guides.points.empty();
        view_->SetGuides(guides);
    }
}

std::optional<BuildingDrag::Grip> BuildingDrag::GripAt(const QPointF& at) const {
    const auto* building = host_.building();
    const auto selected = host_.selected();
    if (!building || selected.empty()) {
        return std::nullopt;
    }
    Grip grip;
    grip.pixel = at;
    const auto ends = EndsOf(*building);
    for (std::size_t i = 0; i < ends.size(); ++i) {
        const auto pixel = view_->PixelOf(InMm(ends[i]));
        if (pixel && std::hypot(pixel->x() - at.x(), pixel->y() - at.y()) <= kGrab) {
            grip.end = i;
            grip.at = ends[i];
        }
    }
    if (!grip.end) {
        const std::string under = view_->ColoredPartAt(at);
        const auto part = std::find(selected.begin(), selected.end(), under) == selected.end() ? std::nullopt : building->FindElement(under);
        if (!part) {
            return std::nullopt;
        }
        const auto line = LineOf(*part);
        const auto near = OnPlan(*view_, at, line.front().z);
        grip.at = near ? *std::min_element(line.begin(), line.end(), [&](const auto& a, const auto& b) { return Away(a, *near) < Away(b, *near); }) : line.front();
    }
    const auto pressed = OnPlan(*view_, at, grip.at.z);
    if (!pressed) {
        return std::nullopt;
    }
    grip.pressed = *pressed;
    return grip;
}

std::optional<BuildingDrag::Target> BuildingDrag::TargetAt(const QPointF& at) const {
    const auto* building = host_.building();
    const auto now = building ? OnPlan(*view_, at, grip_->at.z) : std::nullopt;
    const auto selected = host_.selected();
    if (!now || selected.empty()) {
        return std::nullopt;
    }
    const Vec3 by{now->x - grip_->pressed.x, now->y - grip_->pressed.y, 0.0};
    const auto [reach, step] = PointerAt(*view_, *now, host_.unit());
    // Doors and windows go along their wall.
    const auto part = selected.size() == 1 ? building->FindElement(selected.front()) : std::nullopt;
    if (const auto wall = part && !part->hostGlobalId.empty() ? building->FindElement(part->hostGlobalId) : std::nullopt; wall && BuildingForms::TakesOpenings(*wall)) {
        const auto line = LineOf(*wall);
        const double length = Away(line[0], line[1]);
        const Vec3 way{(line[1].x - line[0].x) / length, (line[1].y - line[0].y) / length, 0.0};
        const double along = std::round((by.x * way.x + by.y * way.y) / step) * step;
        return Target{{along * way.x, along * way.y, 0.0}, {}};
    }
    const auto ends = grip_->end ? EndsOf(*building) : std::vector<Vec3>{};
    const auto found = snap_->Find(Plus(grip_->at, by), reach, step, ends.size() == 2 ? ends[1 - *grip_->end] : grip_->at);
    return Target{{found.at.x - grip_->at.x, found.at.y - grip_->at.y, 0.0}, found.helpers};
}

void BuildingDrag::Show(const Target& target) const {
    const auto* building = host_.building();
    viewport::Guides guides;
    for (const auto& id : host_.selected()) {
        const auto part = building->FindElement(id);
        if (!part) {
            continue;
        }
        std::vector<kernel::Vec3> line;
        const auto old = LineOf(*part);
        for (std::size_t i = 0; i < old.size(); ++i) {
            line.push_back(InMm(!grip_->end || *grip_->end == i ? Plus(old[i], target.by) : old[i]));
        }
        guides.chosenLines.push_back(std::move(line));
    }
    guides.chosenPoints.push_back(InMm(Plus(grip_->at, target.by)));
    for (const auto& helper : target.helpers) {
        const double z = grip_->at.z;
        guides.helperLines.push_back({InMm({helper.from.x, helper.from.y, z}), InMm({helper.to.x, helper.to.y, z})});
    }
    view_->SetGuides(guides);
    const auto size = [&](double meters) { return viewport::LengthText(meters * kMm, host_.unit(), 0); };
    host_.tell(BuildingForms::Tr("Moved by %1 along X and %2 along Y. Esc stops.").arg(size(target.by.x), size(target.by.y)));
}

void BuildingDrag::Drop(const Target& target) {
    const auto* now = host_.building();
    if (!now || (target.by.x == 0.0 && target.by.y == 0.0)) {
        ShowEnds();
        return;
    }
    auto building = *now;
    const auto selected = host_.selected();
    const auto done = grip_->end ? bim::MoveEnd(building, selected.front(), *grip_->end, Plus(grip_->at, target.by)) : bim::MoveJoined(building, selected, target.by);
    if (done) {
        host_.store(std::move(building), selected.size() == 1 ? BuildingForms::Tr("Moved the part.") : BuildingForms::Tr("Moved %1 parts.").arg(selected.size()));
    } else {
        host_.tell(QString::fromStdString(done.error));
    }
    ShowEnds();
}

bool BuildingDrag::eventFilter(QObject* watched, QEvent* event) {
    const auto stop = [this]() {
        grip_.reset();
        snap_.reset();
    };
    if (event->type() == QEvent::MouseButtonPress) {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        stop();
        if (mouse->button() == Qt::LeftButton && mouse->modifiers() == Qt::NoModifier && !ParameterDialog::Current() &&
            view_->CurrentNavigationTool() == viewport::NavigationTool::None) {
            grip_ = GripAt(mouse->position());
        }
    } else if (event->type() == QEvent::MouseMove && grip_) {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        if (!(mouse->buttons() & Qt::LeftButton)) {
            stop();
        } else if (snap_ || (mouse->position() - grip_->pixel).manhattanLength() >= 5.0) {
            if (const auto* building = host_.building(); building && !snap_) {
                const auto selected = host_.selected();
                const auto part = building->FindElement(selected.front());
                snap_.emplace(*building, part ? part->levelGlobalId : std::string(), std::set<std::string>(selected.begin(), selected.end()));
            }
            if (const auto target = snap_ ? TargetAt(mouse->position()) : std::nullopt) {
                Show(*target);
            }
            return true; // Or the view would draw a window to select with.
        }
    } else if (event->type() == QEvent::MouseButtonRelease && grip_ && snap_) {
        if (const auto target = TargetAt(static_cast<const QMouseEvent*>(event)->position())) {
            Drop(*target);
        }
        stop();
        return true;
    } else if (event->type() == QEvent::KeyPress && snap_ && static_cast<const QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        stop();
        ShowEnds();
        return true;
    }
    return QObject::eventFilter(watched, event);
}

bool BuildingPlan::IsShown(const ViewportWidget& view) const {
    const auto& section = view.Section();
    return height_ && section && section->normal.z == 1.0 && section->origin.z == *height_;
}

bool BuildingPlan::Toggle(ViewportWidget& view, double height) {
    const double cut = (height + kCut) * kMm;
    const bool wasShown = IsShown(view);
    if (wasShown && *height_ == cut) {
        height_.reset();
        view.SetSection(section_);
        view.RestoreCameraState(camera_);
        return false;
    }
    if (!wasShown) {
        camera_ = view.CaptureCameraState();
        section_ = view.Section();
    }
    height_ = cut;
    const auto now = view.CaptureCameraState();
    view.SetSection(kernel::Plane3{{0.0, 0.0, cut}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}); // First, so that the window keeps the plan without perspective
    view.RestoreCameraState(viewport::WithPerspective(viewport::FacingCamera(now, {now.focalPoint[0], now.focalPoint[1], now.focalPoint[2]}, {0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}), false));
    if (!wasShown && view.VisibleBox()) { // An empty building keeps its room for the first walls.
        view.FitAll();
    }
    return true;
}

} // namespace spark3d::ui::desktop
