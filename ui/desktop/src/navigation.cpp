#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assemble_tool.hpp"
#include "last_command.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "section_tool.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/related_parts.hpp"
#include "command_catalog.hpp"
#include "move_tool.hpp"
#include "place_tool.hpp"
#include "spark3d/ui/desktop/marking_menu_widget.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QTimer>
#include <QComboBox>
#include <QCursor>
#include <QDropEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using viewport::NavigationTool;
using viewport::SelectionKind;

void DesktopWorkspace::BuildNavigationBar() {
    navBar_ = new QWidget(viewportHost_);
    navBar_->setObjectName(QStringLiteral("navigationBar"));
    navBar_->setAttribute(Qt::WA_StyledBackground);
    auto* column = new QVBoxLayout(navBar_);
    column->setContentsMargins(3, 3, 3, 3);
    column->setSpacing(2);
    struct Entry {
        const char* command;
        const char* icon;
        QString tip;
        NavigationTool tool;
    };
    const Entry entries[] = {
        {"view.pan", "pan", tr("Pan: drag with the left button (hold F2)"), NavigationTool::Pan},
        {"view.zoom", "zoom", tr("Zoom: drag up or down with the left button (hold F3)"), NavigationTool::Zoom},
        {"view.zoom_window", "zoom-window", tr("Zoom Window: drag a box around what to see (Shift+F3)"), NavigationTool::ZoomWindow},
        {"view.orbit", "orbit", tr("Free Orbit: drag with the left button (hold F4)"), NavigationTool::Orbit},
        {"view.constrained_orbit", "constrained-orbit", tr("Constrained Orbit: turn around the model and keep it upright"), NavigationTool::ConstrainedOrbit},
        {"view.look_at", "look-at", tr("Look At: turn the selected flat face, or the open sketch, to the front (Page Up)"), NavigationTool::None},
        {"view.fit_all", "fit", tr("Zoom All (Home)"), NavigationTool::None},
    };
    for (const auto& entry : entries) {
        auto* button = new QToolButton(navBar_);
        const QString command = QString::fromLatin1(entry.command);
        button->setObjectName(QStringLiteral("nav.") + command);
        button->setToolTip(entry.tip);
        button->setProperty("command", command); // ApplyCustomization adds the keys.
        button->setFocusPolicy(Qt::NoFocus);
        button->setCheckable(entry.tool != NavigationTool::None);
        SetThemedIcon(button, QString::fromLatin1(entry.icon), 20);
        connect(button, &QToolButton::clicked, this, [this, command]() { ExecuteRegistryCommand(command); });
        if (entry.tool != NavigationTool::None) {
            navButtons_.emplace_back(entry.tool, button);
        }
        column->addWidget(button);
    }
    navBar_->adjustSize();
}

void DesktopWorkspace::BuildMiniToolbar() {
    miniToolbar_ = new QFrame(viewportHost_);
    miniToolbar_->setObjectName(QStringLiteral("miniToolbar"));
    auto* row = new QHBoxLayout(miniToolbar_);
    row->setContentsMargins(3, 3, 3, 3);
    row->setSpacing(2);
    struct Entry {
        SelectionKind kind;
        const char* command;
        const char* icon;
        QString tip;
    };
    const Entry entries[] = {
        {SelectionKind::Face, "sketch.on_face", "sketch", tr("Create Sketch")},
        {SelectionKind::Face, "model.extrude", "extrude", tr("Extrude")},
        {SelectionKind::Face, "model.press_pull", "push-pull", tr("Press Pull")},
        {SelectionKind::Face, "model.offset_face", "offset-face", tr("Move this face")},
        {SelectionKind::Face, "model.hole", "hole", tr("Hole")},
        {SelectionKind::Edge, "model.fillet", "fillet", tr("Fillet")},
        {SelectionKind::Edge, "model.chamfer", "chamfer", tr("Chamfer")},
        {SelectionKind::None, "model.edit_feature", "edit-feature", tr("Edit Feature")},
    };
    for (const auto& entry : entries) {
        auto* button = new QToolButton(miniToolbar_);
        const QString command = QString::fromLatin1(entry.command);
        button->setObjectName(QStringLiteral("mini.") + command);
        button->setToolTip(entry.tip);
        button->setFocusPolicy(Qt::NoFocus);
        SetThemedIcon(button, QString::fromLatin1(entry.icon), 24);
        connect(button, &QToolButton::clicked, this, [this, command]() {
            miniToolbar_->hide();
            ExecuteRegistryCommand(command);
        });
        miniButtons_.emplace_back(entry.kind, button);
        row->addWidget(button);
    }
    miniToolbar_->hide();
}

