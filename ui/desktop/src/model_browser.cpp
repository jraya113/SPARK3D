#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "workspace_commands.hpp"

#ifdef SPARK3D_HAS_AIRCRAFT
#include "aircraft.hpp"
#endif
#include "browser_rows.hpp"
#include "browser_tree.hpp"
#include "building_controller.hpp"
#include "parameter_dialog.hpp"
#include "rocket_tab.hpp"
#include "theme.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QDockWidget>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

void DesktopWorkspace::ConnectModelBrowser() {
    // As in a file list: F2, or a second click on the selected name, renames.
    modelBrowser_->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    modelBrowser_->setDragDropMode(QAbstractItemView::InternalMove);
    modelBrowser_->viewport()->installEventFilter(this); // Drops change the document, not the tree.
    modelBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(modelBrowser_, &QTreeWidget::customContextMenuRequested, this, &DesktopWorkspace::ShowBrowserMenu);
    connect(modelBrowser_, &QTreeWidget::itemClicked, this, &DesktopWorkspace::OnBrowserItemClicked);
    connect(modelBrowser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
#ifdef SPARK3D_HAS_SIMULATION
        if (simulation_->OpenBrowserItem(item)) {
            return;
        }
#endif
        if (const QString feature = item->data(0, kRoleFeatureId).toString(); !feature.isEmpty()) {
            EditFeature(feature);
        } else if (const int annotation = item->data(0, kRoleAnnotation).toInt(); annotation != 0) {
            commands_->annotations.OnAnnotationActivated(annotation);
        } else if (const auto cloud = commands_->clouds.PointCloudOf(item)) {
            QMetaObject::invokeMethod(this, [this, link = *cloud]() { ParameterDialog::RunCommand(this, [this, link]() { commands_->clouds.EditPointCloud(link, false); }); }, Qt::QueuedConnection);
        } else if (const int view = item->data(0, kRoleView).toInt(); view != 0) {
            // The tree must not be rebuilt while it handles the click.
            QMetaObject::invokeMethod(this, [this, view]() {
                ParameterDialog::RunCommand(this, [this, view]() { ShowView(view, true); });
            }, Qt::QueuedConnection);
        } else if (item->data(0, kRoleDesignView).isValid() || item->data(0, kRolePosition).isValid()) {
            const bool isView = item->data(0, kRoleDesignView).isValid();
            const int id = item->data(0, isView ? kRoleDesignView : kRolePosition).toInt();
            QMetaObject::invokeMethod(this, [this, isView, id]() {
                ParameterDialog::RunCommand(this, [this, isView, id]() { isView ? ActivateDesignView(id) : ActivatePosition(id); });
            }, Qt::QueuedConnection);
        } else if (const QString row = item->data(0, kRoleConfiguration).toString(); !row.isEmpty()) {
            // The tree must not be rebuilt while it handles the click.
            QMetaObject::invokeMethod(this, [this, row]() {
                ParameterDialog::RunCommand(this, [this, row]() { ActivateConfiguration(row); });
            }, Qt::QueuedConnection);
        }
    });
    connect(modelBrowser_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (const int view = item->data(0, kRoleView).toInt(); view != 0) {
            QMetaObject::invokeMethod(this, [this, view, name = item->text(0).trimmed()]() { RenameView(view, name); }, Qt::QueuedConnection);
            return;
        }
        if (const int folder = item->data(0, kRoleFolder).toInt(); folder != 0) {
            QMetaObject::invokeMethod(this, [this, folder, name = item->text(0).trimmed()]() { RenameFolder(folder, name); }, Qt::QueuedConnection);
            return;
        }
        for (const int role : {kRoleDesignView, kRolePosition}) {
            if (item->data(0, role).isValid()) {
                QMetaObject::invokeMethod(this, [this, role, each = item->data(0, role).toInt(), name = item->text(0).trimmed()]() {
                    RenameRepresentation(role, each, name);
                }, Qt::QueuedConnection);
                return;
            }
        }
        const std::string id = item->data(0, kRoleFeatureId).toString().toStdString();
        if (const std::string body = item->data(0, kRoleBodyId).toString().toStdString(); id.empty() && !body.empty()) {
            QString name = item->text(0);
            if (const QString suffix = item->data(0, kRoleSuffix).toString(); !suffix.isEmpty() && name.endsWith(suffix)) {
                name.chop(suffix.size());
            }
            QMetaObject::invokeMethod(this, [this, body, name = name.trimmed()]() { RenameBody(body, name); }, Qt::QueuedConnection);
            return;
        }
        const auto feature = session_.GetFeature(id);
        const std::string name = item->text(0).trimmed().toStdString();
        if (!feature || feature->name == name) {
            return;
        }
        // The tree must not be rebuilt while it reports this change.
        QMetaObject::invokeMethod(this, [this, renamed = *feature, name]() mutable {
            if (name.empty()) {
                RefreshFromDocument();
                return;
            }
            renamed.name = name;
            Report(session_.UpdateFeature(renamed), tr("Renamed to %1.").arg(QString::fromStdString(name)));
        }, Qt::QueuedConnection);
    });
}

