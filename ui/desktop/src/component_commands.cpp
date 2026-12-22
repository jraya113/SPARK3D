// Parts of an assembly that are saved in files of their own.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "feature_form.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>

#include <algorithm>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

void DesktopWorkspace::OnPlaceComponent() {
    // "+" in the panel places the same part again.
    std::string file = std::exchange(placeAgain_, {});
    if (file.empty()) {
        const QString folder = documentPath_.isEmpty() ? QString() : QFileInfo(documentPath_).absolutePath();
        const QString chosen = QFileDialog::getOpenFileName(this, tr("Place Component"), folder,
                                                            tr("SPARK3D Documents (*.spark3d)"));
        if (chosen.isEmpty()) {
            return;
        }
        file = document::ComponentFileName(ToPath(chosen));
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto part = components_.Load(file);
    QGuiApplication::restoreOverrideCursor();
    if (part->shape.IsNull()) {
        Refuse(QString::fromStdString(part->error));
        return;
    }
    if (!documentPath_.isEmpty() && document::UsesFile(*part, ToPath(documentPath_))) {
        Refuse(tr("%1 cannot be placed in itself.").arg(documentName_));
        return;
    }

    FeatureNode f = NewFeature(FeatureType::Component, "");
    f.name = part->name + ":";
    f.componentFile = file;
    f.component = part;
    const auto features = session_.ListFeatures();
    const bool first = std::none_of(features.begin(), features.end(),
                                    [](const auto& other) { return other.type == FeatureType::Component; });
    f.parameters[document::param::kGrounded] = first ? 1.0 : 0.0;
    if (const auto bounds = kernel::KernelAdapter::ComputeBoundingBox(part->shape)) {
        f.plane.origin = FreeSpot(-bounds.value.min.x);
    }
    {
        ParameterDialog panel(tr("Place %1").arg(QString::fromStdString(part->name)), this);
        FeatureForm form(*this, panel, f);
        if (!form.Build() || !form.Run()) {
            return;
        }
        f = form.Read();
        if (ParameterDialog::WillRepeat()) {
            placeAgain_ = file;
        }
    }
    Commit(f, tr("Placed %1.").arg(QString::fromStdString(part->name)));
}

void DesktopWorkspace::OnUpdateComponents() {
    const auto before = session_.ContentId();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = session_.ReloadComponents(components_);
    QGuiApplication::restoreOverrideCursor();
    if (result.ok && session_.ContentId() == before) {
        ClearError();
        emit StatusMessage(tr("All parts are up to date."));
        return;
    }
    if (Report(result, tr("Took over the changed parts.")) && !result.failedFeatureIds.empty()) {
        Refuse(tr("After the update, these no longer work: %1. Point at one in the browser to see why.")
                   .arg(NamesOf(result.failedFeatureIds)));
    }
}

QStringList DesktopWorkspace::MissingComponents() const {
    QStringList missing;
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == FeatureType::Component && (!f.component || f.component->shape.IsNull())) {
            const QString reason = f.component ? QString::fromStdString(f.component->error) : QString::fromStdString(f.name);
            if (!missing.contains(reason)) {
                missing << reason;
            }
        }
    }
    return missing;
}

std::array<QDoubleSpinBox*, 6> FeatureForm::Placement() {
    const auto& at = start_.plane.origin;
    const auto turned = document::AnglesOf(start_.plane);
    const std::array<QDoubleSpinBox*, 6> boxes{
        panel_.AddLength(QStringLiteral("x"), Tr("X:"), at.x, -kReach, kReach),
        panel_.AddLength(QStringLiteral("y"), Tr("Y:"), at.y, -kReach, kReach),
        panel_.AddLength(QStringLiteral("z"), Tr("Z:"), at.z, -kReach, kReach),
        panel_.AddAngle(QStringLiteral("turnX"), Tr("Turn around X:"), turned.x, -360.0, 360.0),
        panel_.AddAngle(QStringLiteral("turnY"), Tr("Turn around Y:"), turned.y, -360.0, 360.0),
        panel_.AddAngle(QStringLiteral("turnZ"), Tr("Turn around Z:"), turned.z, -360.0, 360.0)};
    std::array<double, 6> shown{};
    std::transform(boxes.begin(), boxes.end(), shown.begin(), [](const auto* box) { return box->value(); });
    OnRead([boxes, shown, at, turned](FeatureNode& f) {
        // A field that was not touched must not round the exact place.
        const std::array<double, 6> exact{at.x, at.y, at.z, turned.x, turned.y, turned.z};
        std::array<double, 6> now{};
        bool changed = false;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const bool touched = boxes[i]->value() != shown[i];
            now[i] = touched ? boxes[i]->value() : exact[i];
            changed = changed || touched;
        }
        if (changed) {
            f.plane = document::PlaceFromAngles({now[0], now[1], now[2]}, {now[3], now[4], now[5]});
        }
    });
    Check(document::param::kGrounded, "grounded", Tr("Grounded"))
        ->setToolTip(Tr("Keeps the part at this place. Other parts are moved to fit it"));
    return boxes;
}

} // namespace spark3d::ui::desktop
