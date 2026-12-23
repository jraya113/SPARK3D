// Selects, shows and hides the planes and axes that a model is built on, and asks for the plane of a
// new sketch.
#include "parameter_dialog.hpp"
#include "section_tool.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QLabel>

#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

std::optional<document::Datum> DesktopWorkspace::SelectedPlane() const {
    if (selectedDatum_.empty()) {
        return std::nullopt;
    }
    for (auto& datum : document::ListDatums(session_)) {
        if (datum.id == selectedDatum_ && datum.kind == document::DatumKind::Plane) {
            return datum;
        }
    }
    return std::nullopt;
}

void DesktopWorkspace::SelectDatum(const std::string& id) {
    if (viewport_) {
        viewport_->SelectDatum(id);
    } else {
        OnSelectionChanged({});
    }
    OnDatumPicked(id, false);
}

void DesktopWorkspace::OnDatumPicked(const std::string& id, bool inView) {
    if (inView && TakeDatum(id)) {
        return;
    }
    selectedDatum_ = id;
    if (choosingPlane_) {
        UseChosenPlane();
        return;
    }
    if (inView) {
        MarkInBrowser(id);
        ShowMiniToolbar();
    }
}

void DesktopWorkspace::ShowDatums(const std::vector<std::string>& ids, bool shown) {
    Report(document::ShowDatums(session_, ids, shown), shown ? tr("Shown in the 3D view.") : tr("Hidden in the 3D view."));
}

void DesktopWorkspace::ChoosePlane(bool on) {
    if (choosingPlane_ == on) {
        return;
    }
    choosingPlane_ = on;
    if (!planeHint_) {
        planeHint_ = new QLabel(viewportHost_);
        planeHint_->setObjectName(QStringLiteral("planeHint"));
    }
    if (on) {
        planeHint_->setText(PlanePrompt());
    } else {
        HidePickHint();
    }
    planeHint_->setVisible(on);
    PositionOverlays();
    if (viewport_) {
        viewport_->SetChoosingPlane(on);
        if (on) {
            viewport_->SetNavigationTool(viewport::NavigationTool::None);
            viewport_->SetSelectionFilter(viewport::SelectionFilter::Faces);
            viewport_->SetWindowSelect(false);
            viewport_->setFocus(); // For Esc
        } else {
            ResetPicking();
        }
    }
    emit StatusMessage(on ? planeHint_->text() : tr("Ready"));
}

void DesktopWorkspace::AskForPlane(const QString& request) {
    ChoosePlane(true);
    planeHint_->setText(request);
    PositionOverlays();
    emit StatusMessage(request);
}

void DesktopWorkspace::UseChosenPlane() {
    // The view or the tree that reports the click must return first.
    QMetaObject::invokeMethod(this, [this]() {
        if (choosingPlane_ && sectionTool_->IsRunning()) {
            CutAtChosenPlane();
        } else if (choosingPlane_ && !ParameterDialog::Current()) {
            OnStartFaceSketch();
        }
    }, Qt::QueuedConnection);
}

} // namespace spark3d::ui::desktop