void DesktopWorkspace::BuildModelBrowser() {
    browserDock_ = new QDockWidget(tr("Model"), this);
    browserDock_->setObjectName(QStringLiteral("browserDock"));
    browserDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* pane = new QWidget(browserDock_);
    pane->setObjectName(QStringLiteral("browserPane"));
    pane->setAttribute(Qt::WA_StyledBackground);
    auto* column = new QVBoxLayout(pane);
    column->setContentsMargins(4, 4, 4, 0);
    column->setSpacing(4);
    auto* search = new QLineEdit(pane);
    search->setObjectName(QStringLiteral("browserSearch"));
    search->setPlaceholderText(tr("Search the model"));
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, this, &DesktopWorkspace::FilterBrowser);
    auto* top = new QHBoxLayout();
    top->setSpacing(2);
    top->addWidget(search);
    top->addWidget(MakeBrowserFilter(pane));
    column->addLayout(top);
    // As in Autodesk Inventor: an assembly by its parts and relationships, or by the steps it was made in.
    browserMode_ = new QTabBar(pane);
    browserMode_->setObjectName(QStringLiteral("browserMode"));
    browserMode_->setDrawBase(false);
    browserMode_->setExpanding(false);
    browserMode_->addTab(tr("Assembly"));
    browserMode_->addTab(tr("Modeling"));
    browserMode_->setTabToolTip(0, tr("The parts, and below each one what holds it in place"));
    browserMode_->setTabToolTip(1, tr("Every step in the order in which it was made"));
    browserMode_->hide();
    connect(browserMode_, &QTabBar::currentChanged, this, [this]() { RefreshBrowser(); });
    column->addWidget(browserMode_);

    modelBrowser_ = new QTreeWidget(pane);
    modelBrowser_->setObjectName(QStringLiteral("modelBrowser"));
    modelBrowser_->setMinimumWidth(220);
    modelBrowser_->setHeaderHidden(true);
    modelBrowser_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    modelBrowser_->setIndentation(16);
    modelBrowser_->setIconSize(QSize(16, 16));
    ConnectModelBrowser();
    modelControls_.push_back(modelBrowser_);
    column->addWidget(modelBrowser_);
    BuildDrawingBrowser(pane);
    column->addWidget(drawingBrowser_);

    browserDock_->setWidget(pane);
    addDockWidget(Qt::LeftDockWidgetArea, browserDock_);
}

void DesktopWorkspace::FilterBrowser(const QString& text) {
    const int without = browserFilter_ & ~kRowProblem;
    const bool onlyProblems = (browserFilter_ & kRowProblem) != 0;
    const std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* item) {
        const int traits = item->data(0, kRoleTraits).toInt();
        bool any = (text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive)) && (!onlyProblems || (traits & kRowProblem) != 0);
        for (int i = 0; i < item->childCount(); ++i) {
            any = show(item->child(i)) || any;
        }
        any = any && (traits & without) == 0;
        item->setHidden(!any);
        if (any && (!text.isEmpty() || onlyProblems)) {
            item->setExpanded(true);
        }
        return any;
    };
    if (drawingBrowser_->topLevelItemCount() > 0) {
        show(drawingBrowser_->topLevelItem(0));
        drawingBrowser_->topLevelItem(0)->setHidden(false);
    }
    for (int i = 0; i < modelBrowser_->topLevelItemCount(); ++i) {
        show(modelBrowser_->topLevelItem(i));
    }
    if (modelBrowser_->topLevelItemCount() > 0) {
        modelBrowser_->topLevelItem(0)->setHidden(false); // The document itself
    }
}

