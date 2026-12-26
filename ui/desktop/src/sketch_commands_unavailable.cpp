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

bool DesktopWorkspace::RunSketchCommand(const std::string&) {
    return false;
}

bool DesktopWorkspace::InsertDrawing(const QString&) {
    OnStartFaceSketch();
    return false;
}

bool DesktopWorkspace::InsertPoints(const QString& path) {
    return InsertDrawing(path);
}

bool DesktopWorkspace::InsertPicture(const QString& path) {
    return InsertDrawing(path);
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
bool DesktopWorkspace::FacesOpenSketch(const viewport::CameraState&) const {
    return false;
}
void DesktopWorkspace::SketchUndo(bool) {}
kernel::Result<double> DesktopWorkspace::EvaluateInOpenSketch(const std::string& formula) const {
    return session_.EvaluateFormula(formula);
}
void DesktopWorkspace::UseParametersInSketch() {}
void DesktopWorkspace::OnSketchSnaps() {}
std::vector<std::pair<std::string, std::string>> DesktopWorkspace::EdgesOfFaceAt(const QPointF&) const {
    return {};
}
void DesktopWorkspace::FitSketch() {}
void DesktopWorkspace::UpdateSketchButtons() {}

std::string DesktopWorkspace::ResizeSketch(document::FeatureNode&, int, double, const std::string&) {
    return tr("This build has no sketch solver (libslvs), so it cannot change sketches.").toStdString();
}

} // namespace spark3d::ui::desktop
