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

/// The panel that suggests constraints
class SuggestionPanel {
public:
    explicit SuggestionPanel(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    /// Shows the part at the chosen place, and what would hold it there.
    void Suggest();
    void Look();

    DesktopWorkspace& workspace_;
    PickField* field_ = nullptr;
    QComboBox* where_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* note_ = nullptr;
    std::string part_;
    std::vector<document::FittingPlace> places_;
    std::vector<document::FeatureNode> constraints_;
    std::shared_ptr<document::ICommandSession> moved_; // The assembly with the part at the chosen place
    int shownPlace_ = -1;
};

void SuggestionPanel::Run() {
    ParameterDialog panel(DesktopWorkspace::tr("Suggest Constraints"), &workspace_);
    PickField wanted;
    wanted.request = DesktopWorkspace::tr("Select a part, or leave it empty for all parts");
    wanted.kinds = {viewport::SelectionKind::Body};
    wanted.optional = true;
    field_ = panel.AddPickField(QStringLiteral("part"), DesktopWorkspace::tr("Part:"), wanted);
    where_ = panel.AddChoice(QStringLiteral("where"), DesktopWorkspace::tr("Place:"), {});
    list_ = panel.AddList(QStringLiteral("suggestions"), DesktopWorkspace::tr("Constraints:"), false);
    note_ = panel.AddNote(QStringLiteral("facts"));

    QObject::connect(&panel, &ParameterDialog::FieldActivated, &workspace_, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    if (!workspace_.selection_.bodyId.empty()) {
        auto item = workspace_.selection_;
        item.kind = viewport::SelectionKind::Body;
        item.subId.clear();
        panel.SetItems(field_, {item});
    }
    Look();
    Suggest();
    QObject::connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        if (field_->BodyId() != part_) {
            Look();
            Suggest();
        } else if (where_->currentIndex() != shownPlace_) {
            Suggest();
        }
    });
    const bool goesOn = panel.Run();
    if (workspace_.viewport_) {
        workspace_.viewport_->ClearPreview();
    }
    if (!goesOn) {
        return;
    }
    std::vector<document::FeatureNode> chosen;
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->checkState() == Qt::Checked) {
            chosen.push_back(constraints_.at(static_cast<std::size_t>(i)));
        }
    }
    if (chosen.empty() && shownPlace_ <= 0) {
        return;
    }
    if (!chosen.empty()) {
        if (const auto added = moved_->AddFeatures(chosen); !added.ok) {
            workspace_.Refuse(QString::fromStdString(added.error));
            return;
        }
    }
    workspace_.Report(workspace_.session_.Adopt("Suggest Constraints", *moved_),
                      chosen.size() == 1 ? DesktopWorkspace::tr("Added one constraint.")
                                         : DesktopWorkspace::tr("Added %1 constraints.").arg(chosen.size()));
}

void SuggestionPanel::Suggest() {
    shownPlace_ = where_->currentIndex();
    moved_ = workspace_.session_.Copy();
    if (shownPlace_ > 0) {
        const auto& place = places_.at(static_cast<std::size_t>(shownPlace_ - 1)).place;
        if (const auto done = moved_->SetComponentPlaces({place}); !done.ok) {
            note_->setText(QString::fromStdString(done.error));
            return;
        }
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    constraints_ = document::SuggestConstraints(*moved_, part_);
    QApplication::restoreOverrideCursor();
    const QSignalBlocker quiet(list_);
    list_->clear();
    for (const auto& c : constraints_) {
        const bool isAxis = c.name == "Mate" && [&]() {
            const auto face = moved_->ResolveFaceIndex(c.toolBodyId, c.toolFaceId);
            const auto shape = moved_->GetBodyShape(c.toolBodyId);
            return face && shape && kernel::DescribeCylinderFace(shape.value, *face).ok;
        }();
        const QString how = c.name == "Flush" ? DesktopWorkspace::tr("Level") : isAxis ? DesktopWorkspace::tr("Same axis")
                                                                                       : DesktopWorkspace::tr("On each other");
        auto* item =
            new QListWidgetItem(DesktopWorkspace::tr("%1: %2 and %3")
                                    .arg(how, workspace_.NameOfPart(c.toolBodyId), workspace_.NameOfPart(c.targetBodyId)),
                                list_);
        item->setCheckState(Qt::Checked);
    }
    note_->setText(
        constraints_.empty() ? DesktopWorkspace::tr("Nothing touches here that could hold a part that still moves.")
        : shownPlace_ > 0
            ? DesktopWorkspace::tr("%1 holes or pins line up.").arg(places_.at(static_cast<std::size_t>(shownPlace_ - 1)).matches)
            : QString());
    if (!workspace_.viewport_) {
        return;
    }
    document::FeaturePreview preview;
    if (shownPlace_ > 0) {
        if (const auto shape = moved_->GetBodyShape(part_)) {
            preview.bodies.push_back({part_, shape.value});
        }
    }
    workspace_.viewport_->ShowPreview(preview);
}

void SuggestionPanel::Look() {
    part_ = field_->BodyId();
    places_.clear();
    if (!part_.empty()) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        places_ = document::FindFittingPlaces(workspace_.session_, part_);
        QApplication::restoreOverrideCursor();
    }
    const QSignalBlocker quiet(where_);
    where_->clear();
    where_->addItem(DesktopWorkspace::tr("Where it is"));
    for (std::size_t i = 0; i < places_.size(); ++i) {
        where_->addItem(DesktopWorkspace::tr("Fitting place %1").arg(i + 1));
    }
    where_->setEnabled(!places_.empty());
}

void DesktopWorkspace::OnSuggestConstraints() {
    if (!HasComponents() || session_.ListBodies().size() < 2) {
        Refuse(tr("Place at least 2 parts first."));
        return;
    }
    LeaveExplodedView();
    SuggestionPanel(*this).Run();
}

} // namespace spark3d::ui::desktop