void DesktopWorkspace::RefreshFromDocument() {
    FollowConfiguration();
    ShowSurroundings();
    ShowJointOrigins();
    ShowUsableTabs();
    if (presentation_) {
        TakeShownView();
    } else {
        TakeDesignView();
    }
    UpdateDocumentTitle();
    RefreshDrawing();
    RefreshRender();
    if (exploded_.on || (viewport_ && viewport_->ShowsExplodedView())) {
        ShowExploded();
    }
    UpdateBodyDrags();
    ShowBodyLooks();
    ShowHiddenBodies();
    ShowCenterOfMass();
    rocket_->Refresh();
    if (selection_.kind == viewport::SelectionKind::Sketch ? !session_.GetFeature(selection_.bodyId)
        : selection_.kind != viewport::SelectionKind::None && !session_.GetBodyShape(selection_.bodyId)) {
        OnSelectionChanged({}); // The selected body is gone.
    }

    RefreshBrowser();
    ShowRelations();
    if (auto* building = BuildingController::Of(*this)) { // Null while the window is being built
        building->Refresh();
    }
#ifdef SPARK3D_HAS_SIMULATION
    if (!presentation_) {
        simulation_->ModelChanged();
    }
#endif
#ifdef SPARK3D_HAS_AIRCRAFT
    if (!presentation_) {
        aircraft_->ModelChanged();
    }
#endif
}

std::map<QString, bool> DesktopWorkspace::OpenRows() const {
    if (browserRows_) {
        return *browserRows_;
    }
    std::map<QString, bool> open{{QStringLiteral("root"), true}, {QStringLiteral("bodies"), true}, {QStringLiteral("views"), true}};
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
            open[group] = (*it)->isExpanded();
        }
    }
    return open;
}

void DesktopWorkspace::RefreshBrowser() {
    BrowserTree(*this).Fill();
}

void DesktopWorkspace::MarkHiddenBody(QTreeWidgetItem* item) const {
    const QString body = item->data(0, kRoleBodyId).toString();
    if (body.isEmpty()) {
        return;
    }
    const bool isHidden = hiddenBodies_.contains(body.toStdString());
    const QString icon = item->data(0, kRoleIcon).toString();
    item->setData(0, Qt::ForegroundRole, isHidden ? QVariant(QBrush(CurrentTheme().faintText)) : QVariant());
    if (isHidden || (item->data(0, kRoleTraits).toInt() & (kRowProblem | kRowSuppressed)) == 0) {
        item->setIcon(0, MakeCadIcon(isHidden ? QStringLiteral("hide") : icon.isEmpty() ? QStringLiteral("part") : icon, 16));
    }
}

void DesktopWorkspace::OnBrowserItemClicked(QTreeWidgetItem* item, int) {
    if (const int annotation = item ? item->data(0, kRoleAnnotation).toInt() : 0; annotation != 0) {
        if (!ParameterDialog::Current()) {
            commands_->annotations.SelectAnnotation(annotation);
        }
        return;
    }
    if (const auto datum = item ? item->data(0, kRolePartDatum).toString() + item->data(0, kRoleDatum).toString() : QString();
        !datum.isEmpty() && TakeDatum(datum.toStdString())) {
        return;
    }
    const QString body = item ? item->data(0, kRoleBodyId).toString() : QString();
    if (!body.isEmpty()) {
        SelectBrowserBodies(*item);
    } else if (const QString datum = item ? item->data(0, kRoleDatum).toString() : QString();
               !datum.isEmpty() && !ParameterDialog::Current()) {
        SelectDatum(datum.toStdString());
    }
}

