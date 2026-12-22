// Stands in for sketch_commands.cpp in a build without the constraint solver (libslvs).
#include "spark3d/ui/desktop/desktop_workspace.hpp"

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnStartFaceSketch() {
    Refuse(tr("This build has no sketch solver (libslvs), so it cannot open sketches."));
}

void DesktopWorkspace::EditSketch(const std::string&) {
    OnStartFaceSketch();
}

void DesktopWorkspace::PlaceSketch(document::FeatureNode) {
    OnStartFaceSketch();
}

void DesktopWorkspace::StartSketch(int) {
    OnStartFaceSketch();
}

shell::HostSketchState DesktopWorkspace::SketchState() const {
    return {};
}

void DesktopWorkspace::UseSketchByTouch(bool) {}
void DesktopWorkspace::PaintSketch(QPainter&, int, int) {}
void DesktopWorkspace::TouchSketch(shell::SketchTouch, double, double) {}
void DesktopWorkspace::PanSketch(double, double) {}
void DesktopWorkspace::ZoomSketch(double, double, double) {}

bool DesktopWorkspace::RunSketchCommand(const std::string&) {
    return false;
}

bool DesktopWorkspace::SketchHasChanges() const {
    return false;
}

bool DesktopWorkspace::OnFinishSketch() {
    return true;
}

void DesktopWorkspace::OnCancelSketch() {}
void DesktopWorkspace::OnSketchEscape() {}
void DesktopWorkspace::ShowSketchCanvas(bool) {}
void DesktopWorkspace::PlaceSketchCanvas() {}
void DesktopWorkspace::FaceSketch() {}
void DesktopWorkspace::SketchUndo(bool) {}
void DesktopWorkspace::FitSketch() {}
void DesktopWorkspace::UpdateSketchButtons() {}

} // namespace spark3d::ui::desktop
