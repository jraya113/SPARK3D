#include "spark3d/viewport/compare_view.hpp"

#include <vtkCamera.h>
#include <vtkCommand.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkInteractorStyleTrackballCamera.h>
#include <vtkNew.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>

#include <QColor>

#include <algorithm>
#include <array>
#include <vector>

namespace spark3d::viewport {

struct CompareView::Impl {
    struct Pane {
        vtkNew<vtkRenderer> renderer;
        std::unique_ptr<StudyScene> scene;
    };
    vtkNew<vtkGenericOpenGLRenderWindow> window;
    vtkNew<vtkInteractorStyleTrackballCamera> style;
    vtkNew<vtkCamera> camera; // Of all panes
    std::vector<std::unique_ptr<Pane>> panes;

    /// Of all results. The first value is larger than the second one when there is none.
    [[nodiscard]] std::array<double, 6> Bounds() const {
        std::array<double, 6> all{1.0, -1.0, 1.0, -1.0, 1.0, -1.0};
        for (const auto& pane : panes) {
            if (!pane->scene->HasResult()) {
                continue;
            }
            std::array<double, 6> own{};
            pane->renderer->ComputeVisiblePropBounds(own.data());
            const bool first = all[0] > all[1];
            for (std::size_t i = 0; i < 6; i += 2) {
                all[i] = first ? own[i] : std::min(all[i], own[i]);
                all[i + 1] = first ? own[i + 1] : std::max(all[i + 1], own[i + 1]);
            }
        }
        return all;
    }
    /// The camera must see as deep as the deepest pane needs.
    void FitDepth() {
        if (const auto all = Bounds(); all[0] <= all[1]) {
            panes.front()->renderer->ResetCameraClippingRange(all.data());
        }
    }
};

CompareView::CompareView(int panes, QWidget* parent)
    : QVTKOpenGLNativeWidget(parent),
      impl_(std::make_unique<Impl>()) {
    setRenderWindow(impl_->window);
    if (auto* interactor = impl_->window->GetInteractor()) {
        impl_->style->AutoAdjustCameraClippingRangeOff(); // It would only look at the pane under the mouse.
        interactor->SetInteractorStyle(impl_->style);
    }
    impl_->window->AddObserver(vtkCommand::StartEvent, impl_.get(), &Impl::FitDepth);
    for (int i = 0; i < panes; ++i) {
        auto pane = std::make_unique<Impl::Pane>();
        pane->renderer->SetViewport(static_cast<double>(i) / panes, 0.0, static_cast<double>(i + 1) / panes, 1.0);
        pane->renderer->SetActiveCamera(impl_->camera);
        pane->renderer->GradientBackgroundOn();
        impl_->window->AddRenderer(pane->renderer);
        pane->scene = std::make_unique<StudyScene>(pane->renderer);
        pane->scene->SetScalePlace(0.04, 0.2);
        impl_->panes.push_back(std::move(pane));
    }
}

CompareView::~CompareView() {
    impl_->window->RemoveObservers(vtkCommand::StartEvent);
}

int CompareView::Panes() const {
    return static_cast<int>(impl_->panes.size());
}

bool CompareView::ShowResult(int pane, const ResultSurface& surface) {
    const bool shown = impl_->panes.at(static_cast<std::size_t>(pane))->scene->ShowResult(surface);
    Refresh();
    return shown;
}

void CompareView::ClearResult(int pane) {
    impl_->panes.at(static_cast<std::size_t>(pane))->scene->ClearResult();
    Refresh();
}

bool CompareView::HasResult(int pane) const {
    return impl_->panes.at(static_cast<std::size_t>(pane))->scene->HasResult();
}

void CompareView::FitAll() {
    const auto all = impl_->Bounds();
    if (all[0] > all[1]) {
        return;
    }
    impl_->camera->SetFocalPoint(0.0, 0.0, 0.0);
    impl_->camera->SetPosition(1.0, -1.4, 1.0);
    impl_->camera->SetViewUp(0.0, 0.0, 1.0);
    impl_->panes.front()->renderer->ResetCamera(all.data());
    Refresh();
}

void CompareView::SetBackground(const QColor& top, const QColor& bottom) {
    const double text = bottom.lightnessF() < 0.5 ? 0.92 : 0.1;
    for (const auto& pane : impl_->panes) {
        pane->renderer->SetBackground(bottom.redF(), bottom.greenF(), bottom.blueF());
        pane->renderer->SetBackground2(top.redF(), top.greenF(), top.blueF());
        pane->scene->SetTextColor(text, text, text);
    }
    Refresh();
}

void CompareView::Refresh() {
    if (isVisible()) {
        impl_->window->Render();
    }
    update();
}

} // namespace spark3d::viewport
