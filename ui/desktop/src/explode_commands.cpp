// The exploded view: the parts of an assembly drawn apart. The model itself does not change.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/assembly/explode.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"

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
    viewport_->SetExplodedView(exploded_.on ? ExplodedShifts() : std::vector<viewport::BodyShift>{});
}

std::vector<viewport::BodyShift> DesktopWorkspace::ExplodedShifts() const {
    const auto bodies = session_.ListBodies();
    if (bodies.size() < 2) {
        return {};
    }
    const auto features = session_.ListFeatures();
    const auto state = session_.GetAssemblyState();
    std::vector<assembly::ExplodedPart> parts;
    kernel::BoundingBox all = bodies.front().bounds;
    bool hasBase = false;
    for (const auto& body : bodies) {
        const auto& b = body.bounds;
        all.min = {std::min(all.min.x, b.min.x), std::min(all.min.y, b.min.y), std::min(all.min.z, b.min.z)};
        all.max = {std::max(all.max.x, b.max.x), std::max(all.max.y, b.max.y), std::max(all.max.z, b.max.z)};
        assembly::ExplodedPart part{b, false, std::nullopt};
        if (const auto placed = document::ComponentOfBody(features, body.id); placed.component) {
            const auto grounded = placed.component->parameters.find(document::param::kGrounded);
            // Only one part stays, so that all others come apart.
            part.base = !hasBase && !placed.pattern && grounded != placed.component->parameters.end() && grounded->second != 0.0;
            hasBase = hasBase || part.base;
            if (const auto axis = state.axes.find(placed.component->id); axis != state.axes.end()) {
                part.axis = axis->second;
            }
        }
        parts.push_back(part);
    }
    const double size = std::max({all.SizeX(), all.SizeY(), all.SizeZ()});
    const auto apart = assembly::Explode(parts, 0.15 * size * exploded_.spacing / 100.0);
    std::vector<viewport::BodyShift> shifts;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        Vec3 by = apart[i];
        if (const auto hand = exploded_.moved.find(bodies[i].id); hand != exploded_.moved.end()) {
            by = {by.x + hand->second.x, by.y + hand->second.y, by.z + hand->second.z};
        }
        shifts.push_back({bodies[i].id, {by, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}});
    }
    return shifts;
}

void DesktopWorkspace::LeaveExplodedView() {
    exploded_.on = false;
    explodedDrag_.reset();
    ShowExploded();
}

void DesktopWorkspace::OnExplodedView() {
    if (!viewport_) {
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
    const ExplodedView before = exploded_;
    exploded_.on = true;
    bool accepted = false;
    {
        ParameterDialog panel(tr("Exploded View"), this);
        auto* spacing = panel.AddWholeNumber(QStringLiteral("spacing"), tr("Spacing (%):"),
                                             static_cast<int>(std::lround(exploded_.spacing)), 0, 1000);
        auto* automatic = panel.AddCheck(QStringLiteral("automatic"), tr("Forget what was moved by hand"), false);
        panel.SetShown(automatic, !before.moved.empty());
        const auto show = [&]() {
            exploded_.spacing = spacing->value();
            exploded_.moved = automatic->isChecked() ? std::map<std::string, Vec3>{} : before.moved;
            ShowExploded();
        };
        connect(&panel, &ParameterDialog::ValueChanged, spacing, show);
        show();
        viewport_->FitAll();
        accepted = panel.Run();
    }
    if (!accepted) {
        exploded_ = before;
        LeaveExplodedView();
        return;
    }
    UpdateDocumentTitle();
    emit StatusMessage(tr("Drag a part to move it along an axis. Choose Exploded View again to put the parts together."));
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
