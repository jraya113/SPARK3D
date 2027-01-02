// Design views and positions of an assembly, below "Representations" in the browser.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "browser_rows.hpp"
#include "parameter_dialog.hpp"
#include "saved_camera.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QAction>
#include <QMenu>
#include <QTreeWidget>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

template <class Item>
QString FreeName(const std::vector<Item>& items, const QString& pattern) {
    for (int i = 1;; ++i) {
        const QString name = pattern.arg(i);
        if (std::none_of(items.begin(), items.end(), [&](const auto& item) { return item.name == name.toStdString(); })) {
            return name;
        }
    }
}

} // namespace

void DesktopWorkspace::TakeDesignView() {
    const auto all = document::ReadRepresentations(session_);
    const auto* view = all.ActiveView();
    std::pair now{view ? view->id : 0, view ? view->hiddenBodies : std::set<std::string>{}};
    if (viewport_ && now.first != takenView_.first) {
        const auto before = std::find_if(all.views.begin(), all.views.end(), [this](const auto& each) { return each.id == takenView_.first; });
        const bool hadSection = before != all.views.end() && before->section;
        if (hadSection || (view && view->section)) {
            viewport_->SetSectionView(view ? FromSaved(view->section) : std::nullopt);
        }
    }
    if (now != takenView_) { // Otherwise what was hidden since then stays hidden, without a view that keeps it.
        takenView_ = std::move(now);
        hiddenBodies_ = takenView_.second;
    }
}

bool DesktopWorkspace::ChangeActiveView(const std::function<void(document::DesignView&)>& change) {
    auto all = document::ReadRepresentations(session_);
    auto* view = presentation_ ? nullptr : all.FindView(all.activeView);
    if (!view || view->isLocked) {
        return false;
    }
    const auto before = *view;
    change(*view);
    if (*view == before) {
        return true;
    }
    takenView_ = {view->id, view->hiddenBodies};
    const QString name = QString::fromStdString(view->name);
    return Report(document::StoreRepresentations(session_, all), tr("Changed the view %1.").arg(name));
}

void DesktopWorkspace::ActivateDesignView(int id) {
    auto all = document::ReadRepresentations(session_);
    const auto* view = all.FindView(id);
    const QString name = view ? QString::fromStdString(view->name) : tr("Default");
    const bool hasCamera = view && view->camera;
    const viewport::CameraState camera = hasCamera ? FromSaved(*view->camera) : viewport::CameraState{};
    if (all.activeView == id) {
        takenView_ = {-1, {}}; // Brings back what the view shows.
        RefreshFromDocument();
    } else {
        all.activeView = id;
        if (!Report(document::StoreRepresentations(session_, all), tr("Shows the view %1.").arg(name))) {
            return;
        }
    }
    if (viewport_ && hasCamera) {
        viewport_->FinishTurn();
        viewport_->TurnTo(viewCube_->InProjection(camera), true);
    }
}

void DesktopWorkspace::ActivatePosition(int id) {
    LeaveExplodedView();
    const auto all = document::ReadRepresentations(session_);
    QString name = tr("Main");
    for (const auto& position : all.positions) {
        if (position.id == id) {
            name = QString::fromStdString(position.name);
        }
    }
    Report(document::ActivatePosition(session_, id), tr("The parts are in the position %1.").arg(name));
}

void DesktopWorkspace::OnNewDesignView() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("Add a part first."));
        return;
    }
    auto all = document::ReadRepresentations(session_);
    const int id = document::AddView(all, FreeName(all.views, tr("View%1")).toStdString());
    auto* view = all.FindView(id);
    view->hiddenBodies = hiddenBodies_;
    if (viewport_) {
        view->camera = ToSaved(viewport_->CaptureCameraState());
        view->section = ToSaved(viewport_->CurrentSectionView());
    }
    takenView_ = {id, hiddenBodies_};
    if (Report(document::StoreRepresentations(session_, all), tr("Made a view. Type its name. What you hide or color now belongs to it."))) {
        NameRepresentation(kRoleDesignView, id);
    }
}

void DesktopWorkspace::OnNewPosition() {
    if (!HasComponents()) {
        Refuse(tr("A position needs placed parts. Place a part first."));
        return;
    }
    LeaveExplodedView();
    const auto all = document::ReadRepresentations(session_);
    const QString name = FreeName(all.positions, tr("Position%1"));
    if (Report(document::AddPosition(session_, name.toStdString()),
               tr("Made a position. Type its name. What you change in constraints and joints now belongs to it."))) {
        NameRepresentation(kRolePosition, document::ReadRepresentations(session_).activePosition);
    }
}

void DesktopWorkspace::NameRepresentation(int role, int id) {
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if ((*it)->data(0, role).isValid() && (*it)->data(0, role).toInt() == id) {
            for (auto* above = (*it)->parent(); above; above = above->parent()) {
                above->setExpanded(true);
            }
            modelBrowser_->setCurrentItem(*it);
            modelBrowser_->editItem(*it);
            return;
        }
    }
}

void DesktopWorkspace::RenameRepresentation(int role, int id, const QString& name) {
    auto all = document::ReadRepresentations(session_);
    auto* view = role == kRoleDesignView ? all.FindView(id) : nullptr;
    auto* position = role == kRolePosition ? all.FindPosition(id) : nullptr;
    std::string* old = view ? &view->name : position ? &position->name : nullptr;
    if (!old || name.isEmpty() || *old == name.toStdString()) {
        RefreshBrowser();
        return;
    }
    *old = name.toStdString();
    Report(document::StoreRepresentations(session_, all), tr("Renamed to %1.").arg(name));
}

