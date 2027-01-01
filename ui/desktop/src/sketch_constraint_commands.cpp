// Constraints and dimensions of the open sketch.
#include "sketch_constraint_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "sketch_canvas.hpp"
#include "sketch_command_parts.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

using namespace detail;
using document::SketchConstraintKind;
using Tool = SketchCanvas::Tool;

void SketchConstraintCommands::OnSketchConstraint(const std::string& id) {
    auto& editor = workspace_.sketchCanvas_->Editor();
    const auto& tool = ConstraintTools().at(id);
    const auto selection = workspace_.sketchCanvas_->Selection();
    const std::size_t count = selection.points.size() + selection.curves.size();
    const auto apply = [&]() { return tool.kind ? editor.ConstrainSelection(*tool.kind, selection) : editor.MakeCollinear(selection); };
    // One point is not enough for a level line, although one line is.
    const bool isShort = count < tool.needs || (tool.kind != SketchConstraintKind::Fixed && count == 1 && !selection.points.empty());
    if (!isShort) {
        if (workspace_.EditedSketch(apply(), tr("Added the constraint."))) {
            workspace_.sketchCanvas_->ClearSelection();
        } else if (workspace_.sketchCanvas_->CurrentTool() == Tool::Constrain) {
            workspace_.sketchCanvas_->ClearSelection(); // Start over with other picks.
        }
        return;
    }
    if (workspace_.sketchCanvas_->CurrentTool() != Tool::Constrain || constraintTool_ != id) {
        constraintTool_ = id;
        workspace_.sketchCanvas_->SetTool(Tool::Constrain);
        workspace_.sketchCanvas_->setFocus();
        emit workspace_.StatusMessage(DesktopWorkspace::tr(tool.request));
    }
}

void SketchConstraintCommands::OnSketchPicked() {
    workspace_.ClearError();
    OnSketchConstraint(constraintTool_);
}

void SketchConstraintCommands::OnSketchDimension() {
    if (workspace_.sketchCanvas_->Selection().points.empty() && workspace_.sketchCanvas_->Selection().curves.empty()) {
        workspace_.sketchCanvas_->SetTool(Tool::Dimension);
        workspace_.sketchCanvas_->setFocus();
    } else if (!AskDimension()) {
        workspace_.Refuse(tr("Select what to measure first: a line, a circle, an arc, two points, two lines, or a point and a line."));
    }
}

bool SketchConstraintCommands::AskDimension() {
    auto& editor = workspace_.sketchCanvas_->Editor();
    auto dimension = editor.DimensionOf(workspace_.sketchCanvas_->Selection());
    if (!dimension) {
        return false;
    }
    const bool isAngle = dimension->constraint.kind == SketchConstraintKind::Angle;
    ParameterDialog dlg(tr("Dimension"), &workspace_);
    dlg.SetEvaluator(workspace_.FormulaEvaluator());
    const QString label = QString::fromStdString(dimension->label) + QStringLiteral(":");
    auto* value =
        isAngle ? dlg.AddAngle(QStringLiteral("value"), label, dimension->constraint.value, 0.01, 179.99)
                : dlg.AddLength(QStringLiteral("value"), label, dimension->constraint.value, 0.01, kReach);
    workspace_.sketchCanvas_->OfferNames([value](const QString& name) { value->TakeName(name); });
    const bool accepted = dlg.Run();
    workspace_.sketchCanvas_->OfferNames({});
    if (!accepted) {
        return true;
    }
    dimension->constraint.value = value->value();
    dimension->constraint.formula = value->Formula().toStdString();
    if (workspace_.EditedSketch(workspace_.sketchCanvas_->AddSize(dimension->constraint), tr("Added the dimension. Double-click it to change it."))) {
        workspace_.sketchCanvas_->ClearSelection();
    }
    return true;
}

void SketchConstraintCommands::OnEditDimension(int constraintId) {
    auto& editor = workspace_.sketchCanvas_->Editor();
    const auto& all = editor.Data().constraints;
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == constraintId; });
    if (found == all.end()) {
        return;
    }
    ParameterDialog dlg(tr("Dimension"), &workspace_);
    dlg.SetEvaluator(workspace_.FormulaEvaluator());
    auto* value =
        found->kind == SketchConstraintKind::Angle
            ? dlg.AddAngle(QStringLiteral("value"), tr("Angle:"), found->value, 0.01, 179.99)
            : dlg.AddLength(QStringLiteral("value"), tr("Size:"), found->value, 0.01, kReach);
    if (!found->formula.empty()) {
        value->SetFormula(QString::fromStdString(found->formula));
    }
    workspace_.sketchCanvas_->OfferNames([value](const QString& name) { value->TakeName(name); }, constraintId);
    const bool accepted = dlg.Run();
    workspace_.sketchCanvas_->OfferNames({});
    if (accepted) {
        workspace_.EditedSketch(workspace_.sketchCanvas_->SetSize(constraintId, value->value(), value->Formula().toStdString()),
                                tr("Changed the dimension."));
    }
}

} // namespace spark3d::ui::desktop
