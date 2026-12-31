#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "building_controller.hpp"
#include "move_tool.hpp"
#include "parameter_dialog.hpp"
#include "relation_marks.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"
#include "spark3d/ui/help/manual_window.hpp"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QMenu>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using viewport::CameraState;

namespace {

Vec3 ToVec(const std::array<double, 3>& a) {
    return {a[0], a[1], a[2]};
}

struct ProjectionEntry {
    Projection projection;
    const char* button;
    const char* label;
};
constexpr ProjectionEntry kProjections[] = {
    {Projection::Orthographic, "orthographicButton", QT_TRANSLATE_NOOP("DesktopWorkspace", "Orthographic")},
    {Projection::Perspective, "perspectiveButton", QT_TRANSLATE_NOOP("DesktopWorkspace", "Perspective")},
    {Projection::PerspectiveOrthoFaces, "perspectiveOrthoFacesButton",
     QT_TRANSLATE_NOOP("DesktopWorkspace", "Perspective with Ortho Faces")},
};

} // namespace

void DesktopWorkspace::BuildViewCube() {
    viewCube_ = new ViewCubeWidget(viewportHost_);
    viewCube_->setObjectName(QStringLiteral("viewCube"));
    viewOptions_ = LoadViewOptions();
    documentView_ = NewDocumentView(viewOptions_);
    savedDocumentView_ = documentView_;
    viewCube_->SetOptions(viewOptions_);
    viewCube_->SetDocumentView(documentView_);
    connect(viewCube_, &ViewCubeWidget::ViewRequested, this, &DesktopWorkspace::LookFrom);
    connect(viewCube_, &ViewCubeWidget::HomeRequested, this, [this]() { GoHome(viewOptions_.animate); });
    connect(viewCube_, &ViewCubeWidget::RollRequested, this, &DesktopWorkspace::RollView);
    connect(viewCube_, &ViewCubeWidget::DragStarted, this, [this]() {
        if (viewport_) {
            viewport_->StopTurn();
            viewport_->RememberView();
            dragCenter_ = TurnCenter(viewport_->CaptureCameraState());
        }
    });
    connect(viewCube_, &ViewCubeWidget::Dragged, this, [this](double right, double down) {
        if (viewport_) {
            const CameraState camera = viewport_->CaptureCameraState();
            const auto axes = viewport::AxesOf(camera);
            const CameraState turned = viewport::OrbitedCamera(camera, dragCenter_, axes.up, -right);
            viewport_->RestoreCameraState(viewport::OrbitedCamera(turned, dragCenter_, axes.right, -down));
        }
    });
    connect(viewCube_, &ViewCubeWidget::CompassDragged, this, [this](double right) {
        if (viewport_) {
            const CameraState camera = viewport_->CaptureCameraState();
            viewport_->RestoreCameraState(
                viewport::OrbitedCamera(camera, dragCenter_, documentView_.frame.up, -right));
        }
    });
    connect(viewCube_, &ViewCubeWidget::DragFinished, this, &DesktopWorkspace::SnapView);
    connect(viewCube_, &ViewCubeWidget::MenuRequested, this, &DesktopWorkspace::ShowViewCubeMenu);
}

void DesktopWorkspace::ShowViewCube() {
    viewCube_->setVisible(viewOptions_.showCube && !drawingShown_ && !renderShown_ && !pdmShown_);
    PositionOverlays();
}

void DesktopWorkspace::ChangeViewOptions(const ViewOptions& options) {
    viewOptions_ = options;
    SaveViewOptions(options);
    viewCube_->SetOptions(options);
    ShowViewCube();
    UpdateViewButtons();
}

void DesktopWorkspace::ChangeDocumentView(const DocumentView& view) {
    documentView_ = view;
    viewCube_->SetDocumentView(view);
    if (activeDocTab_) {
        UpdateDocumentTitle(); // Not while the window is being built
    }
}

void DesktopWorkspace::UpdateViewButtons() {
    for (const auto& entry : kProjections) {
        if (auto* button = findChild<QToolButton*>(QLatin1String(entry.button))) {
            button->setChecked(entry.projection == viewOptions_.projection);
        }
    }
    if (auto* button = findChild<QToolButton*>(QStringLiteral("viewCubeButton"))) {
        button->setChecked(viewOptions_.showCube);
    }
}

// --- Projection ---

