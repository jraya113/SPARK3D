#include "annotation_view_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "annotation_model.hpp"
#include "parameter_dialog.hpp"
#include "saved_camera.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/mbd/annotation_views.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <set>
#include <string>

namespace spark3d::ui::desktop {

namespace {

enum class Which { Readable,
                   Shown,
                   None }; // In the order of the choice

QString FreeName(const document::Representations& all) {
    for (int i = 1;; ++i) {
        const QString name = AnnotationViewCommands::tr("View%1").arg(i);
        if (std::ranges::none_of(all.views, [&](const auto& view) { return view.name == name.toStdString(); })) {
            return name;
        }
    }
}

/// A list of annotations that can be checked.
class AnnotationList {
public:
    AnnotationList(ParameterDialog& panel, const std::vector<AnnotationCommands::AnnotationRow>& rows, const mbd::AnnotationSet& set)
        : list_(panel.AddList(QStringLiteral("annotations"), AnnotationViewCommands::tr("Annotations:"), false)) {
        list_->setWordWrap(true);
        list_->setFixedHeight(260);
        const QSignalBlocker quiet(list_);
        for (const auto& row : rows) {
            const auto* item = set.Find(row.id);
            if (row.hidden || !item || !item->weld.empty()) {
                continue; // Hidden in every view, or in every view because it belongs to a weld
            }
            auto* line = new QListWidgetItem(row.text.isEmpty() ? row.kind : AnnotationViewCommands::tr("%1: %2").arg(row.kind, row.text), list_);
            line->setData(Qt::UserRole, row.id);
            line->setFlags(line->flags() | Qt::ItemIsUserCheckable);
            line->setCheckState(Qt::Unchecked);
        }
    }

    void Check(const std::set<int>& ids) {
        for (int i = 0; i < list_->count(); ++i) {
            auto* line = list_->item(i);
            line->setCheckState(ids.contains(line->data(Qt::UserRole).toInt()) ? Qt::Checked : Qt::Unchecked);
        }
    }

    [[nodiscard]] std::set<int> Checked() const {
        std::set<int> ids;
        for (int i = 0; i < list_->count(); ++i) {
            if (list_->item(i)->checkState() == Qt::Checked) {
                ids.insert(list_->item(i)->data(Qt::UserRole).toInt());
            }
        }
        return ids;
    }

    [[nodiscard]] QListWidget* List() const { return list_; }

private:
    QListWidget* list_;
};

} // namespace

void AnnotationViewCommands::OnNewView() {
    if (!workspace_.RequireBodies()) {
        return;
    }
    auto& annotations = workspace_.commands_->annotations;
    const mbd::AnnotationSet set = annotations.Annotations().set;
    auto all = document::ReadRepresentations(workspace_.session_);
    const auto shown = mbd::ShownIn(set, all.ActiveView());
    const auto sight = workspace_.viewport_ ? SightOf(workspace_.viewport_->CaptureCameraState()) : mbd::Sight{};

    ParameterDialog panel(tr("New Annotation View"), &workspace_);
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), FreeName(all));
    auto* which = panel.AddChoice(QStringLiteral("which"), tr("Shows:"), {tr("Those that can be read from here"), tr("All that are shown now"), tr("None yet")});
    panel.AddNote(QStringLiteral("viewHelp"))
        ->setText(tr("The view keeps this camera, an open section, and the parts that are hidden. Annotations that you add while it is shown belong to it."));
    panel.SetCheck([&]() {
        const auto text = name->text().trimmed().toStdString();
        return text.empty() ? tr("Type a name first.")
               : std::ranges::any_of(all.views, [&](const auto& view) { return view.name == text; })
                   ? tr("There is a view with this name already.")
                   : QString();
    });
    if (!panel.Run()) {
        return;
    }
    const int id = document::AddView(all, name->text().trimmed().toStdString());
    auto* view = all.FindView(id);
    view->hiddenBodies = workspace_.hiddenBodies_;
    if (workspace_.viewport_) {
        view->camera = ToSaved(workspace_.viewport_->CaptureCameraState());
        view->section = ToSaved(workspace_.viewport_->CurrentSectionView());
    }
    const auto chosen = static_cast<Which>(which->currentIndex());
    view->annotations = chosen == Which::Readable ? mbd::Readable(set, sight)
                        : chosen == Which::Shown  ? shown
                                                  : std::set<int>{};
    workspace_.Report(document::StoreRepresentations(workspace_.session_, all),
                      tr("Made the view %1. Its annotations: %2. It is in the browser under Representations.")
                          .arg(QString::fromStdString(view->name))
                          .arg(view->annotations->size()));
}

