#include "spark3d/viewport/viewport_widget.hpp"
#include "handle_layer.hpp"
#include "part_window.hpp"

#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <vtkAxesActor.h>
#include <vtkCamera.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkNew.h>
#include <vtkOrientationMarkerWidget.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkScalarsToColors.h>
#include <vtkSmartPointer.h>

#include <QEasingCurve>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QRubberBand>
#include <QShowEvent>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::viewport {

namespace {

/// The window that a drag of the mouse selects with. A solid blue frame takes what is inside it,
/// and a dashed green one also what it touches.
class SelectionBox : public QWidget {
public:
    explicit SelectionBox(QWidget* parent)
        : QWidget(parent) {
        setObjectName(QStringLiteral("selectionWindow"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        SetTouching(false);
        hide();
    }

    void SetTouching(bool on) {
        if (property("touching") != QVariant(on)) {
            setProperty("touching", on); // Tests read it.
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const bool touching = property("touching").toBool();
        const QColor frame = touching ? QColor(38, 150, 70) : QColor(0, 110, 210);
        QColor fill = touching ? QColor(120, 220, 140) : QColor(120, 185, 255);
        fill.setAlpha(60);
        QPainter painter(this);
        painter.fillRect(rect(), fill);
        painter.setPen(QPen(frame, 1.0, touching ? Qt::DashLine : Qt::SolidLine));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
};

} // namespace

struct ViewportWidget::Impl {
    vtkSmartPointer<vtkGenericOpenGLRenderWindow> renderWindow;
    vtkSmartPointer<vtkRenderer> renderer;
    vtkSmartPointer<vtkScalarBarActor> scalarBar;
    vtkSmartPointer<vtkOrientationMarkerWidget> axesWidget;
    std::unique_ptr<ModelScene> scene;
    std::unique_ptr<StudyScene> study;
    bool waitsForPicture = false; // RefreshView was called since the last picture

    QPoint pressPos{};
    bool hasPress = false;
    std::optional<std::pair<std::string, kernel::Vec3>> pressedBody; // While it is dragged
    bool exploded = false;
    std::optional<kernel::Vec3> centerMark;

    MouseStyle mouseStyle = MouseStyle::Orbit;
    vtkNew<vtkInteractorStyleTrackballCamera> orbitStyle;
    std::optional<kernel::Vec3> clicked; // Where the last click met a body
    NavigationTool tool = NavigationTool::None;
    NavigationTool dragging = NavigationTool::None;
    QPointF lastPos;
    QPointF hoverPos;
    QTimer* hoverTimer = nullptr;
    QRubberBand* zoomBox = nullptr;
    SelectionBox* selectBox = nullptr; // Created with the first window
    bool windowSelect = true;
    bool windowing = false; // The user drags a window to select with
    bool bodiesDraggable = false;
    bool preselected = false; // The outline is the one of Preselect, not of the pointer
    bool clicksAdd = false;
    bool clicksAddAnything = false;
    bool clicksAddOneBody = false;
    bool reverseZoom = false;
    double pickRadius = 2.0; // In widget pixels
    std::vector<CameraState> earlierViews;
    int annotation = 0; // That the mouse holds
    std::optional<kernel::Vec3> annotationFrom;
    bool annotationsPickable = true;
    bool datumsPickable = false; // Also when annotations are not
    bool placeClicks = false; // Of SetPlaceClicks
    std::shared_ptr<const ColoredPartList> coloredParts; // Null or not empty
    bool annotationMoved = false;
    std::optional<kernel::Plane3> sectionPlane; // Of the handle
    kernel::Plane3 sectionFrom{};               // Where it was when the mouse was pressed
    SectionGrip sectionGrip = SectionGrip::None; // That the mouse holds
    int wheelRest = 0;

    QVariantAnimation* turn = nullptr; // Created with the first turn
    bool turning = false;
    CameraState turnFrom;
    CameraState turnTo;     // In the projection that the turn is shown in
    CameraState turnTarget; // In its own projection
    std::function<void()> turnDone;

    void BuildScalarBar() {
        scalarBar = vtkSmartPointer<vtkScalarBarActor>::New();
        scalarBar->SetTitle("Simulation");
        scalarBar->SetNumberOfLabels(5);
        scalarBar->SetMaximumWidthInPixels(80);
        scalarBar->VisibilityOff();
        renderer->AddViewProp(scalarBar);
    }
};

ViewportWidget::ViewportWidget(QWidget* parent)
    : QVTKOpenGLNativeWidget(parent),
      impl_(std::make_unique<Impl>()) {
    impl_->renderWindow = vtkSmartPointer<vtkGenericOpenGLRenderWindow>::New();
    setRenderWindow(impl_->renderWindow);

    impl_->renderer = vtkSmartPointer<vtkRenderer>::New();
    impl_->renderer->GradientBackgroundOn();
    impl_->renderer->SetBackground(0.93, 0.95, 0.98);
    impl_->renderer->SetBackground2(0.68, 0.76, 0.86);
    impl_->renderer->AutomaticLightCreationOn();
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
    UseDirectBlending(impl_->renderer);
#endif
    impl_->renderWindow->AddRenderer(impl_->renderer);

    if (impl_->renderWindow->GetInteractor()) {
        impl_->renderWindow->GetInteractor()->SetInteractorStyle(impl_->orbitStyle);
    }

    impl_->scene = std::make_unique<ModelScene>(impl_->renderer);
    impl_->study = std::make_unique<StudyScene>(impl_->renderer);
    impl_->BuildScalarBar();

    // Bottom-left 3D RGB Coordinate Triad Gizmo matching Autodesk Inventor (Red X, Green Y, Blue Z)
    if (impl_->renderWindow->GetInteractor()) {
        auto axes = vtkSmartPointer<vtkAxesActor>::New();
        axes->SetTotalLength(1.2, 1.2, 1.2);
        axes->AxisLabelsOn();
        impl_->axesWidget = vtkSmartPointer<vtkOrientationMarkerWidget>::New();
        impl_->axesWidget->SetOrientationMarker(axes);
        impl_->axesWidget->SetInteractor(impl_->renderWindow->GetInteractor());
        impl_->axesWidget->SetViewport(0.0, 0.0, 0.16, 0.22);
        impl_->axesWidget->SetEnabled(1);
        impl_->axesWidget->InteractiveOff();
    }

    impl_->hoverTimer = new QTimer(this);
    impl_->hoverTimer->setSingleShot(true);
    impl_->hoverTimer->setInterval(20); // Picking on every mouse event would lag on large models.
    connect(impl_->hoverTimer, &QTimer::timeout, this, [this]() {
        if (impl_->preselected) {
            return;
        }
        UpdatePickRadius();
        const QPointF at = ToFramebuffer(impl_->hoverPos);
        if (impl_->sectionPlane) {
            const SectionGrip grip = impl_->scene->PickSectionHandle(at.x(), at.y());
            if (impl_->scene->SetSectionHandleHover(grip)) {
                RefreshView();
            }
            if (grip != SectionGrip::None) {
                return;
            }
        }
        const std::string handle = impl_->scene->Handles().Pick(at.x(), at.y());
        const bool arrow = impl_->scene->Handles().SetHover(handle);
        const SelectionInfo item = handle.empty() ? impl_->scene->Pick(at.x(), at.y()) : SelectionInfo{};
        const std::string datum = (impl_->annotationsPickable || impl_->datumsPickable) && handle.empty() ? impl_->scene->PickDatum(at.x(), at.y(), item) : std::string();
        const bool other = impl_->scene->SetDatumHover(datum);
        if (impl_->scene->SetHover(datum.empty() ? item : SelectionInfo{}) || other || arrow) {
            RefreshView();
        }
    });

    setMinimumSize(320, 240);
    setFocusPolicy(Qt::StrongFocus);
}

ViewportWidget::~ViewportWidget() = default;

void ViewportWidget::SyncDocument(const document::ICommandSession& session) {
    const bool hadCamera = impl_->scene->HasCamera();
    const SceneSyncResult result = impl_->scene->Sync(CaptureBodies(session));
    const bool lostSketch = impl_->scene->SetSketches(CaptureSketches(session));
    impl_->scene->SetAnnotations(CaptureAnnotations(session));
    impl_->scene->SetDatums(document::ListDatums(session));

    // Bodies that were rebuilt lost their simulation colors.
    impl_->scalarBar->SetVisibility(impl_->scene->HasOverlay());

    RefreshView();
    if (hadCamera != impl_->scene->HasCamera()) {
        emit CameraChanged(CaptureCameraState());
    }
    if (result.selectionChanged || lostSketch) {
        emit SelectionChanged(impl_->scene->Selection());
    }
}

void ViewportWidget::ShowAnnotations(const std::vector<drawing::ModelAnnotation>& annotations, int selected) {
    impl_->scene->SetAnnotations(annotations);
    impl_->scene->SelectAnnotation(selected);
    RefreshView();
}

int ViewportWidget::AnnotationAt(double x, double y) {
    UpdatePickRadius();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->PickAnnotation(at.x(), at.y());
}

void ViewportWidget::DragAnnotation(const QPointF& to, bool done) {
    const QPointF at = ToFramebuffer(to);
    const auto place = impl_->scene->OnAnnotationPlane(impl_->annotation, at.x(), at.y());
    if (place && impl_->annotationFrom) {
        const auto& from = *impl_->annotationFrom;
        emit AnnotationDragged(impl_->annotation, {place->x - from.x, place->y - from.y, place->z - from.z}, done);
    }
}

void ViewportWidget::ShowPreview(const document::FeaturePreview& preview) {
    impl_->scene->ShowPreview(preview);
    RefreshView();
    emit PreviewShown(preview);
}

void ViewportWidget::SetFrames(const std::vector<kernel::Plane3>& frames) {
    impl_->scene->SetFrames(frames);
    RefreshView();
}

void ViewportWidget::SetSurroundings(const std::vector<kernel::Shape>& shapes) {
    impl_->scene->SetSurroundings(shapes);
    RefreshView();
}

void ViewportWidget::SetHanging(const std::vector<kernel::Shape>& shapes, const kernel::Plane3& place) {
    const bool isEmpty = !VisibleBox();
    impl_->scene->SetHanging(shapes, place);
    if (isEmpty && !shapes.empty()) {
        FitAll();
    } else {
        RefreshView();
    }
}

void ViewportWidget::MoveHanging(const kernel::Plane3& place) {
    impl_->scene->MoveHanging(place);
    RefreshView();
}

kernel::Vec3 ViewportWidget::PointAtDepthOf(const QPointF& at, const kernel::Vec3& depth) const {
    SizePicture();
    const QPointF pixel = ToFramebuffer(at);
    return impl_->scene->PointAtDepthOf(pixel.x(), pixel.y(), depth);
}

std::optional<QPointF> ViewportWidget::PixelOf(const kernel::Vec3& point) const {
    const auto at = ProjectToScreen(CaptureCameraState(), width(), height(), point);
    return at ? std::optional(QPointF(at->x, at->y)) : std::nullopt;
}

void ViewportWidget::SetBodyShifts(const std::vector<BodyShift>& shifts) {
    impl_->scene->SetBodyShifts(shifts);
    RefreshView();
    emit BodiesShifted(shifts);
}

void ViewportWidget::SetExplodedView(const std::vector<BodyShift>& shifts, bool trails) {
    impl_->exploded = !shifts.empty();
    impl_->scene->SetExplodedView(shifts, trails);
    RefreshView();
    emit ExplodedViewShown(shifts);
}

bool ViewportWidget::ShowsExplodedView() const noexcept {
    return impl_->exploded;
}

void ViewportWidget::GrabBody(double x, double y, const std::vector<std::string>& bodyIds) {
    const QPointF at = ToFramebuffer({x, y});
    impl_->pressedBody = impl_->scene->BodyPointAt(at.x(), at.y());
    if (impl_->pressedBody && std::find(bodyIds.begin(), bodyIds.end(), impl_->pressedBody->first) == bodyIds.end()) {
        impl_->pressedBody.reset();
    }
    if (impl_->pressedBody) {
        emit BodyDragStarted(impl_->pressedBody->first, impl_->pressedBody->second);
    }
}

void ViewportWidget::DragOrOrbit(double x, double y, double azimuthDegrees, double elevationDegrees) {
    if (impl_->pressedBody) {
        DragBody({x, y});
    } else {
        OrbitUpright(azimuthDegrees, elevationDegrees);
    }
}

void ViewportWidget::DropBody() {
    if (impl_->pressedBody) {
        impl_->pressedBody.reset();
        emit BodyDragFinished();
    }
}

void ViewportWidget::ClearPreview() {
    impl_->scene->ClearPreview();
    RefreshView();
    emit PreviewCleared();
}

void ViewportWidget::SetPointClouds(const std::vector<PointCloudGeometry>& clouds) {
    impl_->scene->SetPointClouds(clouds);
    RefreshView();
}

void ViewportWidget::SetColoredParts(const ColoredParts& parts) {
    const bool wasEmpty = !VisibleBox();
    impl_->scene->SetColoredParts(parts);
    impl_->coloredParts = parts.parts && !parts.parts->empty() ? parts.parts : nullptr;
    emit ColoredPartsShown(parts);
    if (wasEmpty && impl_->coloredParts) {
        FitAll();
    }
    RefreshView();
}

void ViewportWidget::ClickColoredPart(double x, double y, bool add) {
    if (impl_->coloredParts) {
        emit ColoredPartClicked(ColoredPartAt({x, y}), add);
    }
}

std::string ViewportWidget::ColoredPartAt(const QPointF& at) {
    PrepareToPick();
    const QPointF pixel = ToFramebuffer(at);
    return impl_->scene->ColoredPartAt(pixel.x(), pixel.y());
}

void ViewportWidget::SetGuides(const Guides& guides) {
    impl_->scene->SetGuides(guides);
    RefreshView();
    emit GuidesShown(guides);
}

void ViewportWidget::SetPlaceClicks(bool on) {
    impl_->placeClicks = on;
}

bool ViewportWidget::ClickPlace(double x, double y) {
    if (impl_->placeClicks) {
        emit PlaceClicked(x, y);
    }
    return impl_->placeClicks;
}

std::optional<kernel::Vec3> ViewportWidget::SurfacePoint(double x, double y) {
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    const auto hit = impl_->scene->BodyPointAt(at.x(), at.y());
    return hit ? std::optional(hit->second) : std::nullopt;
}

void ViewportWidget::SetAreas(const std::vector<AreaGeometry>& areas) {
    impl_->scene->SetAreas(areas);
    RefreshView();
}

void ViewportWidget::SetHandles(const std::vector<Handle>& handles) {
    impl_->scene->Handles().Set(impl_->mouseStyle == MouseStyle::Cad ? handles : std::vector<Handle>{});
    RefreshView();
    emit HandlesShown(handles);
}

const std::vector<Handle>& ViewportWidget::Handles() const noexcept {
    return impl_->scene->Handles().Handles();
}

std::optional<QPointF> ViewportWidget::HandlePoint(const std::string& id) const {
    const auto at = impl_->scene->Handles().MiddleOf(id);
    const double dpr = devicePixelRatioF();
    return at ? std::optional(QPointF((*at)[0] / dpr, height() - 1.0 - (*at)[1] / dpr)) : std::nullopt;
}

bool ViewportWidget::IsDraggingHandle() const noexcept {
    return !impl_->scene->Handles().Grabbed().empty();
}

void ViewportWidget::DragHandle(const QPointF& to, bool done) {
    auto& handles = impl_->scene->Handles();
    const std::string id = handles.Grabbed(); // The answer may take the arrow away.
    const QPointF at = ToFramebuffer(to);
    const double value = handles.DragTo(at.x(), at.y());
    const double pixel = handles.PixelSize(id);
    if (done) {
        handles.Release();
    }
    emit HandleDragged(id, value, pixel, done);
    if (done) {
        handles.SetHover({});
        RefreshView();
    }
}

void ViewportWidget::SetOpenSketch(const std::string& id) {
    impl_->scene->SetOpenSketch(id);
    RefreshView();
}

void ViewportWidget::SetGridPlane(const kernel::Plane3& plane) {
    impl_->scene->SetGridPlane(plane);
    RefreshView();
}

void ViewportWidget::SetSection(const std::optional<kernel::Plane3>& plane) {
    impl_->scene->SetSection(plane);
    RefreshView();
}

const std::optional<kernel::Plane3>& ViewportWidget::Section() const noexcept {
    return impl_->scene->Section();
}

void ViewportWidget::SetSectionView(const std::optional<SectionView>& view) {
    impl_->scene->SetSectionView(view);
    RefreshView();
}

const std::optional<SectionView>& ViewportWidget::CurrentSectionView() const noexcept {
    return impl_->scene->CurrentSectionView();
}

void ViewportWidget::SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns) {
    impl_->sectionPlane = plane;
    if (!plane) {
        impl_->sectionGrip = SectionGrip::None;
        impl_->wheelRest = 0;
    }
    impl_->scene->SetSectionHandle(plane, turns);
    RefreshView();
}

void ViewportWidget::DragSection(const QPointF& to, bool done) {
    const QPointF from = ToFramebuffer(impl_->pressPos);
    const QPointF at = ToFramebuffer(to);
    const auto by = impl_->scene->SectionDrag(impl_->sectionFrom, impl_->sectionGrip, {from.x(), from.y()}, {at.x(), at.y()});
    if (by) {
        emit SectionDragged(impl_->sectionGrip, *by, done);
    }
}

void ViewportWidget::SetPainting(const std::optional<Painting>& painting) {
    impl_->scene->SetPainting(painting);
    RefreshView();
}

void ViewportWidget::SetStandIn(const std::optional<StandIn>& standIn) {
    impl_->scene->SetStandIn(standIn);
    RefreshView();
    emit StandInShown(standIn);
}

void ViewportWidget::MoveStandIn(
    const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals) {
    impl_->scene->MoveStandIn(points, normals);
    RefreshView();
    emit StandInMoved(points, normals);
}

bool ViewportWidget::HasStandIn() const noexcept {
    return impl_->scene->HasStandIn();
}

bool ViewportWidget::HasPainting() const noexcept {
    return impl_->scene->HasPainting();
}

SelectionInfo ViewportWidget::PickAtPixel(int x, int y) {
    const SelectionInfo result = ItemAt(x, y, impl_->scene->CurrentSelectionFilter());
    if (impl_->mouseStyle == MouseStyle::Cad && (impl_->annotationsPickable || impl_->datumsPickable)) {
        const QPointF at = ToFramebuffer({static_cast<double>(x), static_cast<double>(y)});
        if (const std::string datum = impl_->scene->PickDatum(at.x(), at.y(), result); !datum.empty()) {
            PickDatum(datum);
            return {};
        }
    }
    NoteClick(QPointF(x, y));
    SetSelection(result);
    if (result.kind == SelectionKind::None) {
        ClickColoredPart(x, y);
    }
    return result;
}

void ViewportWidget::NoteClick(const QPointF& at) {
    const QPointF pixel = ToFramebuffer(at);
    const auto hit = impl_->scene->BodyPointAt(pixel.x(), pixel.y());
    impl_->clicked = hit ? std::optional(hit->second) : std::nullopt;
}

std::optional<kernel::Vec3> ViewportWidget::ClickedPoint() const {
    return impl_->clicked;
}

void ViewportWidget::SetPickRadius(double pixels) {
    impl_->pickRadius = pixels;
}

void ViewportWidget::UpdatePickRadius() {
    impl_->scene->SetPickRadius(impl_->pickRadius * devicePixelRatioF());
}

void ViewportWidget::SizePicture() const {
    // VTK uses bottom-left pixel origin in framebuffer pixels (handle HiDPI scaling).
    const double dpr = devicePixelRatioF();
    const int fbW = static_cast<int>(std::lround(width() * dpr));
    const int fbH = static_cast<int>(std::lround(height() * dpr));
    if (!impl_->renderWindow) {
        return;
    }
    const int* size = impl_->renderWindow->GetSize();
    // While nothing is drawn here, Qt does not tell the picture about a new size: on Android, where another view draws the
    // model, and on a computer without OpenGL.
    const bool isDrawn = isVisible() && context() && context()->isValid();
    const bool isOld = !isDrawn && (size[0] != fbW || size[1] != fbH);
    if (size[0] == 0 || size[1] == 0 || isOld) {
        impl_->renderWindow->SetSize(fbW, fbH);
    }
}

void ViewportWidget::PrepareToPick() {
    SizePicture();
    UpdatePickRadius();
}

SelectionInfo ViewportWidget::ItemAt(double x, double y, SelectionFilter filter) {
    if (height() <= 0) {
        return SelectionInfo{};
    }
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->Pick(at.x(), at.y(), filter);
}

std::vector<SelectionInfo> ViewportWidget::ItemsUnder(double x, double y, SelectionFilter filter) {
    if (height() <= 0) {
        return {};
    }
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->ItemsUnder(at.x(), at.y(), filter);
}

std::optional<kernel::Vec3> ViewportWidget::VertexPoint(const SelectionInfo& item) const {
    return impl_->scene->VertexPoint(item);
}

void ViewportWidget::Preselect(const SelectionInfo& item) {
    impl_->hoverTimer->stop();
    impl_->preselected = item.kind != SelectionKind::None;
    const bool other = impl_->scene->SetDatumHover({});
    if (impl_->scene->SetHover(item) || other) {
        RefreshView();
    }
}

const SelectionInfo& ViewportWidget::OutlinedItem() const noexcept {
    return impl_->scene->Hover();
}

void ViewportWidget::SetWindowSelect(bool on) {
    impl_->windowSelect = on;
    if (!on) {
        CancelWindow();
    }
}

bool ViewportWidget::WindowSelect() const noexcept {
    return impl_->windowSelect;
}

void ViewportWidget::SetBodiesDraggable(bool on) {
    impl_->bodiesDraggable = on;
}

bool ViewportWidget::BodiesDraggable() const noexcept {
    return impl_->bodiesDraggable;
}

bool ViewportWidget::IsSelectingWithWindow() const noexcept {
    return impl_->windowing;
}

void ViewportWidget::ShowWindow(const QPointF& to) {
    if (!impl_->selectBox) {
        impl_->selectBox = new SelectionBox(this);
    }
    if (!impl_->selectBox->isVisible()) {
        Preselect({}); // What was under the mouse at the start is not chosen.
    }
    impl_->selectBox->SetTouching(to.x() < impl_->pressPos.x());
    impl_->selectBox->setGeometry(QRectF(impl_->pressPos, to).normalized().toRect());
    impl_->selectBox->show();
    impl_->selectBox->raise();
}

void ViewportWidget::CancelWindow() {
    impl_->windowing = false;
    if (impl_->selectBox) {
        impl_->selectBox->hide();
    }
}

void ViewportWidget::SelectInWindow(const QPointF& to, bool add) {
    CancelWindow();
    if ((to.toPoint() - impl_->pressPos).manhattanLength() < 5) {
        return; // Back where it began: the user thought better of it.
    }
    PrepareToPick();
    const QPointF from = ToFramebuffer(impl_->pressPos);
    const QPointF at = ToFramebuffer(to);
    const bool touching = to.x() < impl_->pressPos.x();
    std::vector<SelectionInfo> picked =
        impl_->scene->ItemsInWindow(from.x(), from.y(), at.x(), at.y(), touching, impl_->scene->CurrentSelectionFilter());
    if (picked.empty() && impl_->coloredParts) {
        const QPointF start = impl_->pressPos;
        emit ColoredPartsInWindow(PartsInWindow(*impl_->coloredParts, CaptureCameraState(), width(), height(), {{start.x(), start.y()}, {to.x(), to.y()}, touching}, Section()), add);
    }
    if (add) {
        // What is selected already stays selected.
        std::vector<SelectionInfo> all = impl_->scene->SelectedItems();
        for (auto& item : picked) {
            if (std::find(all.begin(), all.end(), item) == all.end()) {
                all.push_back(std::move(item));
            }
        }
        picked = std::move(all);
    }
    SetSelectedItems(picked);
}

void ViewportWidget::ClickItem(const SelectionInfo& item) {
    if (impl_->clicksAdd) {
        ToggleSelection(item);
    } else {
        SetSelection(item);
    }
}

void ViewportWidget::SetChoosingPlane(bool on) {
    impl_->scene->SetChoosingPlane(on);
    impl_->scene->SetDatumHover({});
    RefreshView();
}

void ViewportWidget::SetDatumsVisible(bool on) {
    if (on != DatumsVisible()) {
        impl_->scene->SetDatumsVisible(on);
        RefreshView();
    }
}

bool ViewportWidget::DatumsVisible() const noexcept {
    return impl_->scene->DatumsVisible();
}

void ViewportWidget::SelectDatum(const std::string& id) {
    if (!id.empty()) {
        SetSelection({});
    }
    impl_->scene->SelectDatum(id);
    RefreshView();
}

void ViewportWidget::PickDatum(const std::string& id) {
    SelectDatum(id);
    emit DatumPicked(id);
}

const std::string& ViewportWidget::SelectedDatum() const noexcept {
    return impl_->scene->SelectedDatum();
}

std::string ViewportWidget::DatumAt(double x, double y, const SelectionInfo& item) {
    if (height() <= 0) {
        return {};
    }
    PrepareToPick();
    const QPointF at = ToFramebuffer({x, y});
    return impl_->scene->PickDatum(at.x(), at.y(), item);
}

bool ViewportWidget::IsDatumDrawn(const std::string& id) const {
    return impl_->scene->IsDatumDrawn(id);
}

void ViewportWidget::SetSelection(const SelectionInfo& selection) {
    impl_->scene->SelectDatum({});
    impl_->scene->SetSelection(selection);
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

void ViewportWidget::ClearSelection() {
    SetSelection(SelectionInfo{});
}

const SelectionInfo& ViewportWidget::CurrentSelection() const noexcept {
    return impl_->scene->Selection();
}

CameraState ViewportWidget::CaptureCameraState() const {
    return impl_->scene->Camera();
}

bool ViewportWidget::HasFramedCamera() const noexcept {
    return impl_->scene->HasCamera();
}

void ViewportWidget::RestoreCameraState(const CameraState& state) {
    StopTurn();
    ShowCamera(state);
}

void ViewportWidget::ShowCamera(const CameraState& state) {
    impl_->scene->SetCamera(state);
    RefreshView();
    emit CameraChanged(state);
}

void ViewportWidget::SetStandardView(StandardView view) {
    FinishTurn();
    RememberView();
    impl_->scene->SetStandardView(view);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::FitAll() {
    FinishTurn();
    RememberView();
    impl_->scene->FitAll();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::OrbitBy(double deltaAzimuthDeg, double deltaElevationDeg) {
    StopTurn();
    impl_->scene->OrbitBy(deltaAzimuthDeg, deltaElevationDeg);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::OrbitUpright(double azimuthDegrees, double elevationDegrees) {
    StopTurn();
    impl_->scene->OrbitUpright(azimuthDegrees, elevationDegrees);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::RollBy(double deltaRollDeg) {
    StopTurn();
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Roll(deltaRollDeg);
    cam->OrthogonalizeViewUp();
    impl_->renderer->ResetCameraClippingRange();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::PanBy(double deltaX, double deltaY) {
    StopTurn();
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    double fp[3]{};
    double pos[3]{};
    double up[3]{};
    cam->GetFocalPoint(fp);
    cam->GetPosition(pos);
    cam->GetViewUp(up);
    double forward[3] = {fp[0] - pos[0], fp[1] - pos[1], fp[2] - pos[2]};
    double right[3] = {
        forward[1] * up[2] - forward[2] * up[1],
        forward[2] * up[0] - forward[0] * up[2],
        forward[0] * up[1] - forward[1] * up[0],
    };
    const double rLen = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (rLen > 1.0e-9) {
        right[0] /= rLen;
        right[1] /= rLen;
        right[2] /= rLen;
    }
    const double scale = cam->GetDistance() * 0.002;
    for (int i = 0; i < 3; ++i) {
        const double d = (-deltaX * right[i] + deltaY * up[i]) * scale;
        fp[i] += d;
        pos[i] += d;
    }
    cam->SetFocalPoint(fp);
    cam->SetPosition(pos);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::ZoomBy(double factor) {
    StopTurn();
    if (factor <= 0.01) {
        return;
    }
    vtkCamera* cam = impl_->renderer->GetActiveCamera();
    if (!cam) {
        return;
    }
    cam->Dolly(factor);
    impl_->renderer->ResetCameraClippingRange();
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::ZoomAt(double x, double y, double factor) {
    StopTurn();
    const double dpr = devicePixelRatioF();
    impl_->scene->ZoomAt(x * dpr, (height() - y) * dpr, factor);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::PanByPixels(double dx, double dy) {
    StopTurn();
    const double dpr = devicePixelRatioF();
    impl_->scene->PanByPixels(dx * dpr, -dy * dpr);
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::SetHiddenBodies(const std::vector<std::string>& bodyIds) {
    impl_->scene->SetHiddenBodies(bodyIds);
    RefreshView();
}

std::vector<std::string> ViewportWidget::HiddenBodies() const {
    return impl_->scene->HiddenBodies();
}

void ViewportWidget::SetStyle(SceneStyle style) {
    impl_->scene->SetStyle(style);
    if (impl_->axesWidget) {
        impl_->axesWidget->SetEnabled(style == SceneStyle::Backdrop ? 1 : 0);
    }
    RefreshView();
}

void ViewportWidget::SetObjectVisibility(const ObjectVisibility& kinds) {
    const bool lostSketch = impl_->scene->SetObjectVisibility(kinds);
    RefreshView();
    if (lostSketch) {
        emit SelectionChanged(impl_->scene->Selection());
    }
}

const ObjectVisibility& ViewportWidget::CurrentObjectVisibility() const noexcept {
    return impl_->scene->CurrentObjectVisibility();
}

void ViewportWidget::SetGroundAndShadows(const GroundAndShadows& wanted) {
    impl_->scene->SetGroundAndShadows(wanted);
    RefreshView();
}

const GroundAndShadows& ViewportWidget::CurrentGroundAndShadows() const noexcept {
    return impl_->scene->CurrentGroundAndShadows();
}

void ViewportWidget::SetDisplayMode(DisplayMode mode) {
    if (mode == DisplayMode::Realistic) {
        EnsureSurroundings();
    }
    impl_->scene->SetDisplayMode(mode);
    RefreshView();
}

DisplayMode ViewportWidget::CurrentDisplayMode() const noexcept {
    return impl_->scene->CurrentDisplayMode();
}

void ViewportWidget::ShowSimulationOverlay(
    const std::string& bodyId,
    const std::vector<double>& pointScalars) {
    vtkScalarsToColors* colors = impl_->scene->ShowOverlay(bodyId, pointScalars);
    if (!colors) {
        return;
    }
    impl_->scalarBar->SetLookupTable(colors);
    impl_->scalarBar->VisibilityOn();
    RefreshView();
}

void ViewportWidget::ClearSimulationOverlay() {
    impl_->scene->ClearOverlay();
    impl_->scalarBar->VisibilityOff();
    RefreshView();
}

void ViewportWidget::ShowResult(const ResultSurface& surface) {
    const bool shown = impl_->study->ShowResult(surface);
    impl_->scene->SetReplacedBody(shown && !surface.keepBody ? surface.bodyId : std::string());
    RefreshView();
}

void ViewportWidget::MoveResult(const std::vector<kernel::Vec3>& points) {
    impl_->study->MoveResult(points);
    RefreshView();
}

void ViewportWidget::ClearResult() {
    if (HasResult()) {
        impl_->study->ClearResult();
        impl_->scene->SetReplacedBody({});
        RefreshView();
    }
}

bool ViewportWidget::HasResult() const noexcept {
    return impl_->study->HasResult();
}

void ViewportWidget::ShowSymbols(const std::vector<StudySymbol>& symbols, double size) {
    impl_->study->ShowSymbols(symbols, size);
    RefreshView();
}

QImage ViewportWidget::Picture() {
    const bool axes = impl_->axesWidget && impl_->axesWidget->GetEnabled() != 0;
    if (axes) {
        impl_->axesWidget->SetEnabled(0);
    }
    RefreshView();
    RenderNow();
    QImage picture = grabFramebuffer();
    if (axes) {
        impl_->axesWidget->SetEnabled(1);
    }
    RefreshView();
    return picture;
}

void ViewportWidget::EnsureSurroundings() {
    if (impl_->renderer->GetEnvironmentTexture()) {
        return;
    }
    std::array<double, 3> bottom{};
    std::array<double, 3> top{};
    impl_->renderer->GetBackground(bottom.data());
    impl_->renderer->GetBackground2(top.data());
    const bool gradient = impl_->renderer->GetGradientBackground();
    ConfigureHdriEnvironment(impl_->renderer, LightingPreset::StudioNeutral);
    impl_->renderer->SetBackground(bottom.data());
    impl_->renderer->SetBackground2(top.data());
    impl_->renderer->SetGradientBackground(gradient);
}

void ViewportWidget::SetBodyLooks(const std::vector<BodyLook>& looks) {
    impl_->scene->SetBodyLooks(looks);
    if (std::any_of(looks.begin(), looks.end(), [](const auto& look) { return !look.preset.empty() && look.preset != "default"; })) {
        EnsureSurroundings(); // Metal is black without them.
    }
    RefreshView();
    emit BodyLooksChanged(looks);
}

void ViewportWidget::SetCenterMark(const std::optional<kernel::Vec3>& at) {
    impl_->centerMark = at;
    impl_->scene->SetCenterMark(at);
    RefreshView();
    emit CenterMarked(at);
}

const std::optional<kernel::Vec3>& ViewportWidget::CenterMark() const noexcept {
    return impl_->centerMark;
}

void ViewportWidget::ApplyAppearancePreset(const std::string& presetId) {
    if (impl_->scene->ApplyAppearance(presetId)) {
        EnsureSurroundings();
        RefreshView();
    }
}

void ViewportWidget::RefreshView() {
    if (impl_->renderer) {
        impl_->renderer->ResetCameraClippingRange();
        impl_->scene->Handles().Place(devicePixelRatioF());
    }
    if (!impl_->waitsForPicture) {
        impl_->waitsForPicture = true;
        // Nothing reaches the screen before the command ends, so all its changes need only one picture.
        QMetaObject::invokeMethod(this, &ViewportWidget::RenderNow, Qt::QueuedConnection);
    }
}

void ViewportWidget::RenderNow() {
    if (!impl_->waitsForPicture) {
        return;
    }
    impl_->waitsForPicture = false;
    if (impl_->renderWindow && isVisible() && context() && context()->isValid()) {
        makeCurrent();
        impl_->renderWindow->Render();
    }
    update();
}

void ViewportWidget::SetLighting(LightingPreset preset) {
    const SceneStyle style = impl_->scene->Style();
    impl_->scene->SetStyle(SceneStyle::Backdrop); // The lighting comes with a backdrop of its own.
    ConfigureHdriEnvironment(impl_->renderer, preset);
    impl_->scene->SetStyle(style);
    RefreshView();
}

void ViewportWidget::showEvent(QShowEvent* event) {
    QVTKOpenGLNativeWidget::showEvent(event);
    // Schedule a repaint after Qt completes native OpenGL context initialization / reparenting.
    QTimer::singleShot(0, this, [this]() {
        if (impl_->renderer) {
            impl_->renderer->ResetCameraClippingRange();
        }
        update();
    });
}

QPointF ViewportWidget::ToFramebuffer(const QPointF& at) const {
    const double dpr = devicePixelRatioF();
    return {at.x() * dpr, (height() - at.y() - 1.0) * dpr};
}

void ViewportWidget::ToggleSelection(const SelectionInfo& item) {
    impl_->scene->SelectDatum({});
    if (impl_->clicksAddAnything && item.kind != SelectionKind::None) {
        auto items = impl_->scene->SelectedItems();
        if (std::erase(items, item) == 0) {
            if (impl_->clicksAddOneBody) {
                std::erase_if(items, [&item](const auto& other) { return other.bodyId != item.bodyId; });
            }
            items.push_back(item);
        }
        impl_->scene->SetSelectedItems(items);
    } else {
        impl_->scene->ToggleSelection(item);
    }
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

void ViewportWidget::SetSelectedItems(const std::vector<SelectionInfo>& items) {
    impl_->scene->SelectDatum({});
    impl_->scene->SetSelectedItems(items);
    RefreshView();
    emit SelectionChanged(impl_->scene->Selection());
}

const std::vector<SelectionInfo>& ViewportWidget::SelectedItems() const noexcept {
    return impl_->scene->SelectedItems();
}

void ViewportWidget::SetSelectionFilter(SelectionFilter filter) {
    impl_->scene->SetSelectionFilter(filter);
}

SelectionFilter ViewportWidget::CurrentSelectionFilter() const noexcept {
    return impl_->scene->CurrentSelectionFilter();
}

void ViewportWidget::SetAnnotationsPickable(bool on) {
    impl_->annotationsPickable = on;
}

void ViewportWidget::SetDatumsPickable(bool on) {
    impl_->datumsPickable = on;
}

bool ViewportWidget::DatumsPickable() const noexcept {
    return impl_->datumsPickable;
}

void ViewportWidget::SetClicksAdd(bool on, bool anything, bool oneBody) {
    impl_->clicksAdd = on;
    impl_->clicksAddAnything = on && anything;
    impl_->clicksAddOneBody = oneBody;
}

void ViewportWidget::SetMouseStyle(MouseStyle style) {
    impl_->mouseStyle = style;
    setMouseTracking(true); // VTK needs it as well.
    if (auto* interactor = impl_->renderWindow->GetInteractor()) {
        // VTK gets every mouse event, also those handled here, and would turn the view as well.
        interactor->SetInteractorStyle(style == MouseStyle::Orbit ? impl_->orbitStyle.Get() : nullptr);
    }
    if (style != MouseStyle::Cad) {
        CancelWindow();
        impl_->preselected = false;
        SetNavigationTool(NavigationTool::None);
        impl_->hoverTimer->stop();
        const bool other = impl_->scene->SetDatumHover({});
        if (impl_->scene->SetHover({}) || other) {
            RefreshView();
        }
    }
}

void ViewportWidget::SetNavigationTool(NavigationTool tool) {
    if (tool == impl_->tool) {
        return;
    }
    impl_->tool = tool;
    switch (tool) {
    case NavigationTool::None: unsetCursor(); break;
    case NavigationTool::Pan: setCursor(Qt::OpenHandCursor); break;
    case NavigationTool::Zoom: setCursor(Qt::SizeVerCursor); break;
    case NavigationTool::Orbit:
    case NavigationTool::ConstrainedOrbit: setCursor(Qt::SizeAllCursor); break;
    case NavigationTool::ZoomWindow: setCursor(Qt::CrossCursor); break;
    }
    emit NavigationToolChanged(tool);
}

NavigationTool ViewportWidget::CurrentNavigationTool() const noexcept {
    return impl_->tool;
}

void ViewportWidget::SetReverseZoom(bool on) {
    impl_->reverseZoom = on;
}

void ViewportWidget::TurnTo(const CameraState& target, bool animate, std::function<void()> done) {
    FinishTurn();
    RememberView();
    const CameraState now = CaptureCameraState();
    if (!animate || now == target) {
        RestoreCameraState(target);
        if (done) {
            done();
        }
        return;
    }
    // Two projections cannot be mixed, so such a turn is in perspective until it arrives.
    const bool perspective = !now.parallelProjection || !target.parallelProjection;
    impl_->turnFrom = WithPerspective(now, perspective);
    impl_->turnTo = WithPerspective(target, perspective);
    impl_->turnTarget = target;
    impl_->turnDone = std::move(done);
    if (!impl_->turn) {
        impl_->turn = new QVariantAnimation(this);
        impl_->turn->setStartValue(0.0);
        impl_->turn->setEndValue(1.0);
        impl_->turn->setDuration(350);
        impl_->turn->setEasingCurve(QEasingCurve::InOutCubic);
        connect(impl_->turn, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            if (impl_->turning) {
                ShowCamera(CameraBetween(impl_->turnFrom, impl_->turnTo, value.toDouble()));
            }
        });
        connect(impl_->turn, &QVariantAnimation::finished, this, &ViewportWidget::FinishTurn);
    }
    impl_->turning = true;
    impl_->turn->start();
}

bool ViewportWidget::IsTurning() const noexcept {
    return impl_->turning;
}

void ViewportWidget::StopTurn() {
    if (impl_->turning) {
        EndTurn();
    }
}

void ViewportWidget::FinishTurn() {
    if (!impl_->turning) {
        return;
    }
    const auto done = std::exchange(impl_->turnDone, {});
    EndTurn();
    ShowCamera(impl_->turnTarget);
    if (done) {
        done();
    }
}

void ViewportWidget::EndTurn() {
    impl_->turning = false;
    impl_->turn->stop();
    if (const auto done = std::exchange(impl_->turnDone, {})) {
        done();
    }
}

std::optional<kernel::BoundingBox> ViewportWidget::VisibleBox() const {
    return impl_->scene->VisibleBox();
}

std::optional<kernel::Vec3> ViewportWidget::PointInMiddle() const {
    const QPointF middle = ToFramebuffer({0.5 * width(), 0.5 * height()});
    const auto hit = impl_->scene->BodyPointAt(middle.x(), middle.y());
    return hit ? std::optional(hit->second) : std::nullopt;
}

CameraState ViewportWidget::FittedCamera(const CameraState& state) const {
    return impl_->scene->FittedCamera(state);
}

void ViewportWidget::RememberView() {
    constexpr std::size_t kMost = 50;
    const CameraState now = CaptureCameraState();
    if (!impl_->earlierViews.empty() && impl_->earlierViews.back() == now) {
        return;
    }
    impl_->earlierViews.push_back(now);
    if (impl_->earlierViews.size() > kMost) {
        impl_->earlierViews.erase(impl_->earlierViews.begin());
    }
}

void ViewportWidget::PreviousView() {
    FinishTurn();
    if (!impl_->earlierViews.empty()) {
        const CameraState state = impl_->earlierViews.back();
        impl_->earlierViews.pop_back();
        RestoreCameraState(state);
    }
}

void ViewportWidget::SetBackground(const QColor& top, const QColor& bottom) {
    impl_->renderer->SetBackground(bottom.redF(), bottom.greenF(), bottom.blueF());
    impl_->renderer->SetBackground2(top.redF(), top.greenF(), top.blueF());
    const double text = 0.5 * (top.lightnessF() + bottom.lightnessF()) > 0.5 ? 0.1 : 0.95;
    impl_->study->SetTextColor(text, text, text);
    RefreshView();
}

void ViewportWidget::Drag(NavigationTool tool, const QPointF& to) {
    const QPointF delta = to - impl_->lastPos;
    impl_->lastPos = to;
    const double dpr = devicePixelRatioF();
    switch (tool) {
    case NavigationTool::None: return;
    case NavigationTool::Pan: impl_->scene->PanByPixels(delta.x() * dpr, -delta.y() * dpr); break;
    case NavigationTool::Orbit: OrbitBy(-0.4 * delta.x(), 0.4 * delta.y()); return;
    case NavigationTool::ConstrainedOrbit: OrbitUpright(-0.4 * delta.x(), 0.4 * delta.y()); return;
    case NavigationTool::Zoom:
        impl_->scene->ZoomAt(0.5 * width() * dpr, 0.5 * height() * dpr, std::pow(1.01, delta.y()));
        break;
    case NavigationTool::ZoomWindow:
        impl_->zoomBox->setGeometry(QRectF(impl_->pressPos, to).normalized().toRect());
        return;
    }
    RefreshView();
    emit CameraChanged(CaptureCameraState());
}

void ViewportWidget::PickUnderPointer(const QPointF& at, bool add) {
    if (ClickPlace(at.x(), at.y())) {
        return;
    }
    if (!add) {
        PickAtPixel(static_cast<int>(at.x()), static_cast<int>(at.y()));
        return;
    }
    const SelectionInfo item = ItemAt(at.x(), at.y(), impl_->scene->CurrentSelectionFilter());
    NoteClick(at);
    if (item.kind == SelectionKind::None) {
        ClickColoredPart(at.x(), at.y(), true);
    }
    ToggleSelection(item);
}

void ViewportWidget::mousePressEvent(QMouseEvent* event) {
    StopTurn();
    if (impl_->mouseStyle == MouseStyle::Orbit) {
        if (event->button() == Qt::LeftButton) {
            impl_->pressPos = event->pos();
            impl_->hasPress = true;
        }
        QVTKOpenGLNativeWidget::mousePressEvent(event);
        return;
    }
    setFocus();
    impl_->hoverTimer->stop();
    impl_->pressPos = event->pos();
    impl_->lastPos = event->position();
    if (event->button() == Qt::MiddleButton) {
        impl_->dragging =
            event->modifiers().testFlag(Qt::ShiftModifier) ? NavigationTool::Orbit : NavigationTool::Pan;
    } else if (event->button() == Qt::LeftButton) {
        if (impl_->sectionPlane && impl_->tool == NavigationTool::None) {
            UpdatePickRadius();
            const QPointF at = ToFramebuffer(event->position());
            impl_->sectionGrip = impl_->scene->PickSectionHandle(at.x(), at.y());
            if (impl_->sectionGrip != SectionGrip::None) {
                impl_->sectionFrom = *impl_->sectionPlane;
                event->accept();
                return;
            }
        }
        if (const QPointF at = ToFramebuffer(event->position());
            impl_->tool == NavigationTool::None && impl_->scene->Handles().Grab(at.x(), at.y())) {
            impl_->hasPress = false;
            event->accept();
            return;
        }
        impl_->dragging = impl_->tool;
        impl_->hasPress = impl_->tool == NavigationTool::None;
        impl_->annotation = impl_->hasPress && impl_->annotationsPickable ? AnnotationAt(event->position().x(), event->position().y()) : 0;
        impl_->annotationMoved = false;
        if (impl_->annotation != 0) {
            const QPointF at = ToFramebuffer(event->position());
            impl_->annotationFrom = impl_->scene->OnAnnotationPlane(impl_->annotation, at.x(), at.y());
        }
    }
    if (impl_->dragging != NavigationTool::None) {
        RememberView();
    }
    if (impl_->dragging == NavigationTool::ZoomWindow) {
        if (!impl_->zoomBox) {
            impl_->zoomBox = new QRubberBand(QRubberBand::Rectangle, this);
        }
        impl_->zoomBox->setGeometry(QRect(impl_->pressPos, QSize()));
        impl_->zoomBox->show();
    }
    event->accept();
}

void ViewportWidget::mouseMoveEvent(QMouseEvent* event) {
    if (impl_->mouseStyle == MouseStyle::Orbit) {
        QVTKOpenGLNativeWidget::mouseMoveEvent(event);
        return;
    }
    impl_->preselected = false;
    if (impl_->sectionGrip != SectionGrip::None) {
        DragSection(event->position(), false);
    } else if (impl_->dragging != NavigationTool::None) {
        Drag(impl_->dragging, event->position());
    } else if (impl_->windowing) {
        ShowWindow(event->position());
    } else if (IsDraggingHandle()) {
        DragHandle(event->position(), false);
    } else if (impl_->annotation != 0) {
        impl_->annotationMoved = impl_->annotationMoved || (event->pos() - impl_->pressPos).manhattanLength() >= 5;
        if (impl_->annotationMoved) {
            DragAnnotation(event->position(), false);
        }
    } else if (impl_->hasPress && event->buttons() == Qt::LeftButton) {
        if (!impl_->pressedBody && (event->pos() - impl_->pressPos).manhattanLength() >= 5) {
            impl_->hasPress = false;
            const QPointF from = ToFramebuffer(impl_->pressPos);
            if (impl_->bodiesDraggable) {
                impl_->pressedBody = impl_->scene->BodyPointAt(from.x(), from.y());
            }
            if (impl_->pressedBody) {
                emit BodyDragStarted(impl_->pressedBody->first, impl_->pressedBody->second);
            } else if (impl_->windowSelect) {
                impl_->windowing = true; // Nothing else wants this drag.
                ShowWindow(event->position());
            }
        }
        DragBody(event->position());
    } else if (impl_->pressedBody) {
        DragBody(event->position());
    } else if (event->buttons() == Qt::NoButton && impl_->tool == NavigationTool::None) {
        impl_->hoverPos = event->position();
        if (!impl_->hoverTimer->isActive()) {
            impl_->hoverTimer->start();
        }
    }
    event->accept();
}

void ViewportWidget::DragBody(const QPointF& to) {
    if (impl_->pressedBody) {
        const QPointF at = ToFramebuffer(to);
        emit BodyDragged(impl_->scene->PointAtDepthOf(at.x(), at.y(), impl_->pressedBody->second));
    }
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && impl_->sectionGrip != SectionGrip::None) {
        DragSection(event->position(), true);
        impl_->sectionGrip = SectionGrip::None;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && IsDraggingHandle()) {
        DragHandle(event->position(), true);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && impl_->windowing) {
        const bool add = impl_->clicksAdd || (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
        SelectInWindow(event->position(), add);
        impl_->dragging = NavigationTool::None;
        impl_->hasPress = false;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && impl_->pressedBody) {
        DropBody();
    }
    const bool isClick = (event->pos() - impl_->pressPos).manhattanLength() < 5;
    if (impl_->mouseStyle == MouseStyle::Cad) {
        if (impl_->dragging == NavigationTool::ZoomWindow) {
            impl_->zoomBox->hide();
            const QPointF from = ToFramebuffer(impl_->pressPos);
            const QPointF to = ToFramebuffer(event->position());
            if (!isClick) {
                impl_->scene->ZoomToWindow(from.x(), from.y(), to.x(), to.y());
                RefreshView();
                emit CameraChanged(CaptureCameraState());
            }
            SetNavigationTool(NavigationTool::None);
        } else if (event->button() == Qt::LeftButton && impl_->annotation != 0) {
            if (impl_->annotationMoved) {
                DragAnnotation(event->position(), true);
            } else {
                emit AnnotationClicked(impl_->annotation);
            }
            impl_->annotation = 0;
        } else if (event->button() == Qt::LeftButton && impl_->hasPress && isClick) {
            const bool add = impl_->clicksAdd || (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
            PickUnderPointer(event->position(), add);
        }
        impl_->dragging = NavigationTool::None;
        impl_->hasPress = false;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && impl_->hasPress) {
        impl_->hasPress = false;
        // Treat small movement (< 5 px) as a CAD face/edge pick rather than orbit drag.
        if (isClick) {
            PickUnderPointer(event->position(), false);
        } else {
            emit CameraChanged(CaptureCameraState());
        }
    }
    QVTKOpenGLNativeWidget::mouseReleaseEvent(event);
}

void ViewportWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (impl_->mouseStyle == MouseStyle::Orbit) {
        QVTKOpenGLNativeWidget::mouseDoubleClickEvent(event);
    } else if (event->button() == Qt::MiddleButton) {
        FitAll();
        event->accept();
    } else if (const int id = event->button() == Qt::LeftButton && impl_->annotationsPickable ? AnnotationAt(event->position().x(), event->position().y()) : 0;
               id != 0) {
        emit AnnotationActivated(id);
        event->accept();
    } else {
        if (event->button() == Qt::LeftButton && impl_->tool == NavigationTool::None && !impl_->clicksAdd) {
            const QPointF at = ToFramebuffer(event->position());
            const bool onArrow = !impl_->scene->Handles().Pick(at.x(), at.y()).empty();
            const SelectionInfo item = onArrow ? SelectionInfo{} : ItemAt(event->position().x(), event->position().y(), CurrentSelectionFilter());
            const auto& selected = impl_->scene->SelectedItems();
            // The first click has selected the item, so this one must neither pick it again nor take it out.
            if (item.kind != SelectionKind::None && std::find(selected.begin(), selected.end(), item) != selected.end()) {
                impl_->pressPos = event->pos();
                impl_->hasPress = false;
                emit ItemActivated(item);
                event->accept();
                return;
            }
        }
        mousePressEvent(event); // Two quick clicks are two clicks.
    }
}

void ViewportWidget::wheelEvent(QWheelEvent* event) {
    StopTurn();
    if (impl_->mouseStyle == MouseStyle::Orbit) {
        QVTKOpenGLNativeWidget::wheelEvent(event);
        return;
    }
    if (impl_->sectionPlane && !event->modifiers().testFlag(Qt::ControlModifier)) {
        constexpr int kStep = 120; // Of an ordinary wheel
        impl_->wheelRest += event->angleDelta().y();
        if (const int steps = impl_->wheelRest / kStep; steps != 0) {
            impl_->wheelRest -= steps * kStep;
            emit SectionWheel(steps);
        }
        event->accept();
        return;
    }
    const double away = event->angleDelta().y() * (impl_->reverseZoom ? -1.0 : 1.0);
    const QPointF at = ToFramebuffer(event->position());
    impl_->scene->ZoomAt(at.x(), at.y(), std::pow(1.0015, away));
    RefreshView();
    emit CameraChanged(CaptureCameraState());
    event->accept();
}

void ViewportWidget::leaveEvent(QEvent* event) {
    impl_->hoverTimer->stop();
    // A list beside the view that outlines its items takes the pointer out of the view.
    if (!impl_->preselected) {
        const bool other = impl_->scene->SetDatumHover({});
        if (impl_->scene->SetHover({}) || other) {
            RefreshView();
        }
    }
    QVTKOpenGLNativeWidget::leaveEvent(event);
}

void ViewportWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && impl_->windowing) {
        CancelWindow();
        event->accept();
        return;
    }
    QVTKOpenGLNativeWidget::keyPressEvent(event);
}

bool ViewportWidget::event(QEvent* event) {
    // Esc ends the window, and not the command that a shortcut of the main window would end.
    if (event->type() == QEvent::ShortcutOverride && impl_->windowing &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        event->accept();
        return true;
    }
    return QVTKOpenGLNativeWidget::event(event);
}

} // namespace spark3d::viewport
