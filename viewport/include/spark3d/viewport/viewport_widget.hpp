#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/pbr_materials.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QVTKOpenGLNativeWidget.h>
#include <QColor>
#include <QPointF>
#include <QWidget>

#include <memory>
#include <optional>
#include <string>
#include <vector>

class QMouseEvent;
class QWheelEvent;

namespace spark3d::viewport {

/// Unified VTK + Open CASCADE TKIVtk 3D viewport widget.
/// Renders CAD B-Rep bodies (via IVtkOCC_Shape + IVtkTools_ShapeDataSource),
/// supports face/edge picking and highlighting (via IVtkTools_ShapePicker),
/// applies polygon offset to prevent Z-fighting, and shares the exact same
/// vtkRenderer for simulation result overlays.
class ViewportWidget : public QVTKOpenGLNativeWidget {
    Q_OBJECT

public:
    explicit ViewportWidget(QWidget* parent = nullptr);
    ~ViewportWidget() override;

    ViewportWidget(const ViewportWidget&) = delete;
    ViewportWidget& operator=(const ViewportWidget&) = delete;

    /// Synchronizes all visible CAD bodies from the active document session
    /// into the unified vtkRenderer without losing camera state. Bodies that did not change keep
    /// their actors and material. Emits SelectionChanged when the selected face or edge is gone.
    void SyncDocument(const document::ICommandSession& session);

    /// Draws what a command would do. See ModelScene::ShowPreview.
    void ShowPreview(const document::FeaturePreview& preview);
    void ClearPreview();

    /// Draws these annotations in place of those of the document, until the next SyncDocument, and
    /// shows one of them as selected.
    void ShowAnnotations(const std::vector<drawing::ModelAnnotation>& annotations, int selected);
    /// Whether clicks can select and drag annotations. They cannot while a command asks for faces.
    void SetAnnotationsPickable(bool on);
    /// Which annotation is under a point given in widget pixels. 0 for none.
    [[nodiscard]] int AnnotationAt(double x, double y);

    /// See ModelScene::SetSection.
    void SetSection(const std::optional<kernel::Plane3>& plane);
    [[nodiscard]] const std::optional<kernel::Plane3>& Section() const noexcept;

    /// Programmatically picks a B-Rep sub-shape at widget pixel coordinates (x, y).
    /// Used by both mouse/touch click handlers and automated smoke tests.
    SelectionInfo PickAtPixel(int x, int y);
    /// What is at a point given in widget pixels, without selecting it.
    [[nodiscard]] SelectionInfo ItemAt(double x, double y, SelectionFilter filter);
    /// How far beside an edge a pick may land, in widget pixels. Fingers need more than a mouse.
    void SetPickRadius(double pixels);
    /// Does what a click on this item does: selects it, or adds it while clicks add.
    void ClickItem(const SelectionInfo& item);

    /// Highlights a specific body/face/edge by stable ID (e.g. from Model Browser).
    void SetSelection(const SelectionInfo& selection);
    void ClearSelection();
    /// Adds an item to the selection, or takes it out again.
    void ToggleSelection(const SelectionInfo& item);
    /// Selects exactly these items, of any kinds and bodies.
    void SetSelectedItems(const std::vector<SelectionInfo>& items);
    [[nodiscard]] const std::vector<SelectionInfo>& SelectedItems() const noexcept;
    void SetSelectionFilter(SelectionFilter filter);
    [[nodiscard]] SelectionFilter CurrentSelectionFilter() const noexcept;
    /// While this is on, every click adds to the selection, as if Ctrl were held. With `anything`,
    /// the items may be of different kinds and bodies.
    void SetClicksAdd(bool on, bool anything = false);

    // --- Mouse ---
    void SetMouseStyle(MouseStyle style);
    void SetNavigationTool(NavigationTool tool);
    [[nodiscard]] NavigationTool CurrentNavigationTool() const noexcept;
    /// Rolling the wheel away from the user zooms out instead of in.
    void SetReverseZoom(bool on);
    [[nodiscard]] const SelectionInfo& CurrentSelection() const noexcept;

    // --- Camera state preservation across Desktop <-> Tablet switches ---
    [[nodiscard]] CameraState CaptureCameraState() const;
    /// True once the camera was aimed at bodies, so its state is worth keeping.
    [[nodiscard]] bool HasFramedCamera() const noexcept;
    void RestoreCameraState(const CameraState& state);
    void SetStandardView(StandardView view);
    void FitAll();
    void OrbitBy(double deltaAzimuthDeg, double deltaElevationDeg);
    void RollBy(double deltaRollDeg);
    void PanBy(double deltaX, double deltaY);
    void ZoomBy(double factor);
    void LookAt(const kernel::Vec3& center, const kernel::Vec3& normal);
    /// Goes back to where the camera was before the last change of view.
    void PreviousView();
    void SetPerspective(bool on);
    /// The colors behind the model, at the top and at the bottom of the view.
    void SetBackground(const QColor& top, const QColor& bottom);

    /// Zooms while the model stays put under a point given in widget pixels from the top left.
    void ZoomAt(double x, double y, double factor);
    /// Moves the camera so the model follows a drag of this many widget pixels.
    void PanByPixels(double dx, double dy);

    // --- Display & simulation overlay in the exact same vtkRenderer ---
    void SetDisplayMode(DisplayMode mode);
    [[nodiscard]] DisplayMode CurrentDisplayMode() const noexcept;
    /// Leaves these bodies out of the picture and out of picking.
    void SetHiddenBodies(const std::vector<std::string>& bodyIds);
    /// SceneStyle::Backdrop brings back the background from before the change.
    void SetStyle(SceneStyle style);

    /// Attaches a scalar simulation field (e.g. von Mises stress) directly onto
    /// the rendered body in the exact same vtkRenderer.
    /// Ignored unless there is exactly one scalar per tessellated point of the body.
    void ShowSimulationOverlay(const std::string& bodyId, const std::vector<double>& pointScalars);
    void ClearSimulationOverlay();

    /// Applies a named PBR material preset from GetMaterialPresets() to all bodies,
    /// including bodies added later.
    void ApplyAppearancePreset(const std::string& presetId);

    /// Renders a single frame (safe in headless/smoke test mode).
    void RefreshView();

    /// Sets the background and the surroundings that PBR materials reflect.
    void SetLighting(LightingPreset preset);

signals:
    // With the mouse style Cad, and not while clicks add to the selection:
    void AnnotationClicked(int id);
    void AnnotationActivated(int id); // By a double-click
    /// The user drags it by this distance since the mouse was pressed. `done` when they let go.
    void AnnotationDragged(int id, const spark3d::kernel::Vec3& by, bool done);
    void SelectionChanged(const spark3d::viewport::SelectionInfo& selection);
    void CameraChanged(const spark3d::viewport::CameraState& state);
    /// For views that show the same model. The preview is only valid during the call.
    void PreviewShown(const spark3d::document::FeaturePreview& preview);
    void PreviewCleared();
    void NavigationToolChanged(spark3d::viewport::NavigationTool tool);

protected:
    void showEvent(QShowEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    /// Moves the camera with a mouse drag from the last position to `to`.
    void Drag(NavigationTool tool, const QPointF& to);
    void PickUnderPointer(const QPointF& at, bool add);
    void RememberView();
    void UpdatePickRadius();
    void DragAnnotation(const QPointF& to, bool done);
    [[nodiscard]] QPointF ToFramebuffer(const QPointF& at) const;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
