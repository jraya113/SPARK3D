#pragma once

// What the files of the 3D view share.

#include "handle_layer.hpp"
#include "section_handle.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkNew.h>
#include <vtkOrientationMarkerWidget.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkSmartPointer.h>

#include <QColor>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QRubberBand>
#include <QTimer>
#include <QVariant>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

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
    std::optional<kernel::BoundingBox> coloredBox; // Around them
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

} // namespace spark3d::viewport