CameraState DesktopWorkspace::InProjection(const CameraState& camera) const {
    if (viewport_ && viewport_->parentWidget() != viewportHost_) {
        return camera; // The tablet does not change the projection while the view turns.
    }
    // In perspective, what lies in front of an open sketch would not line up with it.
    const auto* building = BuildingController::Of(*this); // Null while the window is being built
    const bool flat = viewOptions_.projection == Projection::Orthographic || FacesOpenSketch(camera) || (building && building->IsPlanShown()) ||
                      (viewOptions_.projection == Projection::PerspectiveOrthoFaces &&
                       !viewport::FaceInView(camera, documentView_.frame).IsNone());
    return viewport::WithPerspective(camera, !flat);
}

void DesktopWorkspace::SetProjection(Projection projection) {
    auto options = viewOptions_;
    options.projection = projection;
    ChangeViewOptions(options);
    if (viewport_) {
        viewport_->FinishTurn();
        viewport_->RestoreCameraState(InProjection(viewport_->CaptureCameraState()));
    }
}

void DesktopWorkspace::OnCameraChanged(const CameraState& camera) {
    viewCube_->SetCameraState(camera);
    if (viewport_ && viewport_->parentWidget() == viewportHost_) {
        moveTool_->PlaceRing();
        relationMarks_->Place();
    }
    if (!viewport_ || viewport_->IsTurning() || viewport_->parentWidget() != viewportHost_) {
        return;
    }
    // Turning by hand leaves or reaches a side of the cube, and an earlier view may come back in
    // another projection. This sends the signal once more, and then the projection is right.
    if (const CameraState right = InProjection(camera); right.parallelProjection != camera.parallelProjection) {
        viewport_->RestoreCameraState(right);
    }
}

// --- Turning the view ---

std::optional<DesktopWorkspace::ViewCenter> DesktopWorkspace::CenterOfSelection() const {
    std::optional<kernel::BoundingBox> all;
    const auto add = [&all](const kernel::BoundingBox& box) {
        if (!all) {
            all = box;
            return;
        }
        all->min = {std::min(all->min.x, box.min.x), std::min(all->min.y, box.min.y), std::min(all->min.z, box.min.z)};
        all->max = {std::max(all->max.x, box.max.x), std::max(all->max.y, box.max.y), std::max(all->max.z, box.max.z)};
    };
    for (const auto& item : selectedItems_) {
        if (item.kind == viewport::SelectionKind::Face) {
            for (const auto& face : session_.ListFaces(item.bodyId)) {
                if (face.id == item.subId) {
                    add(face.info.bounds);
                }
            }
        } else if (item.kind == viewport::SelectionKind::Edge) {
            for (const auto& edge : session_.ListEdges(item.bodyId)) {
                if (edge.id == item.subId) {
                    add(edge.info.bounds);
                }
            }
        } else if (item.kind == viewport::SelectionKind::Body) {
            for (const auto& body : session_.ListBodies()) {
                if (body.id == item.bodyId) {
                    add(body.bounds);
                }
            }
        }
    }
    if (!all) {
        return std::nullopt;
    }
    return ViewCenter{{0.5 * (all->min.x + all->max.x), 0.5 * (all->min.y + all->max.y), 0.5 * (all->min.z + all->max.z)},
                      0.5 * std::hypot(all->SizeX(), all->SizeY(), all->SizeZ())};
}

Vec3 DesktopWorkspace::TurnCenter(const CameraState& camera) const {
    if (viewLock_) {
        return viewLock_->at;
    }
    const auto selected = CenterOfSelection();
    return selected ? selected->at : ToVec(camera.focalPoint);
}

void DesktopWorkspace::LookFrom(const Vec3& direction) {
    if (!viewport_) {
        return;
    }
    viewport_->FinishTurn();
    const CameraState camera = viewport_->CaptureCameraState();
    const Vec3 up = viewport::UpAfterTurn(camera, direction, documentView_.frame, viewOptions_.upright);
    CameraState target;
    if (viewLock_) {
        target = viewport::FacingCamera(camera, viewLock_->at, direction, up);
        if (viewOptions_.fit) {
            target = viewport::FramingCamera(target, viewLock_->radius);
        }
    } else if (viewOptions_.fit) {
        target = viewport_->FittedCamera(viewport::FacingCamera(camera, ToVec(camera.focalPoint), direction, up));
    } else {
        target = viewport::TurnedCamera(camera, TurnCenter(camera), direction, up);
    }
    viewport_->TurnTo(InProjection(target), viewOptions_.animate);
}

void DesktopWorkspace::LookStraightAt(const Vec3& center, const Vec3& normal) {
    if (!viewport_) {
        return;
    }
    viewport_->FinishTurn();
    const CameraState camera = viewport_->CaptureCameraState();
    const Vec3 up = viewport::UpAfterTurn(camera, normal, documentView_.frame, true);
    viewport_->TurnTo(InProjection(viewport::FacingCamera(camera, center, normal, up)), viewOptions_.animate);
}