void DesktopWorkspace::ShowMiniToolbar() {
    const bool onPlane = selection_.kind == SelectionKind::None && SelectedPlane();
    const bool onSketch = selection_.kind == SelectionKind::Sketch;
    if (selection_.kind != SelectionKind::Face && selection_.kind != SelectionKind::Edge && !onPlane && !onSketch) {
        miniToolbar_->hide();
        return;
    }
    for (const auto& [kind, button] : miniButtons_) {
        const bool edits = kind == SelectionKind::None && !FeatureOfSelection().isEmpty();
        button->setVisible(onPlane    ? button->objectName() == QLatin1String("mini.sketch.on_face")
                           : onSketch ? edits || button->objectName() == QLatin1String("mini.model.extrude")
                                      : kind == selection_.kind || edits);
    }
    miniToolbar_->adjustSize();
    const QPoint at = viewportHost_->mapFromGlobal(QCursor::pos()) + QPoint(18, 18);
    miniToolbar_->move(std::clamp(at.x(), 0, std::max(0, viewportHost_->width() - miniToolbar_->width())),
                       std::clamp(at.y(), 0, std::max(0, viewportHost_->height() - miniToolbar_->height())));
    miniToolbar_->show();
    miniToolbar_->raise();
}

QString DesktopWorkspace::FeatureOfSelection() const {
    if (selection_.kind == SelectionKind::Sketch) {
        return QString::fromStdString(selection_.bodyId);
    }
    const std::string id = document::MakerOf(session_, selection_.bodyId, selection_.subId);
    const auto feature = session_.GetFeature(id);
    return feature && !feature->parameters.empty() ? QString::fromStdString(id) : QString();
}

bool DesktopWorkspace::RunViewCommand(const std::string& id) {
    static const std::map<std::string, NavigationTool> kTools{{"view.pan", NavigationTool::Pan},
                                                              {"view.zoom", NavigationTool::Zoom},
                                                              {"view.orbit", NavigationTool::Orbit},
                                                              {"view.constrained_orbit", NavigationTool::ConstrainedOrbit},
                                                              {"view.zoom_window", NavigationTool::ZoomWindow}};
    if (!id.starts_with("view.")) {
        return false;
    }
    if (inSketch_ && id == "view.fit_all") {
        FitSketch();
        return true;
    }
    if (inSketch_ && id == "view.look_at") {
        FaceSketch();
        return true;
    }
    if (RunVisibilityCommand(id) || !viewport_) {
        return true;
    }
    if (const auto tool = kTools.find(id); tool != kTools.end()) {
        const bool isOn = viewport_->CurrentNavigationTool() == tool->second;
        viewport_->SetNavigationTool(isOn ? NavigationTool::None : tool->second);
        UpdateNavigationButtons(viewport_->CurrentNavigationTool());
    } else if (id == "view.fit_all") {
        viewport_->FitAll();
    } else if (id == "view.iso") {
        GoHome(viewOptions_.animate);
    } else if (id == "view.previous") {
        viewport_->PreviousView();
    } else if (id == "view.look_at") {
        const auto datum = SelectedPlane();
        const auto plane = datum ? kernel::Result<kernel::Plane3>::Success(datum->place)
                           : selection_.kind == SelectionKind::Face
                               ? session_.GetFacePlane(selection_.bodyId, selection_.subId)
                               : kernel::Result<kernel::Plane3>::Failure("");
        if (!plane) {
            Refuse(tr("Select a flat face to look at first."));
            return true;
        }
        LookStraightAt(plane.value.origin, plane.value.normal);
    } else {
        return false;
    }
    return true;
}

void DesktopWorkspace::UpdateNavigationButtons(NavigationTool tool) {
    for (const auto& [own, button] : navButtons_) {
        button->setChecked(own == tool);
    }
}

