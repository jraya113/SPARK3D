// How the view shows the model.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "spark3d/viewport/pbr_materials.hpp"
#include "tablet_bridge_parts.hpp"

#include <QColor>

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::ui::tablet {

using namespace detail;

namespace {

struct ViewName {
    const char* name;
    viewport::StandardView view;
};

constexpr ViewName kViews[] = {
    {"front", viewport::StandardView::Front},   {"back", viewport::StandardView::Back},
    {"left", viewport::StandardView::Left},     {"right", viewport::StandardView::Right},
    {"top", viewport::StandardView::Top},       {"bottom", viewport::StandardView::Bottom},
    {"home", viewport::StandardView::Isometric},
};

} // namespace

QVariantList TabletBridge::ViewAxes() const {
    const auto axes = viewport::AxesOf(camera_);
    QVariantList out;
    for (const auto& axis : {axes.right, axes.up, axes.forward}) {
        out << axis.x << axis.y << axis.z;
    }
    return out;
}

void TabletBridge::LookAtFace() {
    if (items_.empty()) {
        return;
    }
    const auto plane = session_.GetFacePlane(items_.back().bodyId, items_.back().subId);
    const auto box = session_.GetBodyBoundingBox(items_.back().bodyId);
    if (!plane || !box) {
        return;
    }
    constexpr double kRoomAround = 1.6;
    const double height = kRoomAround * std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()});
    OnView([camera = viewport::LookAt(camera_, plane.value, height)](auto& view) { view.RestoreCameraState(camera); });
    UpdateCamera(viewport::LookAt(camera_, plane.value, height));
}

// --- View ---

void TabletBridge::fitAll() {
    if (PageOpen()) {
        host_->RunCommand("view.fit_all");
        emit PageRedrawn();
    } else {
        OnView([](auto& view) { view.FitAll(); });
        LeaveRoom();
    }
}

void TabletBridge::setCoveredRight(double width) {
    coveredRight_ = width;
}

void TabletBridge::LeaveRoom() {
    constexpr double kLeft = 92.0; // Of the main menu
    const double width = viewSize_.width();
    const double height = viewSize_.height();
    const double free = width - kLeft - coveredRight_;
    if (free < kLeft || height <= 0.0) {
        return;
    }
    // The model fills the smaller side of the view.
    const double factor = std::min(free, height) / std::min(width, height);
    const double aside = (kLeft - coveredRight_) / 2.0;
    OnView([&](auto& view) {
        view.ZoomAt(width / 2.0, height / 2.0, factor);
        view.PanByPixels(aside, 0.0);
    });
}

void TabletBridge::setView(const QString& name) {
    if (RenderOpen()) {
        host_->RunCommand("view.iso");
        return;
    }
    for (const auto& [known, standard] : kViews) {
        if (name == QLatin1String(known)) {
            OnView([standard](auto& view) { view.SetStandardView(standard); });
            LeaveRoom();
        }
    }
}

void TabletBridge::setDisplayMode(const QString& name) {
    for (const auto& [known, mode] : kDisplayModes) {
        if (name == QLatin1String(known)) {
            displayMode_ = mode;
            OnEveryView([mode](auto& view) { view.SetDisplayMode(mode); });
            emit AppearanceUpdated();
        }
    }
}

QVariantList TabletBridge::appearances() const {
    QVariantList out;
    for (const auto& preset : viewport::GetMaterialPresets()) {
        const auto& [r, g, b] = preset.baseColorRgb;
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(preset.id)},
                           {QStringLiteral("label"), QString::fromStdString(preset.displayName)},
                           {QStringLiteral("color"), QColor::fromRgbF(static_cast<float>(r), static_cast<float>(g),
                                                                      static_cast<float>(b))}};
    }
    return out;
}

void TabletBridge::applyAppearance(const QString& presetId) {
    const std::string id = presetId.toStdString();
    OnEveryView([&id](auto& view) { view.ApplyAppearancePreset(id); });
    if (host_) {
        host_->SetAppearance(id); // Saves it with the document
        quickAppearance_ = id;
    }
    emit FinishChosen(presetId);
    const auto* preset = viewport::FindMaterialPreset(id);
    ShowToast(tr("Finish: %1").arg(preset ? QString::fromStdString(preset->displayName) : tr("Plain")));
}

void TabletBridge::applyLighting(const QString& presetId) {
    viewport::LightingPreset preset{};
    if (presetId == QLatin1String("studio")) {
        preset = viewport::LightingPreset::StudioNeutral;
    } else if (presetId == QLatin1String("warm")) {
        preset = viewport::LightingPreset::WarmShowroom;
    } else if (presetId == QLatin1String("lab")) {
        preset = viewport::LightingPreset::HighContrastLab;
    } else {
        ShowToast(tr("Unknown lighting: %1").arg(presetId));
        return;
    }
    OnEveryView([preset](auto& view) { view.SetLighting(preset); });
    ShowToast(tr("Lighting: %1").arg(presetId));
}

void TabletBridge::ApplyHidden() {
    const std::vector<std::string> hidden(hidden_.begin(), hidden_.end());
#if defined(SPARK3D_HAS_QUICK_VTK)
    if (quick_) {
        quick_->SetHiddenBodies(hidden);
        emit DocumentUpdated();
        return;
    }
#endif
    if (viewport_) {
        // The desktop has no way to bring a hidden body back, so it shows them all.
        viewport_->SetHiddenBodies(shown_ ? hidden : std::vector<std::string>{});
    }
    emit DocumentUpdated();
}

void TabletBridge::toggleVisible(const QString& bodyId) {
    const std::string id = bodyId.toStdString();
    if (hidden_.erase(id) == 0) {
        hidden_.insert(id);
        if (std::any_of(items_.begin(), items_.end(), [&](const auto& item) { return item.bodyId == id; })) {
            finishEdit();
        }
    }
    ApplyHidden();
}

void TabletBridge::isolate(const QString& bodyId) {
    hidden_.clear();
    for (const auto& body : session_.ListBodies()) {
        if (body.id != bodyId.toStdString()) {
            hidden_.insert(body.id);
        }
    }
    ApplyHidden();
    fitAll();
}

void TabletBridge::showAll() {
    hidden_.clear();
    ApplyHidden();
}

} // namespace spark3d::ui::tablet