void DesktopWorkspace::RollView(bool clockwise) {
    if (!viewport_) {
        return;
    }
    viewport_->FinishTurn();
    const CameraState camera = viewport_->CaptureCameraState();
    const Vec3 right = viewport::AxesOf(camera).right;
    const double sign = clockwise ? -1.0 : 1.0; // What was at the left goes up.
    viewport_->TurnTo(viewport::FacingCamera(camera, ToVec(camera.focalPoint), viewport::DirectionToCamera(camera),
                                             {sign * right.x, sign * right.y, sign * right.z}),
                      viewOptions_.animate);
}

void DesktopWorkspace::SnapView() {
    constexpr double kClose = 12.0 * std::numbers::pi / 180.0;
    if (!viewport_ || !viewOptions_.snap) {
        return;
    }
    const CameraState camera = viewport_->CaptureCameraState();
    const auto nearest = viewport::FindNearestZone(viewport::DirectionToCamera(camera), documentView_.frame);
    if (nearest.angle > kClose) {
        return;
    }
    const Vec3 direction = viewport::DirectionOf(nearest.zone, documentView_.frame);
    const Vec3 up = viewport::UpAfterTurn(camera, direction, documentView_.frame, false);
    const CameraState target = viewport::TurnedCamera(camera, dragCenter_, direction, up);
    const Vec3 before = viewport::AxesOf(camera).up;
    const Vec3 after = viewport::AxesOf(target).up;
    if (before.x * after.x + before.y * after.y + before.z * after.z > std::cos(1.5 * kClose)) {
        viewport_->TurnTo(InProjection(target), viewOptions_.animate);
    }
}

// --- Home, front and top ---

void DesktopWorkspace::GoHome(bool animate) {
    if (!viewport_) {
        return;
    }
    viewport_->FinishTurn();
    CameraState target;
    if (documentView_.home) {
        target = *documentView_.home;
    } else {
        const auto& frame = documentView_.frame;
        const Vec3 corner{frame.right.x - frame.back.x + 0.8 * frame.up.x, frame.right.y - frame.back.y + 0.8 * frame.up.y,
                          frame.right.z - frame.back.z + 0.8 * frame.up.z};
        target = viewport::FacingCamera(viewport_->CaptureCameraState(), {}, corner, frame.up);
    }
    if (!documentView_.home || documentView_.homeFits) {
        target = viewport_->FittedCamera(target);
    }
    viewport_->TurnTo(InProjection(target), animate);
}

void DesktopWorkspace::SetHome(bool fits) {
    if (!viewport_) {
        return;
    }
    viewport_->FinishTurn();
    auto view = documentView_;
    view.home = viewport_->CaptureCameraState();
    view.homeFits = fits;
    ChangeDocumentView(view);
    emit StatusMessage(fits ? tr("Home view set. It always shows the whole model.")
                            : tr("Home view set, with this distance."));
}

void DesktopWorkspace::SetCubeFrame(const viewport::CubeFrame& frame, const QString& message) {
    auto view = documentView_;
    view.frame = frame;
    ChangeDocumentView(view);
    if (viewport_) {
        OnCameraChanged(viewport_->CaptureCameraState());
    }
    emit StatusMessage(message);
}