void AnnotationViewCommands::OnChooseAnnotations() {
    auto all = document::ReadRepresentations(workspace_.session_);
    auto* view = all.FindView(all.activeView);
    if (!view) {
        workspace_.Refuse(tr("The default view shows all annotations. Make a new view, or double-click one in the browser under Representations."));
        return;
    }
    if (view->isLocked) {
        workspace_.Refuse(tr("The view %1 is locked. Right-click it in the browser to unlock it.").arg(QString::fromStdString(view->name)));
        return;
    }
    auto& annotations = workspace_.commands_->annotations;
    const mbd::AnnotationSet set = annotations.Annotations().set;
    if (set.items.empty()) {
        emit workspace_.StatusMessage(tr("The model has no annotations yet."));
        return;
    }
    ParameterDialog panel(tr("Annotations in %1").arg(QString::fromStdString(view->name)), &workspace_);
    AnnotationList list(panel, annotations.AnnotationRows(), set);
    list.Check(mbd::ShownIn(set, view));
    auto* readable = panel.AddButton(QStringLiteral("readableButton"), tr("Only Those That Can Be Read From Here"));
    connect(readable, &QPushButton::clicked, &panel, [&]() {
        if (workspace_.viewport_) {
            list.Check(mbd::Readable(set, SightOf(workspace_.viewport_->CaptureCameraState())));
        }
    });
    const auto preview = [&]() {
        if (workspace_.viewport_) {
            auto now = *view;
            now.annotations = list.Checked();
            workspace_.viewport_->ShowAnnotations(mbd::Shown(mbd::InView(set, &now), annotations.Annotations().part), 0);
        }
    };
    connect(list.List(), &QListWidget::itemChanged, &panel, preview);
    const bool isAccepted = panel.Run();
    if (isAccepted) {
        view->annotations = list.Checked();
        workspace_.Report(document::StoreRepresentations(workspace_.session_, all),
                          tr("The view %1 has changed. Its annotations: %2.").arg(QString::fromStdString(view->name)).arg(view->annotations->size()));
    }
    annotations.RefreshAnnotations();
}

void AnnotationViewCommands::SetInView(int annotation, bool isShown) {
    auto all = document::ReadRepresentations(workspace_.session_);
    if (mbd::SetInActiveView(all, workspace_.commands_->annotations.Annotations().set, annotation, isShown)) {
        const QString name = QString::fromStdString(all.ActiveView()->name);
        workspace_.Report(document::StoreRepresentations(workspace_.session_, all),
                          isShown ? tr("The view %1 shows it now.").arg(name) : tr("The view %1 does not show it any more.").arg(name));
    }
}

void AnnotationViewCommands::AddActions(QMenu& menu, int annotation) {
    const auto all = document::ReadRepresentations(workspace_.session_);
    const auto* view = all.ActiveView();
    const auto* item = workspace_.commands_->annotations.Annotations().set.Find(annotation);
    if (!view || view->isLocked || !item || item->hidden || !item->weld.empty()) {
        return;
    }
    const bool isShown = mbd::IsInView(*item, view);
    const QString name = QString::fromStdString(view->name);
    menu.addAction(isShown ? tr("Leave Out of %1").arg(name) : tr("Show in %1").arg(name), this, [this, annotation, isShown]() {
        ParameterDialog::RunCommand(&workspace_, [this, annotation, isShown]() { SetInView(annotation, !isShown); });
    });
}

} // namespace spark3d::ui::desktop
