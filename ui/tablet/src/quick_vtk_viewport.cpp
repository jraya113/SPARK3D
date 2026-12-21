#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"

#include <vtkCamera.h>
#include <vtkInteractorStyleMultiTouchCamera.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

namespace spark3d::ui::tablet {

namespace {

struct QuickVtkState : public vtkObject {
    static QuickVtkState* New() {
        auto* obj = new QuickVtkState;
        obj->InitializeObjectBase();
        return obj;
    }
    vtkSmartPointer<vtkRenderer> renderer;
};

} // namespace

QuickVtkViewport::QuickVtkViewport(QQuickItem* parent)
    : QQuickVTKItem(parent) {
    setAcceptTouchEvents(true);
    setAcceptedMouseButtons(Qt::AllButtons);
}

QQuickVTKItem::vtkUserData QuickVtkViewport::initializeVTK(vtkRenderWindow* renderWindow) {
    vtkMapper::SetResolveCoincidentTopologyToPolygonOffset();
    vtkMapper::SetResolveCoincidentTopologyPolygonOffsetParameters(1.0, 1.0);
    vtkMapper::SetResolveCoincidentTopologyLineOffsetParameters(-1.5, -1.5);

    auto state = vtkSmartPointer<QuickVtkState>::New();
    state->renderer = vtkSmartPointer<vtkRenderer>::New();
    state->renderer->GradientBackgroundOn();
    state->renderer->SetBackground(0.88, 0.91, 0.95);
    state->renderer->SetBackground2(0.54, 0.63, 0.74);
    renderWindow->AddRenderer(state->renderer);

    // Native multi-touch interaction: pinch-to-zoom, two-finger pan, one-finger orbit.
    if (vtkRenderWindowInteractor* iren = renderWindow->GetInteractor()) {
        vtkNew<vtkInteractorStyleMultiTouchCamera> multiTouch;
        iren->SetInteractorStyle(multiTouch);
    }

    return state;
}

void QuickVtkViewport::resetIsometricCamera() {
    dispatch_async([](vtkRenderWindow*, vtkUserData userData) {
        auto* state = static_cast<QuickVtkState*>(userData.Get());
        if (!state || !state->renderer) {
            return;
        }
        vtkCamera* cam = state->renderer->GetActiveCamera();
        cam->SetFocalPoint(0.0, 0.0, 0.0);
        cam->SetPosition(1.0, -1.0, 0.8);
        cam->SetViewUp(0.0, 0.0, 1.0);
        state->renderer->ResetCamera();
    });
}

void QuickVtkViewport::clearScene() {
    dispatch_async([](vtkRenderWindow*, vtkUserData userData) {
        auto* state = static_cast<QuickVtkState*>(userData.Get());
        if (state && state->renderer) {
            state->renderer->RemoveAllViewProps();
        }
    });
}

} // namespace spark3d::ui::tablet