void DesktopWorkspace::ShowMarkingMenu(const QPoint& at) {
    miniToolbar_->hide();
    HidePickHint();
    StopPause();
    menuAt_ = viewport_ ? std::optional(viewport_->mapFromGlobal(at)) : std::nullopt;
    if (ParameterDialog::Current()) {
        ShowPanelMenu(at);
        return;
    }
    auto context = shell::SelectionContext::None;
    if (selection_.kind == SelectionKind::Face) {
        context = shell::SelectionContext::PlanarFace;
    } else if (selection_.kind == SelectionKind::Edge) {
        context = shell::SelectionContext::Edge;
    } else if (selection_.kind == SelectionKind::Body) {
        context = shell::SelectionContext::SolidBody;
    }
    std::array<MarkingMenuWidget::Entry, 8> entries;
    auto own = OwnMenu(context, inSketch_);
#ifdef SPARK3D_HAS_SIMULATION
    if (context == shell::SelectionContext::PlanarFace && !inSketch_) {
        if (const auto loads = simulation_->FaceMenu()) {
            own = loads;
        }
    }
#endif
    for (std::size_t i = 0; own && i < entries.size(); ++i) {
        if (const auto* command = catalog_->Find((*own)[i])) {
            entries[i] = {command->id, command->label, command->icon};
        }
    }
    const auto* last = catalog_->Find(lastCommand_);
    markingMenu_->ShowAt(at, context,
                         inSketch_ ? shell::WorkbenchContext::ActiveSketch : shell::WorkbenchContext::Part,
                         last ? tr("Repeat %1").arg(last->label) : QString(),
                         own ? &entries : nullptr);
}

bool DesktopWorkspace::HandleViewKey(const QKeyEvent* event, bool pressed) {
    if (event->isAutoRepeat() || !viewport_) {
        return false;
    }
    auto* panel = ParameterDialog::Current();
    if (event->key() == Qt::Key_Escape && viewport_->IsSelectingWithWindow()) {
        return false; // The view closes the window that is being dragged.
    }
    // An open sketch has its own use for Esc and Enter.
    if (pressed && !inSketch_ && event->key() == Qt::Key_Escape) {
        if (viewport_->CurrentNavigationTool() != NavigationTool::None) {
            viewport_->SetNavigationTool(NavigationTool::None);
        } else if (panel && panel->IsBorrowed()) {
            panel->GiveBack();
        } else if (panel) {
            panel->reject();
        } else if (sectionTool_->IsRunning()) {
            sectionTool_->Cancel();
        } else if (placeTool_->IsRunning() || moveTool_->IsRunning()) {
            FinishTools();
        } else if (assembleTool_->IsRunning()) {
            assembleTool_->Cancel();
        } else if (choosingPlane_) {
            ForgetStart();
            ChoosePlane(false);
        } else {
            viewport_->ClearSelection();
        }
        return true;
    }
    if (pressed && !inSketch_ && panel && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        panel->IsBorrowed() ? panel->GiveBack() : panel->accept();
        return true;
    }
    if (pressed && !inSketch_ && sectionTool_->IsRunning() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        sectionTool_->Continue();
        return true;
    }
    if (pressed && (placeTool_->IsRunning() || moveTool_->IsRunning() || assembleTool_->IsRunning()) && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        FinishTools();
        return true;
    }
    if (pressed && !inSketch_ && panel && typeValue_ && typeValue_(*event)) {
        return true;
    }
    if (pressed && !inSketch_ && !panel && !choosingPlane_ && viewport_->CurrentNavigationTool() == NavigationTool::None && RepeatsWith(*event, lastCommand_)) {
        // After this key, because the command can open a panel that waits for the next one.
        QTimer::singleShot(0, this, [this]() { ExecuteRegistryCommand(QStringLiteral("edit.repeat")); });
        return true;
    }
    if (event->modifiers() != Qt::NoModifier) {
        return false;
    }
    static const std::map<int, NavigationTool> kHeld{{Qt::Key_F2, NavigationTool::Pan},
                                                     {Qt::Key_F3, NavigationTool::Zoom},
                                                     {Qt::Key_F4, NavigationTool::Orbit}};
    const auto tool = kHeld.find(event->key());
    if (tool == kHeld.end()) {
        return false;
    }
    viewport_->SetNavigationTool(pressed ? tool->second : NavigationTool::None);
    return true;
}

