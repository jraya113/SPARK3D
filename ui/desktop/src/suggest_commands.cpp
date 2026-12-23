// Suggest: constraints for parts as they lie, and places where a part fits by its holes.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/part_fit.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QToolButton>

#include <memory>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnSuggestConstraints() {
    if (!HasComponents() || session_.ListBodies().size() < 2) {
        Refuse(tr("Place at least 2 parts first."));
        return;
    }
    LeaveExplodedView();
    ParameterDialog panel(tr("Suggest Constraints"), this);
    PickField wanted;
    wanted.request = tr("Select a part, or leave it empty for all parts");
    wanted.kinds = {viewport::SelectionKind::Body};
    wanted.optional = true;
    auto* field = panel.AddPickField(QStringLiteral("part"), tr("Part:"), wanted);
    auto* where = panel.AddChoice(QStringLiteral("where"), tr("Place:"), {});
    auto* list = panel.AddList(QStringLiteral("suggestions"), tr("Constraints:"), false);
    auto* note = panel.AddNote(QStringLiteral("facts"));

    std::string part;
    std::vector<document::FittingPlace> places;
    std::vector<document::FeatureNode> constraints;
    std::shared_ptr<document::ICommandSession> moved; // The assembly with the part at the chosen place
    int shownPlace = -1;
    // Shows the part at the chosen place, and what would hold it there.
    const auto suggest = [&]() {
        shownPlace = where->currentIndex();
        moved = session_.Copy();
        if (shownPlace > 0) {
            const auto& place = places.at(static_cast<std::size_t>(shownPlace - 1)).place;
            if (const auto done = moved->SetComponentPlaces({place}); !done.ok) {
                note->setText(QString::fromStdString(done.error));
                return;
            }
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        constraints = document::SuggestConstraints(*moved, part);
        QApplication::restoreOverrideCursor();
        const QSignalBlocker quiet(list);
        list->clear();
        for (const auto& c : constraints) {
            const bool isAxis = c.name == "Mate" && [&]() {
                const auto face = moved->ResolveFaceIndex(c.toolBodyId, c.toolFaceId);
                const auto shape = moved->GetBodyShape(c.toolBodyId);
                return face && shape && kernel::DescribeCylinderFace(shape.value, *face).ok;
            }();
            const QString how = c.name == "Flush" ? tr("Level") : isAxis ? tr("Same axis") : tr("On each other");
            auto* item = new QListWidgetItem(tr("%1: %2 and %3").arg(how, NameOfPart(c.toolBodyId), NameOfPart(c.targetBodyId)), list);
            item->setCheckState(Qt::Checked);
        }
        note->setText(constraints.empty() ? tr("Nothing touches here that could hold a part that still moves.")
                      : shownPlace > 0    ? tr("%1 holes or pins line up.").arg(places.at(static_cast<std::size_t>(shownPlace - 1)).matches)
                                          : QString());
        if (!viewport_) {
            return;
        }
        document::FeaturePreview preview;
        if (shownPlace > 0) {
            if (const auto shape = moved->GetBodyShape(part)) {
                preview.bodies.push_back({part, shape.value});
            }
        }
        viewport_->ShowPreview(preview);
    };
    const auto look = [&]() {
        part = field->BodyId();
        places.clear();
        if (!part.empty()) {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            places = document::FindFittingPlaces(session_, part);
            QApplication::restoreOverrideCursor();
        }
        const QSignalBlocker quiet(where);
        where->clear();
        where->addItem(tr("Where it is"));
        for (std::size_t i = 0; i < places.size(); ++i) {
            where->addItem(tr("Fitting place %1").arg(i + 1));
        }
        where->setEnabled(!places.empty());
    };
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (!selection_.bodyId.empty()) {
        auto item = selection_;
        item.kind = viewport::SelectionKind::Body;
        item.subId.clear();
        panel.SetItems(field, {item});
    }
    look();
    suggest();
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        if (field->BodyId() != part) {
            look();
            suggest();
        } else if (where->currentIndex() != shownPlace) {
            suggest();
        }
    });
    const bool goesOn = panel.Run();
    if (viewport_) {
        viewport_->ClearPreview();
    }
    if (!goesOn) {
        return;
    }
    std::vector<document::FeatureNode> chosen;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            chosen.push_back(constraints.at(static_cast<std::size_t>(i)));
        }
    }
    if (chosen.empty() && shownPlace <= 0) {
        return;
    }
    if (!chosen.empty()) {
        if (const auto added = moved->AddFeatures(chosen); !added.ok) {
            Refuse(QString::fromStdString(added.error));
            return;
        }
    }
    Report(session_.Adopt("Suggest Constraints", *moved),
           chosen.size() == 1 ? tr("Added one constraint.") : tr("Added %1 constraints.").arg(chosen.size()));
}

} // namespace spark3d::ui::desktop
