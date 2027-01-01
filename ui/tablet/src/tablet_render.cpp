// The Render page on the tablet.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "tablet_bridge_parts.hpp"

#include <QTimer>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace spark3d::ui::tablet {

namespace {

// In the order of shell::RenderPanel and shell::HostControl::Kind
constexpr const char* kRenderPanels[] = {"materials", "lighting", "background", "camera", "picture"};

constexpr const char* kControlKinds[] = {"text", "choice", "number", "slider", "switch", "color", "button"};

} // namespace

void TabletBridge::UpdateRender(shell::RenderChange what) {
    const bool open = RenderOpen();
    if (open != renderOpen_) {
        renderOpen_ = open;
        if (open && (!items_.empty() || !sketchId_.empty())) {
            ClearSelection();
        }
        emit SketchUpdated(); // The picture covers everything else.
        emit PageRedrawn();
        emit DocumentUpdated();
        UpdateRender(shell::RenderChange::Materials);
        what = shell::RenderChange::State;
    }
    switch (what) {
    case shell::RenderChange::State:
        SetRenderPanel(renderPanel_);
        emit RenderProgressed();
        break;
    case shell::RenderChange::Progress: emit RenderProgressed(); break;
    case shell::RenderChange::Materials:
        renderMaterials_ = host_ ? host_->RenderMaterials() : std::vector<shell::HostMaterial>{};
        emit RenderMaterialsUpdated();
        break;
    case shell::RenderChange::Pictures:
        if (!picturesTimer_->isActive()) {
            picturesTimer_->start();
        }
        break;
    case shell::RenderChange::Look: emit PageRedrawn(); break;
    }
}

bool TabletBridge::RenderOpen() const {
    return host_ && host_->RenderState().open;
}

QVariantMap TabletBridge::Render() const {
    const auto state = host_ ? host_->RenderState() : shell::HostRenderState{};
    return {{QStringLiteral("open"), state.open},
            {QStringLiteral("canUndo"), state.canUndo},
            {QStringLiteral("canRedo"), state.canRedo},
            {QStringLiteral("material"), QString::fromStdString(state.material)}};
}

QVariantMap TabletBridge::RenderProgress() const {
    const auto state = host_ ? host_->RenderState() : shell::HostRenderState{};
    return {{QStringLiteral("text"), QString::fromStdString(state.progress)}, {QStringLiteral("saving"), state.saving}};
}

void TabletBridge::SetRenderPanel(const QString& name) {
    renderPanel_ = name;
    renderControls_.clear();
    const auto found = std::find_if(std::begin(kRenderPanels), std::end(kRenderPanels),
                                    [&name](const char* known) { return name == QLatin1String(known); });
    if (host_ && found != std::end(kRenderPanels)) {
        for (const auto& control : host_->RenderControls(static_cast<shell::RenderPanel>(found - std::begin(kRenderPanels)))) {
            QStringList choices;
            for (const auto& choice : control.choices) {
                choices << QString::fromStdString(choice);
            }
            renderControls_ << QVariantMap{{QStringLiteral("kind"), QLatin1String(kControlKinds[static_cast<std::size_t>(control.kind)])},
                                           {QStringLiteral("id"), QString::fromStdString(control.id)},
                                           {QStringLiteral("label"), QString::fromStdString(control.label)},
                                           {QStringLiteral("text"), QString::fromStdString(control.text)},
                                           {QStringLiteral("value"), control.value},
                                           {QStringLiteral("least"), control.least},
                                           {QStringLiteral("most"), control.most},
                                           {QStringLiteral("unit"), QString::fromStdString(control.unit)},
                                           {QStringLiteral("choices"), choices},
                                           {QStringLiteral("usable"), control.usable}};
        }
    }
    emit RenderUpdated();
}

QVariantList TabletBridge::RenderMaterials() const {
    QVariantList out;
    for (const auto& material : renderMaterials_) {
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(material.id)},
                           {QStringLiteral("name"), QString::fromStdString(material.name)}};
    }
    return out;
}

QImage TabletBridge::MaterialPicture(int index) const {
    return host_ && index >= 0 && index < static_cast<int>(renderMaterials_.size())
               ? host_->RenderMaterialPicture(renderMaterials_[static_cast<std::size_t>(index)].id)
               : QImage();
}

void TabletBridge::setRenderControl(const QString& id, double value) {
    for (const auto& entry : std::as_const(renderControls_)) {
        const auto control = entry.toMap();
        if (control.value(QStringLiteral("id")).toString() != id) {
            continue;
        }
        const QString kind = control.value(QStringLiteral("kind")).toString();
        if (kind == QLatin1String("choice") || kind == QLatin1String("button") || value < control.value(QStringLiteral("least")).toDouble()) {
            // These may open a dialog.
            WithHost([name = id.toStdString(), value](shell::WorkspaceHost& host) { host.SetRenderControl(name, value); });
        } else if (host_) {
            host_->SetRenderControl(id.toStdString(), value);
        }
        return;
    }
    if (host_) { // In another panel, such as Cancel
        host_->SetRenderControl(id.toStdString(), value);
    }
}

void TabletBridge::searchMaterials(const QString& text) {
    if (host_) {
        host_->SearchRenderMaterials(text.toStdString());
    }
}

void TabletBridge::useMaterial(const QString& id) {
    if (host_) {
        host_->UseRenderMaterial(id.toStdString());
    }
}

void TabletBridge::setRenderMargins(double left, double top, double right, double bottom) {
    if (host_) {
        host_->SetRenderMargins(left, top, right, bottom);
    }
}

} // namespace spark3d::ui::tablet