bool DesktopWorkspace::eventFilter(QObject* watched, QEvent* event) {
    if (watched == viewportHost_ && event->type() == QEvent::Resize) {
        PositionOverlays();
    }
    if (modelBrowser_ && watched == modelBrowser_->viewport() && event->type() == QEvent::Drop) {
        auto* drop = static_cast<QDropEvent*>(event);
        DropInBrowser(drop->position().toPoint());
        drop->setDropAction(Qt::IgnoreAction); // Otherwise the tree removes the row by itself.
        drop->accept();
        return true;
    }
    if (inSketch_ && watched != viewport_ && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        return HandleViewKey(static_cast<const QKeyEvent*>(event), event->type() == QEvent::KeyPress);
    }
    if (watched != viewport_ || !viewport_ || viewport_->parentWidget() != viewportHost_) {
        return QMainWindow::eventFilter(watched, event); // Borrowed by the tablet workspace
    }
    if (const auto type = event->type(); (type == QEvent::MouseMove || type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick ||
                                          type == QEvent::MouseButtonRelease) &&
                                         placeTool_->OnMouse(*static_cast<const QMouseEvent*>(event))) {
        return true;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        miniToolbar_->hide();
        StopPause();
        if (mouse->button() == Qt::RightButton) {
            const QPoint at = mouse->globalPosition().toPoint();
            if (sectionTool_->IsRunning()) {
                sectionTool_->ShowMenu(at);
            } else if (placeTool_->IsRunning()) {
                placeTool_->ShowMenu(at);
            } else if (moveTool_->IsRunning()) {
                moveTool_->ShowMenu(at);
            } else {
                ShowMarkingMenu(at);
            }
            return true;
        }
        pickedByMouse_ = mouse->button() == Qt::LeftButton;
        pressedAt_ = mouse->position();
        break;
    }
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<const QMouseEvent*>(event);
        mouse->buttons() == Qt::NoButton ? ShowPickHint(viewport_->mapTo(viewportHost_, mouse->position().toPoint())) : HidePickHint();
        mouse->buttons() == Qt::NoButton ? WaitForPause(mouse->position().toPoint()) : StopPause();
        mouse->buttons() == Qt::NoButton ? WaitForSnap(mouse->position().toPoint()) : HideSnap();
        break;
    }
    case QEvent::Leave:
        HidePickHint();
        if (pauseTimer_) {
            pauseTimer_->stop(); // The pointer may have gone to the button, which stays.
        }
        break;
    case QEvent::Wheel:
        miniToolbar_->hide();
        StopPause();
        break;
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
        if (HandleViewKey(static_cast<const QKeyEvent*>(event), event->type() == QEvent::KeyPress)) {
            return true;
        }
        break;
    default: break;
    }
    return QMainWindow::eventFilter(watched, event);
}

void DesktopWorkspace::Select(const viewport::SelectionInfo& item, bool add) {
    pickedByMouse_ = false;
    if (viewport_) {
        // Both report back through SelectionChanged.
        add ? viewport_->ToggleSelection(item) : viewport_->SetSelection(item);
        return;
    }
    if (!add) {
        selectedItems_.clear();
    }
    if (item.kind != SelectionKind::None) {
        selectedItems_.push_back(item);
    }
    ShowSelection(item);
}

void DesktopWorkspace::OnSelectionChanged(const viewport::SelectionInfo& selection) {
    selectedItems_.clear();
    if (viewport_ && viewport_->CurrentSelection() == selection) {
        selectedItems_ = viewport_->SelectedItems();
    } else if (selection.kind != SelectionKind::None) {
        selectedItems_ = {selection};
    }
    if (std::exchange(selectedAnnotation_, 0) != 0 && !ParameterDialog::Current()) {
        RefreshAnnotations();
    }
    if (showingPicks_) {
        ShowSelection(selection);
        return;
    }
    if (SelectsFeatures() && viewport_ && (!selectedItems_.empty() || !wholeFeatures_.empty())) {
        const auto whole = WithWholeFeatures(selectedItems_);
        wholeFeatures_ = whole;
        if (whole != selectedItems_) {
            const bool byMouse = pickedByMouse_;
            viewport_->SetSelectedItems(whole); // Comes back here with all faces
            pickedByMouse_ = byMouse && pickedByMouse_;
            return;
        }
    } else {
        wholeFeatures_.clear();
    }
    ShowSelection(selection);
    if (!wholeFeatures_.empty()) {
        MarkFeature(FeatureOfSelection().toStdString());
    } else if (selection.kind == SelectionKind::Sketch && !ParameterDialog::Current()) {
        MarkFeature(selection.bodyId);
    }
}

