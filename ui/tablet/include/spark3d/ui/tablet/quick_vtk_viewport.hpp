#pragma once

#include "spark3d/ui/tablet/touch_sizes.hpp"

#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <QQuickVTKItem.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::tablet {

/// Touch-native VTK Qt Quick item used on Android (and optionally desktop tablet mode).
/// Draws the document through the same ModelScene as the desktop ViewportWidget, inside a
/// GLES/OpenGL2 Qt Quick scene graph. It takes no input itself: the gestures on top of it reach
/// the functions below through TabletBridge.
///
/// Qt Quick may destroy and recreate the VTK side at any time, for example when Android
/// suspends the app. This item therefore keeps what it needs to build the scene again.
class QuickVtkViewport : public QQuickVTKItem {
    Q_OBJECT

public:
    explicit QuickVtkViewport(QQuickItem* parent = nullptr);

    vtkUserData initializeVTK(vtkRenderWindow* renderWindow) override;

    /// Shows the bodies of the document. Call after every document change.
    void SyncDocument(const document::ICommandSession& session);
    /// The same with the bodies of `session` already captured, see viewport::PrepareForDisplay.
    void SyncDocument(const document::ICommandSession& session, std::vector<viewport::BodyGeometry> bodies);
    void SetSelectedItems(const std::vector<viewport::SelectionInfo>& items);
    void SetSection(const std::optional<kernel::Plane3>& plane);
    void SetBodyShifts(const std::vector<viewport::BodyShift>& shifts);
    void SetExplodedView(const std::vector<viewport::BodyShift>& shifts);
    /// See ModelScene::SetStandIn.
    void SetStandIn(const std::optional<viewport::StandIn>& standIn);
    void MoveStandIn(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals);
    /// See ModelScene::SetColoredParts.
    void SetColoredParts(const viewport::ColoredParts& parts);
    /// See ModelScene::SetGuides.
    void SetGuides(const viewport::Guides& guides);
    void ShowPreview(const document::FeaturePreview& preview);
    void ClearPreview();
    /// See ModelScene::SetOpenSketch.
    void SetOpenSketch(const std::string& id);
    void SelectDatum(const std::string& id);
    void RestoreCameraState(const viewport::CameraState& camera);
    void SetStandardView(viewport::StandardView view);
    void FitAll();
    void OrbitUpright(double azimuthDegrees, double elevationDegrees);

    void SetDisplayMode(viewport::DisplayMode mode);
    void ApplyAppearancePreset(const std::string& presetId);
    void SetBodyLooks(const std::vector<viewport::BodyLook>& looks);
    void SetCenterMark(const std::optional<kernel::Vec3>& at);
    void SetLighting(viewport::LightingPreset preset);
    void SetHiddenBodies(const std::vector<std::string>& bodyIds);

    /// Looks up what is at a point in item coordinates, then emits Picked.
    void PickAt(double x, double y, viewport::SelectionFilter filter, bool twice = false);
    /// How far beside a target a pick may land, in pixels of this item.
    void SetPickRadius(double pixels) { pickRadius_ = pixels; }
    /// Zooms by a factor around a point in item coordinates.
    void ZoomAt(double x, double y, double factor);
    /// Moves the model by a distance in item coordinates.
    void PanByPixels(double dx, double dy);

    /// See ViewportWidget::GrabBody. Points are in item coordinates.
    void GrabBody(double x, double y, const std::vector<std::string>& bodyIds);
    void DragOrOrbit(double x, double y, double azimuthDegrees, double elevationDegrees);
    void DropBody();

signals:
    /// Result of PickAt, with the point and `twice` as they were given. Kind None means that
    /// empty space was tapped.
    void Picked(const spark3d::viewport::SelectionInfo& item, double x, double y, bool twice);
    /// A tap found a work plane, axis or point, with what a pick finds there without it.
    void DatumPicked(const std::string& id, const spark3d::viewport::SelectionInfo& item, double x, double y);
    /// The person orbited, panned or zoomed, or the view was reset.
    void CameraMoved(const spark3d::viewport::CameraState& camera);
    /// The same as the signals of ViewportWidget.
    void BodyDragStarted(const std::string& bodyId, const spark3d::kernel::Vec3& grabbed);
    void BodyDragged(const spark3d::kernel::Vec3& to);
    void BodyDragFinished();

protected:
    bool event(QEvent* event) override;

private:
    void ReportCamera(const viewport::ModelScene& scene);
    /// Runs `change` on the scene, then reports the camera when `movesCamera` is set.
    void OnScene(std::function<void(viewport::ModelScene&)> change, bool movesCamera = false);

    std::vector<viewport::BodyGeometry> bodies_;
    std::vector<viewport::SketchGeometry> sketches_;
    std::vector<drawing::ModelAnnotation> annotations_;
    std::vector<document::Datum> datums_;
    std::string openSketch_;
    std::vector<std::string> hidden_;
    viewport::DisplayMode displayMode_ = viewport::DisplayMode::ShadedWithEdges;
    std::string appearance_;
    std::vector<viewport::BodyLook> looks_;
    std::optional<kernel::Vec3> centerMark_;
    viewport::LightingPreset lighting_ = viewport::LightingPreset::StudioNeutral;
    std::vector<viewport::SelectionInfo> items_;
    std::optional<kernel::Plane3> section_;
    std::vector<viewport::BodyShift> exploded_;
    std::optional<viewport::StandIn> standIn_;
    viewport::ColoredParts parts_;
    viewport::Guides guides_;
    std::optional<document::FeaturePreview> preview_;
    std::optional<viewport::CameraState> camera_;
    double pickRadius_ = kFingerRadius;
};

} // namespace spark3d::ui::tablet