void DesktopWorkspace::SelectBrowserBodies(const QTreeWidgetItem& clicked) {
    std::vector<viewport::SelectionInfo> chosen;
    const auto add = [&chosen](const QTreeWidgetItem& row) {
        const std::string id = row.data(0, kRoleBodyId).toString().toStdString();
        if (!id.empty() && std::ranges::none_of(chosen, [&id](const auto& each) { return each.bodyId == id; })) {
            chosen.push_back({viewport::SelectionKind::Body, id, {}, -1, id});
        }
    };
    if (clicked.isSelected()) { // With Ctrl or Shift, there are more.
        for (const auto* row : modelBrowser_->selectedItems()) {
            add(*row);
        }
    }
    const bool several = chosen.size() > 1;
    if (!several) {
        chosen.clear();
        add(clicked);
    }
    const auto* panel = ParameterDialog::Current();
    const auto* field = panel ? panel->ActiveField() : nullptr;
    if (field && field->many && field->Takes(viewport::SelectionKind::Body)) {
        // As in the view, a click adds to what the field holds, or takes it out again.
        auto items = selectedItems_;
        for (const auto& each : chosen) {
            const auto isIt = [&each](const auto& item) { return item.kind == each.kind && item.bodyId == each.bodyId; };
            const bool isIn = std::ranges::any_of(items, isIt);
            if (!isIn) {
                items.push_back(each);
            } else if (!several) {
                std::erase_if(items, isIt);
            }
        }
        chosen = std::move(items);
    } else if (!several) {
        Select(chosen.front());
        return;
    }
    pickedByMouse_ = false;
    if (viewport_) {
        viewport_->SetSelectedItems(chosen);
        return;
    }
    selectedItems_ = chosen;
    ShowSelection(chosen.empty() ? viewport::SelectionInfo{} : chosen.back());
}

void DesktopWorkspace::MarkFeature(const std::string& id) {
    selectedFeature_ = id;
    const QSignalBlocker quiet(modelBrowser_);
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if (!id.empty() && (*it)->data(0, kRoleFeatureId).toString().toStdString() == id) {
            modelBrowser_->setCurrentItem(*it);
            emit StatusMessage((*it)->text(0));
            return;
        }
    }
}

void DesktopWorkspace::MarkInBrowser(const std::string& datum) {
    const QSignalBlocker quiet(modelBrowser_);
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if ((*it)->data(0, kRoleDatum).toString().toStdString() == datum) {
            modelBrowser_->setCurrentItem(*it);
            emit StatusMessage((*it)->text(0));
            return;
        }
    }
}

void DesktopWorkspace::DropInBrowser(const QPoint& at) {
    const auto* dragged = modelBrowser_->currentItem();
    auto* target = modelBrowser_->itemAt(at);
    if (!dragged || dragged == target) {
        return;
    }
    const QString feature = dragged->data(0, kRoleFeatureId).toString();
    if (feature.isEmpty() && !dragged->data(0, kRoleEndOfPart).toBool()) {
        return;
    }
    if (!feature.isEmpty()) {
        // Onto a folder or a row in it: into the folder. Anywhere else: out of it.
        const auto folderOf = [](const QTreeWidgetItem* item) {
            const QTreeWidgetItem* above = item ? item->parent() : nullptr;
            return !item ? 0 : item->data(0, kRoleFolder).toInt() != 0 ? item->data(0, kRoleFolder).toInt() : above ? above->data(0, kRoleFolder).toInt() : 0;
        };
        const int from = folderOf(dragged);
        const int to = folderOf(target);
        const bool onFolder = target && target->data(0, kRoleFolder).toInt() != 0;
        if (from != to) {
            QMetaObject::invokeMethod(this, [this, features = ChosenFeatures(dragged), to]() { PutInFolder(features, to); }, Qt::QueuedConnection);
        }
        if (onFolder) {
            return;
        }
    }
    QString before; // The end of the history
    if (target) {
        if (!target->data(0, kRoleFeatureId).isValid() && !target->data(0, kRoleEndOfPart).toBool()) {
            return; // Not a place in the history
        }
        // The lower half of a row means after it.
        if (at.y() > modelBrowser_->visualItemRect(target).center().y()) {
            target = target->parent() ? target->parent()->child(target->parent()->indexOfChild(target) + 1) : nullptr;
        }
        if (target && target->data(0, kRoleEndOfPart).toBool()) {
            const auto* root = target->parent();
            target = root->child(root->indexOfChild(target) + 1);
        }
        before = target ? target->data(0, kRoleFeatureId).toString() : QString();
    }
    if (before == feature && !feature.isEmpty()) {
        return;
    }
    // The tree must not be rebuilt while it handles the drop.
    QMetaObject::invokeMethod(this, [this, feature, before]() {
        ParameterDialog::RunCommand(this, [this, feature, before]() { MoveInHistory(feature, before); });
    }, Qt::QueuedConnection);
}

QString DesktopWorkspace::FocusedFeature() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleFeatureId).toString() : QString::fromStdString(selectedFeature_);
}

int DesktopWorkspace::FocusedView() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleView).toInt() : 0;
}

int DesktopWorkspace::FocusedAnnotation() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleAnnotation).toInt() : commands_->annotations.Selected();
}

} // namespace spark3d::ui::desktop