void DesktopWorkspace::ShowSelection(const viewport::SelectionInfo& selection) {
    selection_ = selection;
    emit SelectionShown();
    selectedDatum_.clear();
    selectedFeature_.clear();
    if (choosingPlane_ && selection.kind == SelectionKind::Face) {
        pickedByMouse_ = false;
        UseChosenPlane();
    }
    if (auto* panel = ParameterDialog::Current()) {
        if (!showingPicks_) {
            auto items = selectedItems_;
            if (items.size() == 1) {
                items.front() = Snapped(items.front());
            }
            pickedByMouse_ = false;
            panel->TakeSelection(items);
        }
        panel->RefreshPicks();
        miniToolbar_->hide();
        ShowPrompt();
        return;
    } else if (assembleTool_->IsRunning()) {
        miniToolbar_->hide();
        if (!showingPicks_ && pickedByMouse_) {
            const auto item = Snapped(selection);
            pickedByMouse_ = false;
            assembleTool_->Pick(item, pressedAt_.toPoint());
        }
        return;
    } else if (std::exchange(pickedByMouse_, false) && !IsToolRunning()) {
        const QSignalBlocker quiet(modelBrowser_);
        modelBrowser_->clearSelection();
        modelBrowser_->setCurrentItem(nullptr); // The row of an earlier choice no longer counts.
        ShowMiniToolbar();
    } else {
        miniToolbar_->hide();
    }
    moveTool_->Choose(selection.bodyId);
    // The tablet shows the selection in a panel of its own.
    if (selection_.kind != SelectionKind::None && isVisible()) {
        emit StatusMessage(SelectionText());
    }
}

QString DesktopWorkspace::SelectionText() const {
    const QString body = NameOfPart(selection_.bodyId);
    const int count = std::max(1, static_cast<int>(selectedItems_.size()));
    const bool ofBody = selection_.kind != SelectionKind::Body && selection_.kind != SelectionKind::Area &&
                        selection_.kind != SelectionKind::Sketch;
    if (std::any_of(selectedItems_.begin(), selectedItems_.end(), [&](const auto& item) {
            return item.kind != selection_.kind || (ofBody && item.bodyId != selection_.bodyId);
        })) {
        return MixedSelectionText();
    }
    switch (selection_.kind) {
    case SelectionKind::None: return {};
    case SelectionKind::Body:
        return count == 1 ? body : tr("%1 bodies").arg(count);
    case SelectionKind::Face: return count == 1 ? tr("1 face of %1").arg(body) : tr("%1 faces of %2").arg(count).arg(body);
    case SelectionKind::Edge: return count == 1 ? tr("1 edge of %1").arg(body) : tr("%1 edges of %2").arg(count).arg(body);
    case SelectionKind::Area: return count == 1 ? tr("1 profile") : tr("%1 profiles").arg(count);
    case SelectionKind::Vertex: return count == 1 ? tr("1 corner point of %1").arg(body) : tr("%1 corner points").arg(count);
    case SelectionKind::Sketch: return count == 1 ? ItemName(selection_) : tr("%1 sketches").arg(count);
    case SelectionKind::Datum: return ItemName(selection_);
    }
    return {};
}

QString DesktopWorkspace::MixedSelectionText() const {
    const auto count = [this](SelectionKind kind) {
        return static_cast<int>(std::count_if(selectedItems_.begin(), selectedItems_.end(),
                                              [kind](const auto& item) { return item.kind == kind; }));
    };
    QStringList parts;
    const auto add = [&parts](int number, const QString& one, const QString& many) {
        if (number > 0) {
            parts << (number == 1 ? one : many.arg(number));
        }
    };
    add(count(SelectionKind::Body), tr("1 body"), tr("%1 bodies"));
    add(count(SelectionKind::Face), tr("1 face"), tr("%1 faces"));
    add(count(SelectionKind::Edge), tr("1 edge"), tr("%1 edges"));
    add(count(SelectionKind::Vertex), tr("1 corner point"), tr("%1 corner points"));
    add(count(SelectionKind::Area), tr("1 profile"), tr("%1 profiles"));
    add(count(SelectionKind::Sketch), tr("1 sketch"), tr("%1 sketches"));
    return parts.join(tr(", "));
}

QString DesktopWorkspace::PickText() const {
    const bool edges = selection_.kind == SelectionKind::Edge;
    if (!edges && selection_.kind != SelectionKind::Face) {
        return SelectionText();
    }
    // Only what is on one body counts, because one feature changes one body.
    const auto count = SelectedIds().size();
    const QString body = NameOfPart(selection_.bodyId);
    if (count <= 1) {
        return (edges ? tr("1 edge of %1") : tr("1 face of %1")).arg(body);
    }
    return (edges ? tr("%1 edges of %2") : tr("%1 faces of %2")).arg(count).arg(body);
}

