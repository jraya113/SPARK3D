// Signs for the relationships of an assembly in the 3D view, and what each part can still do.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "browser_rows.hpp"
#include "parameter_dialog.hpp"
#include "relation_marks.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMenu>
#include <QToolButton>

#include <algorithm>
#include <functional>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;
using kernel::Vec3;

namespace {

std::vector<std::string> PartsOf(const FeatureNode& relation) {
    return relation.toolBodyIds.empty() ? std::vector{relation.toolBodyId, relation.targetBodyId} : relation.toolBodyIds;
}

Vec3 MiddleOf(const kernel::BoundingBox& box) {
    return {0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
}

} // namespace

void DesktopWorkspace::SelectParts(const std::vector<std::string>& bodies) {
    bool add = false;
    for (const auto& body : bodies) {
        if (!body.empty() && session_.GetBodyShape(body)) {
            Select({viewport::SelectionKind::Body, body, {}, -1, body}, std::exchange(add, true));
        }
    }
}

QString DesktopWorkspace::RelationText(const FeatureNode& relation) const {
    QStringList parts;
    for (const auto& body : PartsOf(relation)) {
        if (!body.empty() || relation.type == FeatureType::Constraint) {
            parts << NameOfPart(body);
        }
    }
    return tr("%1: %2").arg(QString::fromStdString(relation.name), parts.join(tr(" and ")));
}

void DesktopWorkspace::OnShowRelations() {
    relationParts_ = SelectedBodies();
    shownRelations_ = relationParts_.empty() ? Relations::All : Relations::OfParts;
    ShowRelations();
    const auto features = session_.ListFeatures();
    if (std::none_of(features.begin(), features.end(), [](const auto& f) { return f.type == FeatureType::Constraint; })) {
        emit StatusMessage(tr("No constraints or joints hold the parts yet."));
    }
}

void DesktopWorkspace::OnShowBrokenRelations() {
    shownRelations_ = Relations::Broken;
    ShowRelations();
    const auto features = session_.ListFeatures();
    const auto broken = std::count_if(features.begin(), features.end(),
                                      [](const auto& f) { return f.type == FeatureType::Constraint && !f.error.empty(); });
    emit StatusMessage(broken == 0 ? tr("No constraint or joint is broken.")
                                   : tr("%n constraint(s) or joint(s) are broken.", nullptr, static_cast<int>(broken)));
}

void DesktopWorkspace::OnHideRelations() {
    shownRelations_ = Relations::None;
    ShowRelations();
}

void DesktopWorkspace::OnShowFreedom() {
    showsFreedom_ = !showsFreedom_;
    ShowRelations();
    emit StatusMessage(!showsFreedom_     ? tr("Ready")
                       : !HasComponents() ? tr("Only placed parts have degrees of freedom.")
                                          : tr("Blue arrows show where a part can slide, brown ones how it can turn."));
}

void DesktopWorkspace::ShowRelations() {
    std::vector<RelationMarks::Mark> marks;
    std::vector<RelationMarks::Freedom> freedom;
    if (shownRelations_ != Relations::None) {
        for (const auto& f : session_.ListFeatures()) {
            if (f.type != FeatureType::Constraint || !document::IsActive(f)) {
                continue;
            }
            const auto parts = PartsOf(f);
            const bool isWanted = shownRelations_ == Relations::Broken ? !f.error.empty()
                                  : shownRelations_ == Relations::All  ? true
                                                                       : std::any_of(parts.begin(), parts.end(), [&](const auto& body) {
                                                                             return std::find(relationParts_.begin(), relationParts_.end(), body) !=
                                                                                    relationParts_.end();
                                                                         });
            if (!isWanted) {
                continue;
            }
            // At the faces that it holds, or in the middle of a part when they are gone
            std::vector<Vec3> places;
            for (const auto& [body, item] : {std::pair{f.toolBodyId, f.toolFaceId}, std::pair{f.targetBodyId, f.targetFaceId}}) {
                if (const auto held = item.empty() ? kernel::Result<assembly::Datum>{} : document::FindHeldItem(session_, body, item, true)) {
                    places.push_back(held.value.point);
                }
            }
            if (places.empty()) {
                for (const auto& body : session_.ListBodies()) {
                    if (std::find(parts.begin(), parts.end(), body.id) != parts.end()) {
                        places.push_back(MiddleOf(body.bounds));
                    }
                }
            }
            if (places.empty()) {
                continue;
            }
            const Vec3& a = places.front();
            const Vec3& b = places.back();
            marks.push_back({QString::fromStdString(f.id), RelationText(f), IconOf(f), QString::fromStdString(f.error),
                             {0.5 * (a.x + b.x), 0.5 * (a.y + b.y), 0.5 * (a.z + b.z)}});
        }
    }
    if (showsFreedom_ && HasComponents()) {
        const auto state = session_.GetAssemblyState();
        const auto bodies = session_.ListBodies();
        for (const auto& f : session_.ListFeatures()) {
            const auto motions = state.motions.find(f.id);
            const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const auto& each) { return each.id == f.outputBodyId; });
            if (motions == state.motions.end() || motions->second.Count() == 0 || body == bodies.end() || hiddenBodies_.contains(body->id)) {
                continue;
            }
            const auto& box = body->bounds;
            freedom.push_back({MiddleOf(box), std::max({box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z}), motions->second});
        }
    }
    relationMarks_->Show(std::move(marks));
    relationMarks_->ShowFreedom(std::move(freedom));
    if (auto* button = findChild<QToolButton*>(QStringLiteral("freedomButton"))) {
        button->setCheckable(true);
        button->setChecked(showsFreedom_);
    }
}

void DesktopWorkspace::ShowRelationMenu(const QString& featureId, const QPoint& global) {
    const auto f = session_.GetFeature(featureId.toStdString());
    if (!f) {
        return;
    }
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("relationMenu"));
    const auto run = [this](std::function<void()> action) {
        return [this, action = std::move(action)]() { ParameterDialog::RunCommand(this, action); };
    };
    menu.addAction(tr("Edit Feature"), this, [this, featureId]() { EditFeature(featureId); });
    if (!document::DrivenValuesOf(*f).empty()) {
        menu.addAction(tr("Drive..."), this, run([this, featureId]() { DriveConstraint(featureId); }));
    }
    menu.addSeparator();
    menu.addAction(tr("Suppress Feature"), this, run([this, featureId]() { ToggleSuppressed(featureId); }));
    menu.addAction(tr("Delete"), this, run([this, featureId]() { DeleteFeature(featureId); }));
    menu.exec(global);
}

} // namespace spark3d::ui::desktop