void DesktopWorkspace::ShowViewCubeMenu(const QPoint& at) {
    if (!viewport_) {
        return;
    }
    viewport_->FinishTurn();
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("viewCubeMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto add = [this](QMenu* to, const char* name, const QString& text, auto run) {
        auto* action = to->addAction(text);
        action->setObjectName(QLatin1String(name));
        connect(action, &QAction::triggered, this, run);
        return action;
    };

    add(menu, "cube.home", tr("Go Home"), [this]() { GoHome(viewOptions_.animate); });
    menu->addSeparator();
    auto* projections = new QActionGroup(menu);
    for (const auto& entry : kProjections) {
        auto* action = add(menu, entry.button, tr(entry.label),
                           [this, projection = entry.projection]() { SetProjection(projection); });
        action->setCheckable(true);
        action->setChecked(entry.projection == viewOptions_.projection);
        projections->addAction(action);
    }
    menu->addSeparator();
    auto* lock = add(menu, "cube.lock", tr("Lock to Current Selection"), [this](bool on) {
        viewLock_ = on ? CenterOfSelection() : std::nullopt;
        emit StatusMessage(viewLock_ ? tr("The view turns around the selection until you clear the lock.")
                                     : tr("The view turns around the model again."));
    });
    lock->setCheckable(true);
    lock->setChecked(viewLock_.has_value());
    lock->setEnabled(viewLock_ || CenterOfSelection());
    menu->addSeparator();
    auto* home = menu->addMenu(tr("Set Current View as Home"));
    add(home, "cube.homeFixed", tr("Fixed Distance"), [this]() { SetHome(false); });
    add(home, "cube.homeFit", tr("Fit to View"), [this]() { SetHome(true); });
    add(menu, "cube.resetHome", tr("Reset Home"), [this]() {
        auto view = documentView_;
        view.home.reset();
        view.homeFits = true;
        ChangeDocumentView(view);
        emit StatusMessage(tr("Home is the corner between front, right and top again."));
    })->setEnabled(documentView_.home.has_value());
    menu->addSeparator();
    auto* side = menu->addMenu(tr("Set Current View as"));
    add(side, "cube.front", tr("Front"), [this]() {
        SetCubeFrame(viewport::FrameWithFront(viewport_->CaptureCameraState()), tr("This view is the front now."));
    });
    add(side, "cube.top", tr("Top"), [this]() {
        SetCubeFrame(viewport::FrameWithTop(viewport_->CaptureCameraState()), tr("This view is the top now."));
    });
    const auto standard = NewDocumentView(viewOptions_).frame;
    add(menu, "cube.resetFront", tr("Reset Front"), [this, standard]() {
        SetCubeFrame(standard, tr("The front is back where it was at first."));
    })->setEnabled(!viewport::SameFrame(documentView_.frame, standard));
    menu->addSeparator();
    add(menu, "cube.options", tr("Options..."),
        [this]() { ParameterDialog::RunCommand(this, [this]() { OnViewCubeOptions(); }); });
    add(menu, "cube.help", tr("Help"), []() { help::OpenManual(QStringLiteral("viewCube")); });
    menu->popup(at);
}

void DesktopWorkspace::OnViewCubeOptions() {
    ParameterDialog panel(tr("View Cube Options"), this);
    auto* show = panel.AddCheck(QStringLiteral("show"), tr("Show the view cube"), viewOptions_.showCube);
    auto* corner = panel.AddChoice(QStringLiteral("corner"), tr("Position"),
                                   {tr("Top right"), tr("Bottom right"), tr("Top left"), tr("Bottom left")});
    corner->setCurrentIndex(static_cast<int>(viewOptions_.corner));
    auto* size = panel.AddChoice(QStringLiteral("size"), tr("Size"), {tr("Tiny"), tr("Small"), tr("Normal"), tr("Large")});
    size->setCurrentIndex(static_cast<int>(viewOptions_.size));
    auto* opacity = panel.AddCount(QStringLiteral("inactiveOpacity"), tr("Opacity while not in use (%)"),
                                   viewOptions_.inactiveOpacity, 0, 100);

    auto* snap = panel.AddCheck(QStringLiteral("snap"), tr("Dragging: snap to the closest view"), viewOptions_.snap);
    auto* fit = panel.AddCheck(QStringLiteral("fit"), tr("Clicking: fit the model in the view"), viewOptions_.fit);
    auto* animate = panel.AddCheck(QStringLiteral("animate"), tr("Turn the view smoothly"), viewOptions_.animate);
    auto* upright = panel.AddCheck(QStringLiteral("upright"), tr("Clicking: keep the model upright"), viewOptions_.upright);
    auto* upAxis = panel.AddChoice(QStringLiteral("upAxis"), tr("Top of new documents"), {tr("Z axis"), tr("Y axis")});
    upAxis->setCurrentIndex(viewOptions_.yIsUp ? 1 : 0);

    auto* compass = panel.AddCheck(QStringLiteral("compass"), tr("This document: show a compass"), documentView_.compass);
    auto* north = panel.AddAngle(QStringLiteral("north"), tr("Direction of north"), documentView_.north, -360.0, 360.0);
    if (!panel.Run()) {
        return;
    }
    ViewOptions options = viewOptions_;
    options.showCube = show->isChecked();
    options.corner = static_cast<CubeCorner>(corner->currentIndex());
    options.size = static_cast<CubeSize>(size->currentIndex());
    options.inactiveOpacity = opacity->value();
    options.snap = snap->isChecked();
    options.fit = fit->isChecked();
    options.animate = animate->isChecked();
    options.upright = upright->isChecked();
    options.yIsUp = upAxis->currentIndex() == 1;
    ChangeViewOptions(options);
    auto view = documentView_;
    view.compass = compass->isChecked();
    view.north = north->value();
    ChangeDocumentView(view);
}

} // namespace spark3d::ui::desktop