std::vector<std::string> DesktopWorkspace::SelectedIds() const {
    std::vector<std::string> ids;
    for (const auto& item : selectedItems_) {
        // One feature changes one body.
        if (item.kind == selection_.kind && item.bodyId == selection_.bodyId) {
            ids.push_back(item.subId);
        }
    }
    return ids;
}

void DesktopWorkspace::AddPick(ParameterDialog& dialog, SelectionKind kind, const QString& label,
                               const QString& request, bool many) {
    dialog.AddPick(label, request,
                   [this, kind]() { return selection_.kind == kind ? PickText() : QString(); });
    if (!viewport_) {
        return;
    }
    viewport_->SetClicksAdd(many);
    viewport_->SetWindowSelect(many);
    viewport_->SetAnnotationsPickable(false);
    viewport_->SetSelectionFilter(kind == SelectionKind::Edge   ? viewport::SelectionFilter::Edges
                                  : kind == SelectionKind::Face ? viewport::SelectionFilter::Faces
                                                                : viewport::SelectionFilter::Bodies);
    connect(&dialog, &QObject::destroyed, this, &DesktopWorkspace::ResetPicking);
}

void DesktopWorkspace::ResetPicking() {
    if (viewport_) {
        viewport_->SetClicksAdd(false);
        viewport_->SetWindowSelect(!IsToolRunning());
        viewport_->SetAnnotationsPickable(true);
        viewport_->SetDatumsPickable(false);
        viewport_->SetSelectionFilter(ChosenFilter());
        UpdateBodyDrags();
    }
}

void DesktopWorkspace::ShowPickField(const PickField& field) {
    const bool faces = field.Takes(SelectionKind::Face);
    const bool edges = field.Takes(SelectionKind::Edge);
    const bool areas = field.Takes(SelectionKind::Area);
    auto items = field.items; // The field follows the selection, which changes now.
    std::erase_if(items, [](const auto& item) { return item.kind == SelectionKind::Datum; });
    for (auto& item : items) {
        item.subId = document::WithoutPoint(item.subId); // The view knows only the whole face or edge.
    }
    showingPicks_ = true;
    if (viewport_) {
        const bool corners = field.Takes(SelectionKind::Vertex);
        viewport_->SetWindowSelect(field.many);
        viewport_->SetSelectionFilter(corners        ? viewport::SelectionFilter::Everything
                                      : areas          ? viewport::SelectionFilter::Areas
                                      : faces && edges ? viewport::SelectionFilter::FacesAndEdges
                                      : faces        ? viewport::SelectionFilter::Faces
                                      : edges        ? viewport::SelectionFilter::Edges
                                                     : viewport::SelectionFilter::Bodies);
        viewport_->SetClicksAdd(field.many, field.mixed, !field.manyBodies);
        viewport_->SetAnnotationsPickable(false);
        viewport_->SetDatumsPickable(field.Takes(SelectionKind::Datum));
        UpdateBodyDrags();
        viewport_->SetSelectedItems(items);
    } else {
        selectedItems_ = items;
        selection_ = items.empty() ? viewport::SelectionInfo{} : items.back();
    }
    showingPicks_ = false;
    ShowPrompt();
    QTimer::singleShot(0, this, &DesktopWorkspace::ShowPrompt); // When the panel is about to open
}

bool DesktopWorkspace::RequireSelection(SelectionKind kind, const QString& request) {
    if (selection_.kind == kind) {
        return true;
    }
    ParameterDialog dialog(tr("Select"), this);
    AddPick(dialog, kind, tr("Selection:"), request, false);
    return dialog.Run();
}

std::optional<std::string> DesktopWorkspace::TargetBody(const QString& request) {
    if (selection_.kind != SelectionKind::None && selection_.kind != SelectionKind::Sketch) {
        return selection_.bodyId;
    }
    const auto bodies = session_.ListBodies();
    if (bodies.size() == 1) {
        return bodies.front().id;
    }
    if (bodies.empty()) {
        Refuse(tr("Add a body first."));
        return std::nullopt;
    }
    if (!RequireSelection(SelectionKind::Body, request)) {
        return std::nullopt;
    }
    return selection_.bodyId;
}

void DesktopWorkspace::ShowPanelColumn() {
    desktop::ShowPanelColumn(*this, !atHome_ && !pdmShown_ && !OnTablet());
}

void DesktopWorkspace::SetPanelHost(QWidget* host) {
    ParameterDialog::SetHost(host, true);
}

} // namespace spark3d::ui::desktop
