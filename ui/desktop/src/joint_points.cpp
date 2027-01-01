// Planes, axes and points that a pick field takes, and Assemble.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assemble_tool.hpp"
#include "numbered_name.hpp"
#include "parameter_dialog.hpp"
#include "point_snap.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QTimer>

#include <algorithm>
#include <iterator>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using viewport::SelectionInfo;
using viewport::SelectionKind;

SelectionInfo DesktopWorkspace::DatumItem(const std::string& itemId) const {
    const std::string body = document::BodyOfItem(itemId);
    return {SelectionKind::Datum, body, itemId, -1, DatumName(itemId).toStdString()};
}

QString DesktopWorkspace::DatumName(const std::string& itemId) const {
    static const std::map<std::string, const char*, std::less<>> kOrigin{
        {"origin/yz", QT_TR_NOOP("YZ Plane")}, {"origin/xz", QT_TR_NOOP("XZ Plane")}, {"origin/xy", QT_TR_NOOP("XY Plane")},
        {"origin/x", QT_TR_NOOP("X Axis")},    {"origin/y", QT_TR_NOOP("Y Axis")},    {"origin/z", QT_TR_NOOP("Z Axis")},
        {"origin/center", QT_TR_NOOP("Center Point")}};
    const std::string body = document::BodyOfItem(itemId);
    const std::string id = body.empty() ? itemId : itemId.substr(document::PartDatumId(body, {}).size());
    QString name;
    if (const auto known = kOrigin.find(id); known != kOrigin.end()) {
        name = tr(known->second);
    } else if (body.empty()) {
        const auto feature = session_.GetFeature(id);
        name = QString::fromStdString(feature ? feature->name : id);
    } else {
        const auto features = session_.ListFeatures();
        const auto* placed = document::ComponentOfBody(features, body).component;
        name = QString::fromStdString(id);
        if (placed && placed->component) {
            for (const auto& each : placed->component->workFeatures) {
                name = each.id == id ? QString::fromStdString(each.name) : name;
            }
        }
    }
    return body.empty() ? name : tr("%1 of %2").arg(name, NameOfPart(body));
}

bool DesktopWorkspace::TakeDatum(const std::string& itemId) {
    if (assembleTool_->IsRunning()) {
        assembleTool_->Pick(DatumItem(itemId), pressedAt_.toPoint());
        return true;
    }
    auto* panel = ParameterDialog::Current();
    if (!panel || !panel->ActiveField() || !panel->ActiveField()->Takes(SelectionKind::Datum)) {
        return false;
    }
    panel->TakeSelection({DatumItem(itemId)});
    panel->RefreshPicks();
    ShowPrompt();
    return true;
}

void DesktopWorkspace::BuildAssembleTool() {
    assembleTool_ = new AssembleTool(
        {[this](const SelectionInfo& first, const SelectionInfo& second) {
             const auto a = document::FindHeldItem(session_, first.bodyId, first.subId, false);
             const auto b = document::FindHeldItem(session_, second.bodyId, second.subId, false);
             return a && b ? document::SuggestConstraint(a.value, b.value) : document::ConstraintKind::Mate;
         },
         [this](const document::FeatureNode& constraint) {
             auto named = constraint;
             named.name = NumberedName(constraint.name, session_.ListFeatures());
             const auto result = session_.AddFeature(named);
             if (!result.ok) {
                 return QString::fromStdString(result.error);
             }
             Report(result, {});
             assembled_ = session_.ContentId();
             QTimer::singleShot(0, this, &DesktopWorkspace::HintToGround); // After the message of the tool
             return QString();
         },
         [this]() {
             if (session_.ContentId() == assembled_) {
                 ExecuteRegistryCommand(QStringLiteral("edit.undo"));
             }
         },
         [this](const std::vector<SelectionInfo>& items) {
             if (viewport_) {
                 std::vector<SelectionInfo> drawn;
                 std::copy_if(items.begin(), items.end(), std::back_inserter(drawn), [](const auto& item) { return item.kind != SelectionKind::Datum; });
                 showingPicks_ = true;
                 viewport_->SetSelectedItems(drawn);
                 showingPicks_ = false;
             }
         },
         [this]() {
             if (!viewport_) {
                 return;
             }
             if (assembleTool_->IsRunning()) {
                 viewport_->SetWindowSelect(false);
                 viewport_->SetSelectionFilter(viewport::SelectionFilter::FacesAndEdges);
                 viewport_->SetAnnotationsPickable(false);
                 viewport_->SetDatumsPickable(true);
                 UpdateBodyDrags();
                 viewport_->setFocus();
             } else {
                 snap_->HideSnap();
                 ResetPicking();
             }
         }},
        viewportHost_);
    connect(assembleTool_, &AssembleTool::Message, this, &DesktopWorkspace::StatusMessage);
}

void DesktopWorkspace::OnAssemble() {
    if (!HasComponents() || !viewport_ || session_.ListBodies().size() < 2) {
        Refuse(tr("Place at least 2 parts first."));
        return;
    }
    FinishTools();
    LeaveExplodedView();
    assembleTool_->SetUnit(Unit());
    assembleTool_->Start();
}

} // namespace spark3d::ui::desktop
