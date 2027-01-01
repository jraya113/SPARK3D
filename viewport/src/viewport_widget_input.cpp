// The mouse and the keyboard in the 3D view.
#include "spark3d/viewport/viewport_widget.hpp"

#include "viewport_widget_parts.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QRubberBand>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace spark3d::viewport {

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
