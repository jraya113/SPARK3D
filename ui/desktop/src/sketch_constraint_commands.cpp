// Constraints and dimensions of the open sketch.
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

bool DesktopWorkspace::RequireSketchSelection() {
    const auto& selection = sketchCanvas_->Selection();
    if (selection.points.empty() && selection.curves.empty()) {
        Refuse(tr("Select lines, circles or points in the sketch first."));
        return false;
    }
    return true;
}

void DesktopWorkspace::OnSketchConstraint(const std::string& id) {
    auto& editor = sketchCanvas_->Editor();
    const auto& tool = ConstraintTools().at(id);
    const auto selection = sketchCanvas_->Selection();
    const std::size_t count = selection.points.size() + selection.curves.size();
    const auto apply = [&]() { return tool.kind ? editor.ConstrainSelection(*tool.kind, selection) : editor.MakeCollinear(selection); };
    // One point is not enough for a level line, although one line is.
    const bool isShort = count < tool.needs || (tool.kind != SketchConstraintKind::Fixed && count == 1 && !selection.points.empty());
    if (!isShort) {
        if (EditedSketch(apply(), tr("Added the constraint."))) {
            sketchCanvas_->ClearSelection();
        } else if (sketchCanvas_->CurrentTool() == Tool::Constrain) {
            sketchCanvas_->ClearSelection(); // Start over with other picks.
        }
        return;
    }
    if (sketchCanvas_->CurrentTool() != Tool::Constrain || constraintTool_ != id) {
        constraintTool_ = id;
        sketchCanvas_->SetTool(Tool::Constrain);
        sketchCanvas_->setFocus();
        emit StatusMessage(tr(tool.request));
    }
}

void DesktopWorkspace::OnSketchPicked() {
    ClearError();
    OnSketchConstraint(constraintTool_);
}

void DesktopWorkspace::OnSketchDimension() {
    if (sketchCanvas_->Selection().points.empty() && sketchCanvas_->Selection().curves.empty()) {
        sketchCanvas_->SetTool(Tool::Dimension);
        sketchCanvas_->setFocus();
    } else if (!AskDimension()) {
        Refuse(tr("Select what to measure first: a line, a circle, an arc, two points, two lines, or a point and a line."));
    }
}

bool DesktopWorkspace::AskDimension() {
    auto& editor = sketchCanvas_->Editor();
    auto dimension = editor.DimensionOf(sketchCanvas_->Selection());
    if (!dimension) {
        return false;
    }
    const bool isAngle = dimension->constraint.kind == SketchConstraintKind::Angle;
    ParameterDialog dlg(tr("Dimension"), this);
    dlg.SetEvaluator(FormulaEvaluator());
    const QString label = QString::fromStdString(dimension->label) + QStringLiteral(":");
    auto* value =
        isAngle ? dlg.AddAngle(QStringLiteral("value"), label, dimension->constraint.value, 0.01, 179.99)
                : dlg.AddLength(QStringLiteral("value"), label, dimension->constraint.value, 0.01, kReach);
    sketchCanvas_->OfferNames([value](const QString& name) { value->TakeName(name); });
    const bool accepted = dlg.Run();
    sketchCanvas_->OfferNames({});
    if (!accepted) {
        return true;
    }
    dimension->constraint.value = value->value();
    dimension->constraint.formula = value->Formula().toStdString();
    if (EditedSketch(sketchCanvas_->AddSize(dimension->constraint), tr("Added the dimension. Double-click it to change it."))) {
        sketchCanvas_->ClearSelection();
    }
    return true;
}

void DesktopWorkspace::OnEditDimension(int constraintId) {
    auto& editor = sketchCanvas_->Editor();
    const auto& all = editor.Data().constraints;
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == constraintId; });
    if (found == all.end()) {
        return;
    }
    ParameterDialog dlg(tr("Dimension"), this);
    dlg.SetEvaluator(FormulaEvaluator());
    auto* value =
        found->kind == SketchConstraintKind::Angle
            ? dlg.AddAngle(QStringLiteral("value"), tr("Angle:"), found->value, 0.01, 179.99)
            : dlg.AddLength(QStringLiteral("value"), tr("Size:"), found->value, 0.01, kReach);
    if (!found->formula.empty()) {
        value->SetFormula(QString::fromStdString(found->formula));
    }
    sketchCanvas_->OfferNames([value](const QString& name) { value->TakeName(name); }, constraintId);
    const bool accepted = dlg.Run();
    sketchCanvas_->OfferNames({});
    if (accepted) {
        EditedSketch(sketchCanvas_->SetSize(constraintId, value->value(), value->Formula().toStdString()),
                     tr("Changed the dimension."));
    }
}

std::string DesktopWorkspace::ResizeSketch(document::FeatureNode& sketch, int constraint, double value, const std::string& formula) {
    sketch::SketchEditor editor(*sketch.sketch);
    if (const std::string error = editor.SetDimension(constraint, value, formula); !error.empty()) {
        return error;
    }
    sketch.sketch = std::make_shared<const document::SketchData>(editor.Data());
    return {};
}

} // namespace spark3d::ui::desktop