void DesktopWorkspace::AddRepresentationRows(QTreeWidgetItem* root) {
    const auto all = document::ReadRepresentations(session_);
    if (!IsAssembly() && all.views.empty() && all.positions.empty()) {
        return;
    }
    const auto add = [](QTreeWidgetItem* parent, const QString& text, const QString& icon) {
        auto* item = new QTreeWidgetItem(parent, {text});
        item->setIcon(0, MakeCadIcon(icon, 16));
        item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
        return item;
    };
    const auto row = [&](QTreeWidgetItem* group, int role, int id, const QString& name, bool isActive, const QString& icon) {
        auto* item = add(group, name, icon);
        item->setData(0, role, id);
        item->setToolTip(0, tr("Double-click to show it"));
        if (id != 0) {
            item->setFlags(item->flags() | Qt::ItemIsEditable);
        }
        if (isActive) {
            QFont bold = modelBrowser_->font();
            bold.setBold(true);
            item->setFont(0, bold);
        }
        return item;
    };
    auto* group = add(root, tr("Representations"), QStringLiteral("view-representation"));
    group->setData(0, kRoleGroup, QStringLiteral("representations"));
    const auto* view = all.ActiveView();
    auto* views = add(group, tr("View: %1").arg(view ? QString::fromStdString(view->name) : tr("Default")), QStringLiteral("save-view"));
    views->setData(0, kRoleGroup, QStringLiteral("designViews"));
    row(views, kRoleDesignView, 0, tr("Default"), !view, QStringLiteral("save-view"));
    for (const auto& each : all.views) {
        const QString name = QString::fromStdString(each.name);
        auto* item = row(views, kRoleDesignView, each.id, name, &each == view, QStringLiteral("save-view"));
        if (each.isLocked) {
            item->setToolTip(0, tr("Locked: what you hide or color does not change it. Double-click to show it"));
        }
    }
    if (!HasComponents()) {
        return;
    }
    const auto active = std::find_if(all.positions.begin(), all.positions.end(), [&](const auto& each) { return each.id == all.activePosition; });
    const bool isMain = active == all.positions.end();
    auto* positions = add(group, tr("Position: %1").arg(isMain ? tr("Main") : QString::fromStdString(active->name)), QStringLiteral("position"));
    positions->setData(0, kRoleGroup, QStringLiteral("positions"));
    row(positions, kRolePosition, 0, tr("Main"), isMain, QStringLiteral("position"));
    for (const auto& each : all.positions) {
        row(positions, kRolePosition, each.id, QString::fromStdString(each.name), each.id == all.activePosition, QStringLiteral("position"));
    }
}

bool DesktopWorkspace::AddRepresentationActions(QMenu& menu, const QTreeWidgetItem* item) {
    const auto run = [this](auto command) {
        return [this, command]() { ParameterDialog::RunCommand(this, command); };
    };
    const QString group = item ? item->data(0, kRoleGroup).toString() : QString();
    const bool isView = item && item->data(0, kRoleDesignView).isValid();
    const bool isPosition = item && item->data(0, kRolePosition).isValid();
    if (group == QLatin1String("representations") || group == QLatin1String("designViews") || isView) {
        menu.addAction(tr("New View"), this, run([this]() { OnNewDesignView(); }));
    }
    if (HasComponents() && (group == QLatin1String("representations") || group == QLatin1String("positions") || isPosition)) {
        menu.addAction(tr("New Position"), this, run([this]() { OnNewPosition(); }));
    }
    if (menu.isEmpty()) {
        return false;
    }
    menu.addSeparator();
    if (!isView && !isPosition) {
        return true;
    }
    const int id = item->data(0, isView ? kRoleDesignView : kRolePosition).toInt();
    menu.addAction(tr("Activate"), this, run([this, id, isView]() { isView ? ActivateDesignView(id) : ActivatePosition(id); }));
    if (id == 0) {
        menu.addSeparator();
        return true;
    }
    if (isView) {
        const auto all = document::ReadRepresentations(session_);
        const auto view = std::find_if(all.views.begin(), all.views.end(), [id](const auto& each) { return each.id == id; });
        const bool isLocked = view != all.views.end() && view->isLocked;
        const auto change = [this, id](const std::function<void(document::DesignView&)>& how, const QString& success) {
            auto now = document::ReadRepresentations(session_);
            if (auto* each = now.FindView(id)) {
                how(*each);
                Report(document::StoreRepresentations(session_, now), success);
            }
        };
        menu.addAction(tr("Save Camera and Section"), this, [this, change]() {
                if (viewport_) {
                    change([this](auto& each) {
                        each.camera = ToSaved(viewport_->CaptureCameraState());
                        each.section = ToSaved(viewport_->CurrentSectionView());
                    },
                           tr("The view is seen from here now."));
                }
            })
            ->setEnabled(all.activeView == id);
        auto* lock = menu.addAction(tr("Lock"), this, [change, isLocked]() {
            change([isLocked](auto& each) { each.isLocked = !isLocked; },
                   isLocked ? tr("What you hide or color changes the view again.") : tr("The view stays as it is."));
        });
        lock->setCheckable(true);
        lock->setChecked(isLocked);
    }
    menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
    menu.addAction(tr("Delete"), this, run([this, id, isView]() {
                       if (!isView) {
                           if (document::ReadRepresentations(session_).activePosition == id) {
                               ActivatePosition(0);
                           }
                           Report(document::RemovePosition(session_, id), tr("Deleted the position."));
                           return;
                       }
                       auto now = document::ReadRepresentations(session_);
                       std::erase_if(now.views, [id](const auto& each) { return each.id == id; });
                       if (now.activeView == id) {
                           now.activeView = 0;
                       }
                       Report(document::StoreRepresentations(session_, now), tr("Deleted the view."));
                   }));
    menu.addSeparator();
    return true;
}

} // namespace spark3d::ui::desktop
