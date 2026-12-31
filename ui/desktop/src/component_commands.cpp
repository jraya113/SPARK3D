// Parts of an assembly that are saved in files of their own.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "feature_form.hpp"
#include "file_contents.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "part_parameter_controller.hpp"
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
#include <array>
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
        const FileContents contents(*this);
        const QString chosen = contents.AskForModel(tr("Place Component"), documentPath_);
        const auto used = chosen.isEmpty() ? std::nullopt : contents.PlaceToUse(chosen);
        if (!used) {
            return;
        }
        file = document::ComponentFileName(ToPath(*used));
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
    if (viewport_ && !OnTablet()) {
        HangOnPointer(f);
        return;
    }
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
    if (Commit(f, tr("Placed %1.").arg(QString::fromStdString(part->name)))) {
        ConnectIMates(session_.ListFeatures().back().outputBodyId);
    }
}

void DesktopWorkspace::OnUpdateComponents() {
    const bool wereLoose = !std::exchange(loose_, {}).empty();
    if (wereLoose) {
        ShowExploded();
    }
    const auto before = session_.ContentId();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto result = session_.ReloadComponents(components_);
    QGuiApplication::restoreOverrideCursor();
    if (const auto followed = result.ok ? findChild<PartParameterController*>()->Follow(true) : result; result.ok && !followed.ok) {
        emit DocumentMutated();
        Refuse(QString::fromStdString(followed.error));
        return;
    }
    const auto adapted = result.ok ? AdaptParts() : Adapted{};
    if (!adapted.problem.isEmpty()) {
        emit DocumentMutated();
        Refuse(adapted.problem);
        return;
    }
    if (!adapted.files.isEmpty()) {
        Report(result, tr("Changed %1 to fit.").arg(adapted.files.join(QStringLiteral(", "))));
        return;
    }
    const QString stays = tr("The files of the parts stay as they are, so some parts do not fit.");
    if (result.ok && session_.ContentId() == before) {
        ClearError();
        emit StatusMessage(adapted.declined ? stays : wereLoose ? tr("The parts are back where their relationships hold them.") : tr("All parts are up to date."));
        return;
    }
    if (Report(result, adapted.declined ? stays : tr("Took over the changed parts.")) && !result.failedFeatureIds.empty()) {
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
    const FileContents contents(*this);
    const QString chosen = contents.AskForModel(tr("Replace %1").arg(QString::fromStdString(selected->name)), beside);
    const auto used = chosen.isEmpty() ? std::nullopt : contents.PlaceToUse(chosen);
    if (!used) {
        return;
    }
    auto part = LoadPart(document::ComponentFileName(ToPath(*used)));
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
        emit StatusMessage(tr("Opened %1. To go back, choose the tab of the assembly.").arg(documentName_));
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
    GoToTab(FirstTab()); // The tabs of a part exist in an assembly too, but the work goes on with its own.
    if (wasOpen) {
        OnUpdateComponents(); // The part can have changed.
    } else {
        returnTo_ = back;
    }
}

QStringList DesktopWorkspace::MissingComponents() const {
    QStringList missing;
    for (const auto& f : session_.ListFeatures()) {
        if (!f.componentFile.empty() && !f.notLoaded && (!f.component || !document::IsUsable(*f.component))) {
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
    const std::array<ValueBox*, 6> boxes{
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
    if (OnDesktop()) {
        PlacementArrows(boxes);
    }
    std::array<QDoubleSpinBox*, 6> out{};
    std::copy(boxes.begin(), boxes.end(), out.begin());
    return out;
}

void FeatureForm::PlacementArrows(const std::array<ValueBox*, 6>& boxes) {
    if (inSteps_) {
        const bool inches = panel_.Unit() == document::LengthUnit::Inch;
        lengthStep_ = panel_.AddLength(QStringLiteral("lengthStep"), Tr("Step:"), inches ? 0.25 * 25.4 : 5.0, 0.0, kReach);
        angleStep_ = panel_.AddAngle(QStringLiteral("angleStep"), Tr("Turn by:"), 15.0, 0.0, 180.0);
    }
    const auto bounds = start_.component ? start_.component->bounds : kernel::BoundingBox{};
    const kernel::Vec3 middle{0.5 * (bounds.min.x + bounds.max.x), 0.5 * (bounds.min.y + bounds.max.y), 0.5 * (bounds.min.z + bounds.max.z)};
    const double reach = 0.6 * std::max({bounds.SizeX(), bounds.SizeY(), bounds.SizeZ(), 10.0});
    // The part is seen around its middle, so that is where the arrows are.
    const auto place = [boxes](bool moved) {
        const auto value = [&](std::size_t i) { return boxes[i]->value(); };
        return document::PlaceFromAngles(moved ? kernel::Vec3{value(0), value(1), value(2)} : kernel::Vec3{}, {value(3), value(4), value(5)});
    };
    ArrowsAlongAxes({boxes[0], boxes[1], boxes[2]}, [place, middle]() { return std::optional(document::PointIn(place(false), middle)); });
    constexpr std::array<const char*, 3> kTurns{"turnX", "turnY", "turnZ"};
    for (std::size_t i = 0; i < kTurns.size(); ++i) {
        AddArrow(kTurns[i], boxes[3 + i], [=]() {
            // The turns around the axes that come later also turn this one.
            const auto later = document::PlaceFromAngles({}, {0.0, i < 1 ? boxes[4]->value() : 0.0, i < 2 ? boxes[5]->value() : 0.0});
            const auto axis = document::PointIn(later, {i == 0 ? 1.0 : 0.0, i == 1 ? 1.0 : 0.0, i == 2 ? 1.0 : 0.0});
            const auto arm = document::PointIn(later, {i == 1 ? 0.0 : i == 2 ? reach : 0.0, i == 0 ? reach : 0.0, i == 1 ? reach : 0.0});
            const auto at = document::PointIn(place(true), middle);
            return AroundAxis({at, axis}, {at.x + arm.x, at.y + arm.y, at.z + arm.z}, boxes[3 + i]->value());
        });
    }
}

} // namespace spark3d::ui::desktop
