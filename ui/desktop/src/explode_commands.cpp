// The exploded view: the parts of an assembly drawn apart. The model itself does not change.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/viewport/exploded_view.hpp"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Vec3;

QString DesktopWorkspace::ExplodedView::ToText() const {
    if (spacing == 100.0 && moved.empty()) {
        return {};
    }
    QJsonObject bodies;
    for (const auto& [id, by] : moved) {
        bodies[QString::fromStdString(id)] = QJsonArray{by.x, by.y, by.z};
    }
    const QJsonObject all{{QStringLiteral("spacing"), spacing}, {QStringLiteral("moved"), bodies}};
    return QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact));
}

DesktopWorkspace::ExplodedView DesktopWorkspace::ExplodedView::FromText(const QString& text) {
    ExplodedView view;
    const auto all = QJsonDocument::fromJson(text.toUtf8()).object();
    view.spacing = std::clamp(all.value(QStringLiteral("spacing")).toDouble(100.0), 0.0, 1000.0);
    const auto bodies = all.value(QStringLiteral("moved")).toObject();
    for (auto it = bodies.begin(); it != bodies.end(); ++it) {
        const auto by = it.value().toArray();
        view.moved[it.key().toStdString()] = {by.at(0).toDouble(), by.at(1).toDouble(), by.at(2).toDouble()};
    }
    return view;
}

void DesktopWorkspace::ShowExploded() {
    if (!viewport_) {
        return;
    }
    exploded_.on = exploded_.on && session_.ListBodies().size() > 1;
    std::vector<viewport::BodyShift> shifts;
    if (exploded_.on) {
        shifts = ExplodedShifts();
    } else {
        for (const auto& [body, motion] : loose_) {
            shifts.push_back({body, motion});
        }
    }
    viewport_->SetExplodedView(shifts, exploded_.on && exploded_.trails);
    UpdateBodyDrags();
}

std::vector<viewport::BodyShift> DesktopWorkspace::ExplodedShifts() const {
    return ExplodedShifts(exploded_.spacing, exploded_.moved);
}

std::vector<viewport::BodyShift> DesktopWorkspace::ExplodedShifts(double spacing, const std::map<std::string, Vec3>& moved) const {
    auto shifts = viewport::ExplodedShifts(session_, spacing);
    for (auto& shift : shifts) {
        if (const auto hand = moved.find(shift.bodyId); hand != moved.end()) {
            const Vec3& by = shift.motion.origin;
            shift.motion.origin = {by.x + hand->second.x, by.y + hand->second.y, by.z + hand->second.z};
        }
    }
    return shifts;
}

void DesktopWorkspace::LeaveExplodedView() {
    exploded_.on = false;
    loose_.clear();
    explodedDrag_.reset();
    ShowExploded();
}

void DesktopWorkspace::OnExplodedView() {
    if (presentation_ && session_.ListBodies().size() < 2) {
        Refuse(tr("The model has only one part."));
        return;
    }
    if (!viewport_) {
        return;
    }
    if (presentation_) {
        if (AskExploded()) {
            StoreShownView(tr("Changed this view. Drag a part to move it along an axis."));
        }
        return;
    }
    if (exploded_.on) {
        LeaveExplodedView();
        emit StatusMessage(tr("The parts are together again."));
        return;
    }
    if (session_.ListBodies().size() < 2) {
        Refuse(tr("Add at least 2 parts first."));
        return;
    }
    const bool accepted = AskExploded();
    UpdateBodyDrags(); // The panel is closed now.
    if (accepted) {
        UpdateDocumentTitle();
        emit StatusMessage(tr("Drag a part to move it along an axis. Choose Exploded View again to put the parts together."));
    }
}

bool DesktopWorkspace::AskExploded() {
    const ExplodedView before = exploded_;
    exploded_.on = true;
    ParameterDialog panel(tr("Exploded View"), this);
    auto* spacing = panel.AddWholeNumber(QStringLiteral("spacing"), tr("Spacing (%):"),
                                         static_cast<int>(std::lround(exploded_.spacing)), 0, 1000);
    auto* automatic = panel.AddCheck(QStringLiteral("automatic"), tr("Forget what was moved by hand"), false);
    panel.SetShown(automatic, !before.moved.empty());
    auto* trails = panel.AddCheck(QStringLiteral("trails"), tr("Lines to where the parts belong"), before.trails);
    panel.SetShown(trails, presentation_.has_value());
    const auto show = [&]() {
        exploded_.spacing = spacing->value();
        exploded_.moved = automatic->isChecked() ? std::map<std::string, Vec3>{} : before.moved;
        exploded_.trails = trails->isChecked();
        ShowExploded();
    };
    connect(&panel, &ParameterDialog::ValueChanged, spacing, show);
    show();
    if (!presentation_) {
        viewport_->FitAll();
    }
    if (panel.Run()) {
        return true;
    }
    exploded_ = before;
    ShowExploded();
    return false;
}

void DesktopWorkspace::DragExploded(const Vec3& target) {
    if (!explodedDrag_ || !viewport_) {
        return;
    }
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const auto camera = viewport_->CaptureCameraState();
    Vec3 look{camera.focalPoint[0] - camera.position[0], camera.focalPoint[1] - camera.position[1],
              camera.focalPoint[2] - camera.position[2]};
    const double length = std::sqrt(dot(look, look));
    look = {look.x / length, look.y / length, look.z / length};
    const auto& from = explodedDrag_->grabbed;
    const Vec3 way{target.x - from.x, target.y - from.y, target.z - from.z};
    // The axis that runs on the screen the way the pointer went. One that points at the eye cannot.
    Vec3 by{};
    double best = 0.0;
    for (const Vec3& axis : {Vec3{0, 0, 1}, Vec3{1, 0, 0}, Vec3{0, 1, 0}}) {
        const double seen = 1.0 - dot(axis, look) * dot(axis, look);
        const double along = dot(way, axis);
        if (seen > 0.05 && std::abs(along) / std::sqrt(seen) > best) {
            best = std::abs(along) / std::sqrt(seen);
            by = {axis.x * along / seen, axis.y * along / seen, axis.z * along / seen};
        }
    }
    const auto& start = explodedDrag_->before;
    exploded_.moved[explodedDrag_->bodyId] = {start.x + by.x, start.y + by.y, start.z + by.z};
    ShowExploded();
}

} // namespace spark3d::ui::desktop
