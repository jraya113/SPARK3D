#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/handle.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/pbr_materials.hpp"
#include "spark3d/viewport/study_scene.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QVTKOpenGLNativeWidget.h>
#include <QColor>
#include <QImage>
#include <QPointF>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QEvent;
class QKeyEvent;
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
    /// See ModelScene::SetGuides.
    void SetGuides(const Guides& guides);
    void SetPointClouds(const std::vector<PointCloudGeometry>& clouds);
    /// See ModelScene::SetColoredParts. Shows the whole of them when there is nothing else in the view.
    void SetColoredParts(const ColoredParts& parts);
    /// The box around them, also while a section leaves some out. Empty without parts.
    [[nodiscard]] const std::optional<kernel::BoundingBox>& ColoredPartsBox() const noexcept;
    /// Tells with ColoredPartClicked which part is at a point given in widget pixels.
    void ClickColoredPart(double x, double y, bool add = false);
    /// The ID of that part. Empty for none.
    [[nodiscard]] std::string ColoredPartAt(const QPointF& at);
    /// While this is on, a click sends PlaceClicked and selects nothing.
    void SetPlaceClicks(bool on);
    /// The same for a tap on another view of the model, in the pixels of this widget. False while SetPlaceClicks is off.
    bool ClickPlace(double x, double y);
    /// The point of a visible face under a place in the widget.
    [[nodiscard]] std::optional<kernel::Vec3> SurfacePoint(double x, double y);
    /// See ModelScene::SetAreas.
    void SetAreas(const std::vector<AreaGeometry>& areas);
    /// Shows these arrows, which the user drags in MouseStyle::Cad. See HandleDragged.
    void SetHandles(const std::vector<Handle>& handles);
    [[nodiscard]] const std::vector<Handle>& Handles() const noexcept;
    /// The middle of an arrow in this widget.
    [[nodiscard]] std::optional<QPointF> HandlePoint(const std::string& id) const;
    [[nodiscard]] bool IsDraggingHandle() const noexcept;
    /// See ModelScene::SetOpenSketch.
    void SetOpenSketch(const std::string& id);
    /// See ModelScene::SetGridPlane.
    void SetGridPlane(const kernel::Plane3& plane);

    /// See ModelScene::SetSurroundings.
    void SetSurroundings(const std::vector<kernel::Shape>& shapes);
    /// See ModelScene::SetHanging. Shows the whole of it when there is nothing else in the view.
    void SetHanging(const std::vector<kernel::Shape>& shapes, const kernel::Plane3& place = {});
    void MoveHanging(const kernel::Plane3& place);
    /// The place in the model that is under a point given in widget pixels, as far from the eye as `depth`.
    [[nodiscard]] kernel::Vec3 PointAtDepthOf(const QPointF& at, const kernel::Vec3& depth) const;
    /// Where a point of the model is drawn, in widget pixels. Empty when it is behind the camera.
    [[nodiscard]] std::optional<QPointF> PixelOf(const kernel::Vec3& point) const;
    /// See ModelScene::SetFrames.
    void SetFrames(const std::vector<kernel::Plane3>& frames);
    /// See ModelScene::SetBodyShifts.
    void SetBodyShifts(const std::vector<BodyShift>& shifts);
    void SetExplodedView(const std::vector<BodyShift>& shifts, bool trails = true);
    [[nodiscard]] bool ShowsExplodedView() const noexcept;

    /// A finger starts to drag at a point of the widget. When one of these bodies is there, it follows
    /// the finger, with the signals of a drag by the mouse. If not, the view turns.
    void GrabBody(double x, double y, const std::vector<std::string>& bodyIds);
    void DragOrOrbit(double x, double y, double azimuthDegrees, double elevationDegrees);
    void DropBody();

    /// Draws these annotations in place of those of the document, until the next SyncDocument, and
    /// shows one of them as selected.
    void ShowAnnotations(const std::vector<drawing::ModelAnnotation>& annotations, int selected);
    /// Whether clicks can select and drag annotations, and select planes and axes. They cannot while a
    /// command asks for faces.
    void SetAnnotationsPickable(bool on);
    /// Lets clicks pick planes and axes also while they cannot pick annotations.
    void SetDatumsPickable(bool on);
    [[nodiscard]] bool DatumsPickable() const noexcept;
    /// Which annotation is under a point given in widget pixels. 0 for none.
    [[nodiscard]] int AnnotationAt(double x, double y);

    /// Asks the user for a plane or a flat face: draws every plane, and clicks pick only planes and
    /// faces. The caller sets the selection filter.
    void SetChoosingPlane(bool on);
    /// See ModelScene::SetDatumsVisible.
    void SetDatumsVisible(bool on);
    [[nodiscard]] bool DatumsVisible() const noexcept;
    /// Selects a plane, axis or point of the origin or a work plane, and nothing else. An empty ID
    /// only takes that selection back.
    void SelectDatum(const std::string& id);
    /// The same, and tells about it like a click.
    void PickDatum(const std::string& id);
    [[nodiscard]] const std::string& SelectedDatum() const noexcept;
    [[nodiscard]] bool IsDatumDrawn(const std::string& id) const;
    /// The plane, axis or point at a place in widget pixels, where ItemAt found `item`. Empty for none.
    [[nodiscard]] std::string DatumAt(double x, double y, const SelectionInfo& item);

    /// See ModelScene::SetSection.
    void SetSection(const std::optional<kernel::Plane3>& plane);
    [[nodiscard]] const std::optional<kernel::Plane3>& Section() const noexcept;

    /// See ModelScene::SetSectionView.
    void SetSectionView(const std::optional<SectionView>& view);
    [[nodiscard]] const std::optional<SectionView>& CurrentSectionView() const noexcept;
    /// Draws a plane with an arrow to move it, or with knobs to turn it. SectionDragged tells what the
    /// user does with them, and SectionWheel when they roll the wheel. Empty takes them away.
    void SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns = false);

    /// See ModelScene::SetPainting.
    void SetPainting(const std::optional<Painting>& painting);
    /// See ModelScene::SetStandIn.
    void SetStandIn(const std::optional<StandIn>& standIn);
    void MoveStandIn(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals);
    [[nodiscard]] bool HasStandIn() const noexcept;
    [[nodiscard]] bool HasPainting() const noexcept;

    /// Programmatically picks a B-Rep sub-shape at widget pixel coordinates (x, y).
    /// Used by both mouse/touch click handlers and automated smoke tests.
    SelectionInfo PickAtPixel(int x, int y);
    /// What is at a point given in widget pixels, without selecting it.
    /// Where the last click that selects met a body. It is known when SelectionChanged is emitted.
    [[nodiscard]] std::optional<kernel::Vec3> ClickedPoint() const;
    [[nodiscard]] SelectionInfo ItemAt(double x, double y, SelectionFilter filter);
    /// Everything under a point given in widget pixels, through the whole model and the nearest
    /// first, for a list to choose from. See ModelScene::ItemsUnder.
    [[nodiscard]] std::vector<SelectionInfo> ItemsUnder(double x, double y, SelectionFilter filter);
    /// Where a corner point of a body is drawn. See ModelScene::VertexPoint.
    [[nodiscard]] std::optional<kernel::Vec3> VertexPoint(const SelectionInfo& item) const;
    /// Outlines an item as if the pointer were on it. The outline stays until the mouse moves in the
    /// view or this is called with no item.
    void Preselect(const SelectionInfo& item);
    /// The item that is outlined, under the pointer or by Preselect.
    [[nodiscard]] const SelectionInfo& OutlinedItem() const noexcept;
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
    /// the items may be of different kinds and bodies, or of one body with `oneBody`.
    void SetClicksAdd(bool on, bool anything = false, bool oneBody = false);
    /// Whether dragging the left button over the view selects with a window, in MouseStyle::Cad. To
    /// the right it takes what is inside the window, and to the left also what the window touches.
    /// Without Ctrl or Shift it replaces the selection. It is on at first. Off when one item is asked for.
    void SetWindowSelect(bool on);
    [[nodiscard]] bool WindowSelect() const noexcept;
    /// Whether a drag of the left button that starts on a body moves that body, with the signals
    /// below, in place of a window. It is off at first. An assembly turns it on.
    void SetBodiesDraggable(bool on);
    [[nodiscard]] bool BodiesDraggable() const noexcept;
    /// True while the user drags a window to select with. Esc ends it.
    [[nodiscard]] bool IsSelectingWithWindow() const noexcept;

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
    /// Turns around the vertical axis and never tips over.
    void OrbitUpright(double azimuthDegrees, double elevationDegrees);
    void RollBy(double deltaRollDeg);
    void PanBy(double deltaX, double deltaY);
    void ZoomBy(double factor);
    /// Goes back to where the camera was before the last change of view.
    void PreviousView();
    /// Keeps the current view for PreviousView, before something moves it step by step.
    void RememberView();

    // --- Smooth turns ---
    /// Moves the camera to `target`, in a short smooth turn or at once. CameraChanged is sent for
    /// every step. `done` runs when the camera has arrived, or when the turn was cut short.
    void TurnTo(const CameraState& target, bool animate, std::function<void()> done = {});
    [[nodiscard]] bool IsTurning() const noexcept;
    /// Leaves the camera where the turn has brought it. Moving the view by hand does this too.
    void StopTurn();
    /// Goes to the end of the turn at once.
    void FinishTurn();
    /// This camera, moved so that the whole model fits in the view. Does not change the view.
    [[nodiscard]] CameraState FittedCamera(const CameraState& state) const;
    /// The box around everything that FitAll shows. Empty when there is nothing.
    [[nodiscard]] std::optional<kernel::BoundingBox> VisibleBox() const;
    /// The place on the model that is seen in the middle of the view.
    [[nodiscard]] std::optional<kernel::Vec3> PointInMiddle() const;
    /// The colors behind the model, at the top and at the bottom of the view.
    void SetBackground(const QColor& top, const QColor& bottom);
    /// The colors of sketches, planes and axes, which have to stand out from the background.
    void SetInks(const SceneInks& inks);

    /// Zooms while the model stays put under a point given in widget pixels from the top left.
    void ZoomAt(double x, double y, double factor);
    /// Moves the camera so the model follows a drag of this many widget pixels.
    void PanByPixels(double dx, double dy);

    // --- Display & simulation overlay in the exact same vtkRenderer ---
    void SetDisplayMode(DisplayMode mode);
    [[nodiscard]] DisplayMode CurrentDisplayMode() const noexcept;
    /// Leaves these bodies out of the picture and out of picking.
    void SetHiddenBodies(const std::vector<std::string>& bodyIds);
    [[nodiscard]] std::vector<std::string> HiddenBodies() const; // In alphabetical order
    /// See ModelScene::SetObjectVisibility and ModelScene::SetGroundAndShadows.
    void SetObjectVisibility(const ObjectVisibility& kinds);
    [[nodiscard]] const ObjectVisibility& CurrentObjectVisibility() const noexcept;
    void SetGroundAndShadows(const GroundAndShadows& wanted);
    [[nodiscard]] const GroundAndShadows& CurrentGroundAndShadows() const noexcept;
    /// SceneStyle::Backdrop brings back the background from before the change.
    void SetStyle(SceneStyle style);

    /// Attaches a scalar simulation field (e.g. von Mises stress) directly onto
    /// the rendered body in the exact same vtkRenderer.
    /// Ignored unless there is exactly one scalar per tessellated point of the body.
    void ShowSimulationOverlay(const std::string& bodyId, const std::vector<double>& pointScalars);
    void ClearSimulationOverlay();

    /// Draws a simulation result in place of its body. See StudyScene.
    void ShowResult(const ResultSurface& surface);
    void MoveResult(const std::vector<kernel::Vec3>& points);
    void ClearResult();
    [[nodiscard]] bool HasResult() const noexcept;
    /// Draws loads and supports on the model. `size` is the length of an arrow in mm.
    void ShowSymbols(const std::vector<StudySymbol>& symbols, double size);
    /// The picture without the coordinate axes in the corner, for example for a report.
    [[nodiscard]] QImage Picture();

    /// Applies a named PBR material preset from GetMaterialPresets() to all bodies,
    /// including bodies added later.
    void ApplyAppearancePreset(const std::string& presetId);
    /// See ModelScene::SetBodyLooks.
    void SetBodyLooks(const std::vector<BodyLook>& looks);
    /// See ModelScene::SetCenterMark.
    void SetCenterMark(const std::optional<kernel::Vec3>& at);
    [[nodiscard]] const std::optional<kernel::Vec3>& CenterMark() const noexcept;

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
    /// A double-click on an item, whose first click has selected it. Not while clicks add to the selection.
    void ItemActivated(const spark3d::viewport::SelectionInfo& item);
    /// A click picked a plane, axis or point of the origin or a work plane. The other selection is
    /// empty then.
    void DatumPicked(const std::string& id);
    void CameraChanged(const spark3d::viewport::CameraState& state);
    /// For views that show the same model. The preview is only valid during the call.
    void PreviewShown(const spark3d::document::FeaturePreview& preview);
    void PreviewCleared();
    void BodiesShifted(const std::vector<spark3d::viewport::BodyShift>& shifts);
    void StandInShown(const std::optional<spark3d::viewport::StandIn>& standIn);
    void StandInMoved(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals);
    void ExplodedViewShown(const std::vector<spark3d::viewport::BodyShift>& shifts);
    /// How far the user has dragged a part of the section handle since they pressed the mouse: mm along
    /// the normal of the plane, or degrees. `done` when they let go.
    void SectionDragged(spark3d::viewport::SectionGrip grip, double by, bool done);
    /// The wheel was rolled by this many steps while a section handle is shown.
    void SectionWheel(int steps);
    void BodyLooksChanged(const std::vector<spark3d::viewport::BodyLook>& looks);
    void CenterMarked(const std::optional<spark3d::kernel::Vec3>& at);
    void PlaceClicked(double x, double y);
    /// A click met no body. The ID is empty when it met no part either. `add` keeps the parts that are selected.
    void ColoredPartClicked(const std::string& id, bool add);
    /// The user dragged a window that holds no bodies.
    void ColoredPartsInWindow(const std::vector<std::string>& ids, bool add);
    void ColoredPartsShown(const spark3d::viewport::ColoredParts& parts);
    /// The plane of the section view has changed. Empty when nothing is cut any more.
    void SectionShown(const std::optional<spark3d::kernel::Plane3>& plane);
    void GuidesShown(const spark3d::viewport::Guides& guides);
    /// Every arrow of SetHandles, also when this view does not show them itself. For views that show the same model.
    void HandlesShown(const std::vector<spark3d::viewport::Handle>& handles);
    /// The user drags an arrow. `pixel` is the size of a pixel there, in the unit of `value`.
    void HandleDragged(const std::string& id, double value, double pixel, bool done);
    void NavigationToolChanged(spark3d::viewport::NavigationTool tool);
    /// The left button drags a body, in MouseStyle::Cad and with SetBodiesDraggable: first where it was
    /// grabbed, then where the pointer is, as far from the eye as that point.
    void BodyDragStarted(const std::string& bodyId, const spark3d::kernel::Vec3& grabbed);
    void BodyDragged(const spark3d::kernel::Vec3& to);
    void BodyDragFinished();

protected:
    void showEvent(QShowEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;

private:
    /// Draws the picture that RefreshView asked for, if it was not drawn yet.
    void RenderNow();
    /// Moves the camera with a mouse drag from the last position to `to`.
    void Drag(NavigationTool tool, const QPointF& to);
    void DragBody(const QPointF& to);
    void NoteClick(const QPointF& at);
    void PickUnderPointer(const QPointF& at, bool add);
    void ShowWindow(const QPointF& to);
    void SelectInWindow(const QPointF& to, bool add);
    void CancelWindow();
    void PrepareToPick();
    /// Gives a view that was not drawn yet its size, so that pixels have places in the model.
    void SizePicture() const;
    void EndTurn();
    void ShowCamera(const CameraState& state);
    void UpdatePickRadius();
    void DragSection(const QPointF& to, bool done);
    /// The surroundings that materials reflect. Without them metal is black.
    void EnsureSurroundings();
    void DragHandle(const QPointF& to, bool done);
    void DragAnnotation(const QPointF& to, bool done);
    [[nodiscard]] QPointF ToFramebuffer(const QPointF& at) const;

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
