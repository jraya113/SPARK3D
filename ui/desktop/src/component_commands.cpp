// Parts of an assembly that are saved in files of their own.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "feature_form.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>

#include <algorithm>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

std::shared_ptr<const document::ComponentPart> DesktopWorkspace::LoadPart(const std::string& file, const std::string& configuration,
                                                                          bool needsBodies) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto part = components_.Load(file, configuration);
    QGuiApplication::restoreOverrideCursor();
    if (needsBodies ? part->shape.IsNull() : !document::IsUsable(*part)) {
        Refuse(QString::fromStdString(part->error));
        return nullptr;
    }
    if (!documentPath_.isEmpty() && document::UsesFile(*part, ToPath(documentPath_))) {
        Refuse(tr("%1 cannot be placed in itself.").arg(documentName_));
        return nullptr;
    }
    return part;
}

void DesktopWorkspace::OnPlaceComponent() {
    // "+" in the panel places the same part again.
    auto [file, version] = std::exchange(placeAgain_, {});
    if (file.empty()) {
        const QString folder = documentPath_.isEmpty() ? QString() : QFileInfo(documentPath_).absolutePath();
        const QString chosen = QFileDialog::getOpenFileName(this, tr("Place Component"), folder,
                                                            tr("SPARK3D Documents (*.spark3d)"));
        if (chosen.isEmpty()) {
            return;
        }
        file = document::ComponentFileName(ToPath(chosen));
    }
    const auto part = LoadPart(file, version);
    if (!part) {
        return;
    }

    FeatureNode f = NewFeature(FeatureType::Component, "");
    f.name = part->name + ":";
    f.componentFile = file;
    f.componentConfiguration = version;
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
            placeAgain_ = {file, f.componentConfiguration};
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

std::optional<FeatureNode> DesktopWorkspace::SelectedComponent() const {
    if (const auto f = session_.GetFeature(FocusedFeature().toStdString()); f && f->type == FeatureType::Component) {
        return f;
    }
    const auto features = session_.ListFeatures();
    const auto* component = document::ComponentOfBody(features, selection_.bodyId).component;
    return component ? std::optional(*component) : std::nullopt;
}

void DesktopWorkspace::OnReplaceComponent() {
    const auto selected = SelectedComponent();
    if (!selected) {
        Refuse(tr("Select a placed part first."));
        return;
    }
    // A standard part has no folder of its own.
    const QString beside = generators::IsLibraryKey(selected->componentFile) ? documentPath_
                                                                           : QString::fromStdString(selected->componentFile);
    const QString chosen = QFileDialog::getOpenFileName(
        this, tr("Replace %1").arg(QString::fromStdString(selected->name)),
        beside.isEmpty() ? QString() : QFileInfo(beside).absolutePath(), tr("SPARK3D Documents (*.spark3d)"));
    if (chosen.isEmpty()) {
        return;
    }
    auto part = LoadPart(document::ComponentFileName(ToPath(chosen)));
    if (!part) {
        return;
    }
    if (!part->shownConfiguration.empty()) {
        // The same version when the new file has it, or else the one that it shows now.
        const auto& all = part->configurations;
        const bool hasIt = std::find(all.begin(), all.end(), selected->componentConfiguration) != all.end();
        part = LoadPart(part->file, hasIt ? selected->componentConfiguration : part->shownConfiguration);
        if (!part) {
            return;
        }
    }
    std::vector<std::string> all;
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == FeatureType::Component && f.componentFile == selected->componentFile) {
            all.push_back(f.id);
        }
    }
    if (all.size() > 1) {
        const auto answer = QMessageBox::question(
            this, tr("Replace Part"), tr("This part is placed %1 times. Replace all of them?").arg(all.size()),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::No);
        if (answer == QMessageBox::Cancel) {
            return;
        }
        if (answer == QMessageBox::No) {
            all = {selected->id};
        }
    }
    const auto result = session_.ReplaceComponents(all, part);
    if (Report(result, tr("Replaced the part with %1.").arg(QString::fromStdString(part->name))) &&
        !result.failedFeatureIds.empty()) {
        Refuse(tr("These do not fit to the new part: %1. Double-click one to pick its faces again.")
                   .arg(NamesOf(result.failedFeatureIds)));
    }
}

void DesktopWorkspace::OnOpenPart() {
    auto selected = SelectedDerived();
    if (!selected) {
        selected = SelectedComponent();
    }
    if (!selected) {
        Refuse(tr("Select a placed part first."));
        return;
    }
    if (generators::IsLibraryKey(selected->componentFile)) {
        Refuse(tr("A standard part has no file to open. Double-click it in the browser to change its size."));
        return;
    }
    if (documentPath_.isEmpty()) {
        Refuse(tr("Save the assembly first, so that you can return to it."));
        return;
    }
    const QStringList back = returnTo_ + QStringList{documentPath_};
    if (OpenInTab(QString::fromStdString(selected->componentFile))) {
        returnTo_ = back;
        emit StatusMessage(tr("Opened %1. Choose Assemble > Return to go back.").arg(documentName_));
    }
}

void DesktopWorkspace::OnReturnToAssembly() {
    if (returnTo_.isEmpty()) {
        Refuse(tr("This document was not opened from an assembly."));
        return;
    }
    QStringList back = returnTo_;
    const QString assembly = back.takeLast();
    if (!FinishInPlace()) {
        return;
    }
    const bool wasOpen = !byTouch_ && DocumentAt(assembly);
    if (!OpenInTab(assembly)) {
        return;
    }
    if (wasOpen) {
        OnUpdateComponents(); // The part can have changed.
    } else {
        returnTo_ = back;
    }
}

QStringList DesktopWorkspace::MissingComponents() const {
    QStringList missing;
    for (const auto& f : session_.ListFeatures()) {
        if (!f.componentFile.empty() && (!f.component || !document::IsUsable(*f.component))) {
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
