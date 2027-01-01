#include "view_cube_controller.hpp"

#include "building_controller.hpp"
#include "move_tool.hpp"
#include "parameter_dialog.hpp"
#include "relation_marks.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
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
#include <utility>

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
    {Projection::Orthographic, "orthographicButton", QT_TRANSLATE_NOOP("ViewCubeController", "Orthographic")},
    {Projection::Perspective, "perspectiveButton", QT_TRANSLATE_NOOP("ViewCubeController", "Perspective")},
    {Projection::PerspectiveOrthoFaces, "perspectiveOrthoFacesButton",
     QT_TRANSLATE_NOOP("ViewCubeController", "Perspective with Ortho Faces")},
};

} // namespace

ViewCubeController::ViewCubeController(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {
    viewCube_ = new ViewCubeWidget(workspace_.viewportHost_);
    viewCube_->setObjectName(QStringLiteral("viewCube"));
    viewOptions_ = LoadViewOptions();
    documentView_ = NewDocumentView(viewOptions_);
    savedDocumentView_ = documentView_;
    viewCube_->SetOptions(viewOptions_);
    viewCube_->SetDocumentView(documentView_);
    connect(viewCube_, &ViewCubeWidget::ViewRequested, this, &ViewCubeController::LookFrom);
    connect(viewCube_, &ViewCubeWidget::HomeRequested, this, [this]() { GoHome(viewOptions_.animate); });
    connect(viewCube_, &ViewCubeWidget::RollRequested, this, &ViewCubeController::RollView);
    connect(viewCube_, &ViewCubeWidget::DragStarted, this, [this]() {
        if (workspace_.viewport_) {
            workspace_.viewport_->StopTurn();
            workspace_.viewport_->RememberView();
            dragCenter_ = TurnCenter(workspace_.viewport_->CaptureCameraState());
        }
    });
    connect(viewCube_, &ViewCubeWidget::Dragged, this, [this](double right, double down) {
        if (workspace_.viewport_) {
            const CameraState camera = workspace_.viewport_->CaptureCameraState();
            const auto axes = viewport::AxesOf(camera);
            const CameraState turned = viewport::OrbitedCamera(camera, dragCenter_, axes.up, -right);
            workspace_.viewport_->RestoreCameraState(viewport::OrbitedCamera(turned, dragCenter_, axes.right, -down));
        }
    });
    connect(viewCube_, &ViewCubeWidget::CompassDragged, this, [this](double right) {
        if (workspace_.viewport_) {
            const CameraState camera = workspace_.viewport_->CaptureCameraState();
            workspace_.viewport_->RestoreCameraState(
                viewport::OrbitedCamera(camera, dragCenter_, documentView_.frame.up, -right));
        }
    });
    connect(viewCube_, &ViewCubeWidget::DragFinished, this, &ViewCubeController::SnapView);
    connect(viewCube_, &ViewCubeWidget::MenuRequested, this, &ViewCubeController::ShowViewCubeMenu);
}

void ViewCubeController::Exchange(DocumentView& view, DocumentView& saved, std::optional<ViewCenter>& lock) {
    std::swap(documentView_, view);
    std::swap(savedDocumentView_, saved);
    std::swap(viewLock_, lock);
}

void ViewCubeController::ShowViewCube() {
    viewCube_->setVisible(viewOptions_.showCube && !workspace_.drawingShown_ && !workspace_.renderShown_ && !workspace_.pdmShown_);
    workspace_.PositionOverlays();
}

void ViewCubeController::ChangeViewOptions(const ViewOptions& options) {
    viewOptions_ = options;
    SaveViewOptions(options);
    viewCube_->SetOptions(options);
    ShowViewCube();
    UpdateViewButtons();
}

void ViewCubeController::ChangeDocumentView(const DocumentView& view) {
    documentView_ = view;
    viewCube_->SetDocumentView(view);
    if (workspace_.activeDocTab_) {
        workspace_.UpdateDocumentTitle(); // Not while the window is being built
    }
}

void ViewCubeController::UpdateViewButtons() {
    for (const auto& entry : kProjections) {
        if (auto* button = workspace_.findChild<QToolButton*>(QLatin1String(entry.button))) {
            button->setChecked(entry.projection == viewOptions_.projection);
        }
    }
    if (auto* button = workspace_.findChild<QToolButton*>(QStringLiteral("viewCubeButton"))) {
        button->setChecked(viewOptions_.showCube);
    }
}

// --- Projection ---

CameraState ViewCubeController::InProjection(const CameraState& camera) const {
    if (workspace_.viewport_ && workspace_.viewport_->parentWidget() != workspace_.viewportHost_) {
        return camera; // The tablet does not change the projection while the view turns.
    }
    // In perspective, what lies in front of an open sketch would not line up with it.
    const auto* building = BuildingController::Of(workspace_); // Null while the window is being built
    const bool flat = viewOptions_.projection == Projection::Orthographic || workspace_.FacesOpenSketch(camera) || (building && building->IsPlanShown()) ||
                      (viewOptions_.projection == Projection::PerspectiveOrthoFaces &&
                       !viewport::FaceInView(camera, documentView_.frame).IsNone());
    return viewport::WithPerspective(camera, !flat);
}

void ViewCubeController::SetProjection(Projection projection) {
    auto options = viewOptions_;
    options.projection = projection;
    ChangeViewOptions(options);
    if (workspace_.viewport_) {
        workspace_.viewport_->FinishTurn();
        workspace_.viewport_->RestoreCameraState(InProjection(workspace_.viewport_->CaptureCameraState()));
    }
}

void ViewCubeController::OnCameraChanged(const CameraState& camera) {
    viewCube_->SetCameraState(camera);
    if (workspace_.viewport_ && workspace_.viewport_->parentWidget() == workspace_.viewportHost_) {
        workspace_.moveTool_->PlaceRing();
        workspace_.relationMarks_->Place();
    }
    if (!workspace_.viewport_ || workspace_.viewport_->IsTurning() || workspace_.viewport_->parentWidget() != workspace_.viewportHost_) {
        return;
    }
    // Turning by hand leaves or reaches a side of the cube, and an earlier view may come back in
    // another projection. This sends the signal once more, and then the projection is right.
    if (const CameraState right = InProjection(camera); right.parallelProjection != camera.parallelProjection) {
        workspace_.viewport_->RestoreCameraState(right);
    }
}

// --- Turning the view ---

std::optional<ViewCenter> ViewCubeController::CenterOfSelection() const {
    std::optional<kernel::BoundingBox> all;
    const auto add = [&all](const kernel::BoundingBox& box) {
        if (!all) {
            all = box;
            return;
        }
        all->min = {std::min(all->min.x, box.min.x), std::min(all->min.y, box.min.y), std::min(all->min.z, box.min.z)};
        all->max = {std::max(all->max.x, box.max.x), std::max(all->max.y, box.max.y), std::max(all->max.z, box.max.z)};
    };
    for (const auto& item : workspace_.selectedItems_) {
        if (item.kind == viewport::SelectionKind::Face) {
            for (const auto& face : workspace_.session_.ListFaces(item.bodyId)) {
                if (face.id == item.subId) {
                    add(face.info.bounds);
                }
            }
        } else if (item.kind == viewport::SelectionKind::Edge) {
            for (const auto& edge : workspace_.session_.ListEdges(item.bodyId)) {
                if (edge.id == item.subId) {
                    add(edge.info.bounds);
                }
            }
        } else if (item.kind == viewport::SelectionKind::Body) {
            for (const auto& body : workspace_.session_.ListBodies()) {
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

Vec3 ViewCubeController::TurnCenter(const CameraState& camera) const {
    if (viewLock_) {
        return viewLock_->at;
    }
    const auto selected = CenterOfSelection();
    return selected ? selected->at : ToVec(camera.focalPoint);
}

void ViewCubeController::LookFrom(const Vec3& direction) {
    if (!workspace_.viewport_) {
        return;
    }
    workspace_.viewport_->FinishTurn();
    const CameraState camera = workspace_.viewport_->CaptureCameraState();
    const Vec3 up = viewport::UpAfterTurn(camera, direction, documentView_.frame, viewOptions_.upright);
    CameraState target;
    if (viewLock_) {
        target = viewport::FacingCamera(camera, viewLock_->at, direction, up);
        if (viewOptions_.fit) {
            target = viewport::FramingCamera(target, viewLock_->radius);
        }
    } else if (viewOptions_.fit) {
        target = workspace_.viewport_->FittedCamera(viewport::FacingCamera(camera, ToVec(camera.focalPoint), direction, up));
    } else {
        target = viewport::TurnedCamera(camera, TurnCenter(camera), direction, up);
    }
    workspace_.viewport_->TurnTo(InProjection(target), viewOptions_.animate);
}

void ViewCubeController::LookStraightAt(const Vec3& center, const Vec3& normal) {
    if (!workspace_.viewport_) {
        return;
    }
    workspace_.viewport_->FinishTurn();
    const CameraState camera = workspace_.viewport_->CaptureCameraState();
    const Vec3 up = viewport::UpAfterTurn(camera, normal, documentView_.frame, true);
    workspace_.viewport_->TurnTo(InProjection(viewport::FacingCamera(camera, center, normal, up)), viewOptions_.animate);
}

void ViewCubeController::RollView(bool clockwise) {
    if (!workspace_.viewport_) {
        return;
    }
    workspace_.viewport_->FinishTurn();
    const CameraState camera = workspace_.viewport_->CaptureCameraState();
    const Vec3 right = viewport::AxesOf(camera).right;
    const double sign = clockwise ? -1.0 : 1.0; // What was at the left goes up.
    workspace_.viewport_->TurnTo(viewport::FacingCamera(camera, ToVec(camera.focalPoint), viewport::DirectionToCamera(camera),
                                             {sign * right.x, sign * right.y, sign * right.z}),
                      viewOptions_.animate);
}

void ViewCubeController::SnapView() {
    constexpr double kClose = 12.0 * std::numbers::pi / 180.0;
    if (!workspace_.viewport_ || !viewOptions_.snap) {
        return;
    }
    const CameraState camera = workspace_.viewport_->CaptureCameraState();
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
        workspace_.viewport_->TurnTo(InProjection(target), viewOptions_.animate);
    }
}

// --- Home, front and top ---

void ViewCubeController::GoHome(bool animate) {
    if (!workspace_.viewport_) {
        return;
    }
    workspace_.viewport_->FinishTurn();
    CameraState target;
    if (documentView_.home) {
        target = *documentView_.home;
    } else {
        const auto& frame = documentView_.frame;
        const Vec3 corner{frame.right.x - frame.back.x + 0.8 * frame.up.x, frame.right.y - frame.back.y + 0.8 * frame.up.y,
                          frame.right.z - frame.back.z + 0.8 * frame.up.z};
        target = viewport::FacingCamera(workspace_.viewport_->CaptureCameraState(), {}, corner, frame.up);
    }
    if (!documentView_.home || documentView_.homeFits) {
        target = workspace_.viewport_->FittedCamera(target);
    }
    workspace_.viewport_->TurnTo(InProjection(target), animate);
}

void ViewCubeController::SetHome(bool fits) {
    if (!workspace_.viewport_) {
        return;
    }
    workspace_.viewport_->FinishTurn();
    auto view = documentView_;
    view.home = workspace_.viewport_->CaptureCameraState();
    view.homeFits = fits;
    ChangeDocumentView(view);
    emit workspace_.StatusMessage(fits ? tr("Home view set. It always shows the whole model.")
                            : tr("Home view set, with this distance."));
}

void ViewCubeController::SetCubeFrame(const viewport::CubeFrame& frame, const QString& message) {
    auto view = documentView_;
    view.frame = frame;
    ChangeDocumentView(view);
    if (workspace_.viewport_) {
        OnCameraChanged(workspace_.viewport_->CaptureCameraState());
    }
    emit workspace_.StatusMessage(message);
}

void ViewCubeController::ShowViewCubeMenu(const QPoint& at) {
    if (!workspace_.viewport_) {
        return;
    }
    workspace_.viewport_->FinishTurn();
    auto* menu = new QMenu(&workspace_);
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
        emit workspace_.StatusMessage(viewLock_ ? tr("The view turns around the selection until you clear the lock.")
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
        emit workspace_.StatusMessage(tr("Home is the corner between front, right and top again."));
    })->setEnabled(documentView_.home.has_value());
    menu->addSeparator();
    auto* side = menu->addMenu(tr("Set Current View as"));
    add(side, "cube.front", tr("Front"), [this]() {
        SetCubeFrame(viewport::FrameWithFront(workspace_.viewport_->CaptureCameraState()), tr("This view is the front now."));
    });
    add(side, "cube.top", tr("Top"), [this]() {
        SetCubeFrame(viewport::FrameWithTop(workspace_.viewport_->CaptureCameraState()), tr("This view is the top now."));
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

void ViewCubeController::OnViewCubeOptions() {
    ParameterDialog panel(tr("View Cube Options"), &workspace_);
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
