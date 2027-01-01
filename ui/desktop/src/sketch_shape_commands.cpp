// Commands that make or change curves of the open sketch, with a panel.
#include "sketch_shape_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "sketch_canvas.hpp"
#include "sketch_command_parts.hpp"
#include "spark3d/document/feature_params.hpp"
#include "text_outlines.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using sketch::EditError;
using sketch::SketchSelection;
using Tool = SketchCanvas::Tool;

namespace {

/// The middle of what is selected, so that turning and scaling keep it in place.
kernel::Vec2 CenterOf(const document::SketchData& sketch, const SketchSelection& selection) {
    double low[2] = {1.0e300, 1.0e300};
    double high[2] = {-1.0e300, -1.0e300};
    const auto include = [&](const kernel::Vec2& p) {
        low[0] = std::min(low[0], p.u);
        low[1] = std::min(low[1], p.v);
        high[0] = std::max(high[0], p.u);
        high[1] = std::max(high[1], p.v);
    };
    for (const int id : selection.points) {
        include(document::FindPoint(sketch, id)->at);
    }
    for (const int id : selection.curves) {
        for (const auto& p : kernel::SampleCurve(document::GeometryOf(sketch, *document::FindCurve(sketch, id)))) {
            include(p);
        }
    }
    return {0.5 * (low[0] + high[0]), 0.5 * (low[1] + high[1])};
}

} // namespace

void SketchShapeCommands::OnSketchPolygon() {
    ParameterDialog dlg(tr("Polygon"), &workspace_);
    const auto* sides = dlg.AddCount(QStringLiteral("sides"), tr("Number of sides:"), workspace_.sketchCanvas_->Polygon().sides, 3, 120);
    auto* fit = dlg.AddChoice(QStringLiteral("fit"), tr("Circle through:"), {tr("The corners (inscribed)"), tr("The middles of the sides (circumscribed)")});
    fit->setCurrentIndex(workspace_.sketchCanvas_->Polygon().circumscribed ? 1 : 0);
    if (dlg.Run()) {
        workspace_.sketchCanvas_->SetPolygon(sides->value(), fit->currentIndex() == 1);
        workspace_.sketchCanvas_->SetTool(Tool::Polygon);
        workspace_.sketchCanvas_->setFocus();
    }
    workspace_.UpdateSketchButtons();
}

void SketchShapeCommands::OnSketchCorner(bool round) {
    ParameterDialog dlg(round ? tr("Sketch Fillet") : tr("Sketch Chamfer"), &workspace_);
    dlg.SetEvaluator(workspace_.FormulaEvaluator());
    const auto* size = dlg.AddLength(QStringLiteral("size"), round ? tr("Radius:") : tr("Distance:"),
                                     workspace_.sketchCanvas_->CornerSize(), 0.01, kReach);
    if (!dlg.Run()) {
        workspace_.UpdateSketchButtons();
        return;
    }
    workspace_.sketchCanvas_->SetCornerSize(size->value());
    // Corners that are selected already are done at once. Otherwise the user clicks them next.
    const auto corners = workspace_.sketchCanvas_->Selection().points;
    if (corners.empty()) {
        workspace_.sketchCanvas_->SetTool(round ? Tool::Fillet : Tool::Chamfer);
    } else if (workspace_.sketchCanvas_->CutCorners(corners, round)) {
        workspace_.sketchCanvas_->ClearSelection();
    }
    workspace_.sketchCanvas_->setFocus();
    workspace_.UpdateSketchButtons();
}

void SketchShapeCommands::OnSketchText(int textId, const std::function<int()>& place) {
    auto& editor = workspace_.sketchCanvas_->Editor();
    const auto& texts = editor.Data().texts;
    const auto found = std::find_if(texts.begin(), texts.end(), [&](const auto& t) { return t.id == textId; });
    document::SketchText text;
    if (found != texts.end()) {
        text = *found;
    } else if (!place) {
        return;
    }
    ParameterDialog dlg(tr("Text"), &workspace_);
    const auto* words = dlg.AddText(QStringLiteral("text"), tr("Text:"), QString::fromStdString(text.text));
    const QString usual = text.font.empty() ? QFontInfo(workspace_.font()).family() : QString::fromStdString(text.font);
    auto* family = dlg.AddChoice(QStringLiteral("font"), tr("Font:"), QFontDatabase::families());
    if (family->findText(usual) < 0) {
        family->addItem(usual); // The font of a file from another computer
    }
    family->setCurrentText(usual);
    const auto* height = dlg.AddLength(QStringLiteral("height"), tr("Height of capitals:"), text.height, 0.1, 10000.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle:"), text.angleDegrees, -360.0, 360.0);
    dlg.SetCheck([&]() { return words->text().trimmed().isEmpty() ? tr("Enter a text.") : QString(); });
    if (!dlg.Run()) {
        return;
    }
    const std::string oldText = std::exchange(text.text, words->text().toStdString());
    const std::string oldFont = std::exchange(text.font, family->currentText().toStdString());
    const double oldHeight = std::exchange(text.height, height->value());
    text.angleDegrees = angle->value();
    // Keep the saved outlines when only the angle changes, because the font may be missing here.
    if (text.outlines.empty() || oldText != text.text || oldFont != text.font || oldHeight != text.height) {
        text.outlines = TextOutlines(words->text(), family->currentText(), text.height);
    }
    workspace_.EditedSketch(editor.Edit([&]() -> EditError {
        if (place) {
            text.anchor = place();
        }
        return editor.SetText(text);
    }),
                            place ? tr("Added the text. Double-click it to change it.") : tr("Changed the text."));
}

void SketchShapeCommands::OnSketchEquation(int curveId) {
    using Kind = document::CurveEquation::Kind;
    auto& editor = workspace_.sketchCanvas_->Editor();
    const auto* drawn = document::FindCurve(editor.Data(), curveId);
    document::CurveEquation equation = drawn ? drawn->equation
                                             : document::CurveEquation{Kind::Parametric, "10 * t", "5 * sin(2 * pi * t)", "0", "1"};
    ParameterDialog dlg(tr("Equation Curve"), &workspace_);
    auto* kind = dlg.AddChoice(QStringLiteral("kind"), tr("Given by:"), {tr("x(t) and y(t)"), tr("Radius and angle, r(t) and a(t)"), tr("y(x)")});
    kind->setCurrentIndex(static_cast<int>(equation.kind));
    auto* first = dlg.AddText(QStringLiteral("first"), tr("x(t) in mm, or r(t):"), QString::fromStdString(equation.first));
    const auto* second = dlg.AddText(QStringLiteral("second"), tr("y in mm, or a(t) in degrees:"), QString::fromStdString(equation.second));
    const auto* from = dlg.AddText(QStringLiteral("from"), tr("Start of t or x:"), QString::fromStdString(equation.from));
    const auto* to = dlg.AddText(QStringLiteral("to"), tr("End of t or x:"), QString::fromStdString(equation.to));
    dlg.AddNote(QStringLiteral("note"))->setText(tr("Formulas may use parameters, sin, cos, sqrt, exp and pi. sin and cos take radians."));
    const auto typed = [&]() {
        const auto text = [](const QLineEdit* line) { return line->text().trimmed().toStdString(); };
        return document::CurveEquation{static_cast<Kind>(kind->currentIndex()), text(first), text(second), text(from), text(to)};
    };
    const auto enable = [first](int index) { first->setEnabled(index != static_cast<int>(Kind::Explicit)); };
    enable(kind->currentIndex());
    connect(kind, &QComboBox::currentIndexChanged, first, enable);
    dlg.SetCheck([&]() {
        const auto places = workspace_.session_.EvaluateCurve(typed());
        return places ? QString() : QString::fromStdString(places.error);
    });
    if (!dlg.Run()) {
        return;
    }
    equation = typed();
    const auto places = workspace_.session_.EvaluateCurve(equation);
    if (!places) {
        workspace_.Refuse(QString::fromStdString(places.error));
        return;
    }
    workspace_.EditedSketch(editor.SetEquation(curveId, equation, places.value, workspace_.sketchCanvas_->ConstructionMode()),
                            drawn ? tr("Changed the curve.") : tr("Added the curve. Double-click it to change its equation."));
}

void SketchShapeCommands::OnSketchOffset() {
    if (!workspace_.RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Offset"), &workspace_);
    const auto* distance = dlg.AddLength(QStringLiteral("distance"), tr("Distance (negative goes inwards):"), 5.0, -1000.0, 1000.0);
    if (dlg.Run()) {
        workspace_.EditedSketch(workspace_.sketchCanvas_->Editor().Offset(workspace_.sketchCanvas_->Selection().curves, distance->value()),
                                tr("Added the offset curves."));
    }
}

void SketchShapeCommands::OnSketchMove(bool copyByDefault) {
    if (!workspace_.RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Move or Copy"), &workspace_);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("To the right:"), 10.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Up:"), 0.0, -kReach, kReach);
    auto* copy = dlg.AddChoice(QStringLiteral("copy"), tr("Original:"), {tr("Move it"), tr("Keep it and add a copy")});
    copy->setCurrentIndex(copyByDefault ? 1 : 0);
    if (!dlg.Run()) {
        return;
    }
    sketch::SketchTransform t;
    t.shift = {u->value(), v->value()};
    workspace_.EditedSketch(workspace_.sketchCanvas_->Editor().Transform(workspace_.sketchCanvas_->Selection(), t, copy->currentIndex() == 1),
                            copy->currentIndex() == 1 ? tr("Copied the selection.") : tr("Moved the selection."));
}

void SketchShapeCommands::OnSketchStretch() {
    if (!workspace_.RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Stretch"), &workspace_);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("To the right:"), 10.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Up:"), 0.0, -kReach, kReach);
    if (dlg.Run()) {
        workspace_.EditedSketch(workspace_.sketchCanvas_->Editor().Stretch(workspace_.sketchCanvas_->Selection(), {u->value(), v->value()}),
                                tr("Stretched the sketch. Sizes in between follow."));
    }
}

void SketchShapeCommands::OnSketchAutoDimension() {
    auto& editor = workspace_.sketchCanvas_->Editor();
    ParameterDialog dlg(tr("Auto Dimension"), &workspace_);
    const auto* dimensions = dlg.AddCheck(QStringLiteral("dimensions"), tr("Dimensions"), true);
    const auto* constraints = dlg.AddCheck(QStringLiteral("constraints"), tr("Constraints"), true);
    const auto* center = dlg.AddCheck(QStringLiteral("center"), tr("Place from the center point"), true);
    const auto& picked = workspace_.sketchCanvas_->Selection();
    dlg.AddNote(QStringLiteral("note"))
        ->setText(picked.points.empty() && picked.curves.empty() ? tr("Applies to the whole sketch.") : tr("Applies to what is selected."));
    if (!dlg.Run()) {
        return;
    }
    int added = 0;
    const auto error = editor.AutoDimension(workspace_.sketchCanvas_->Selection(), {constraints->isChecked(), dimensions->isChecked(), center->isChecked()}, &added);
    if (workspace_.EditedSketch(error, {})) {
        const int left = editor.WaysToMove();
        emit workspace_.StatusMessage(editor.IsFullyConstrained() ? tr("Added %1. The sketch is fully constrained.").arg(added)
                                                                  : tr("Added %1. The sketch can still move in %2 ways.").arg(added).arg(left));
    }
}

void SketchShapeCommands::OnSketchRotate() {
    if (!workspace_.RequireSketchSelection()) {
        return;
    }
    const auto center = CenterOf(workspace_.sketchCanvas_->Editor().Data(), workspace_.sketchCanvas_->Selection());
    ParameterDialog dlg(tr("Rotate or Scale"), &workspace_);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle:"), 45.0, -360.0, 360.0);
    const auto* scale = dlg.AddRatio(QStringLiteral("scale"), tr("Scale:"), 1.0, 0.01, 100.0);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("Around X:"), center.u, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Around Y:"), center.v, -kReach, kReach);
    const auto* copy = dlg.AddChoice(QStringLiteral("copy"), tr("Original:"), {tr("Change it"), tr("Keep it and add a copy")});
    if (!dlg.Run()) {
        return;
    }
    const sketch::SketchTransform t{{}, {u->value(), v->value()}, angle->value(), scale->value()};
    workspace_.EditedSketch(workspace_.sketchCanvas_->Editor().Transform(workspace_.sketchCanvas_->Selection(), t, copy->currentIndex() == 1),
                            tr("Rotated or scaled the selection."));
}

void SketchShapeCommands::OnSketchPatternRectangular() {
    if (!workspace_.RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Rectangular Pattern"), &workspace_);
    const auto* columns = dlg.AddCount(QStringLiteral("countX"), tr("Columns:"), 3, 1, 100);
    const auto* wide = dlg.AddLength(QStringLiteral("spacingX"), tr("Column spacing:"), 20.0, -kReach, kReach);
    const auto* rows = dlg.AddCount(QStringLiteral("countY"), tr("Rows:"), 1, 1, 100);
    const auto* tall = dlg.AddLength(QStringLiteral("spacingY"), tr("Row spacing:"), 20.0, -kReach, kReach);
    if (dlg.Run()) {
        workspace_.EditedSketch(workspace_.sketchCanvas_->Editor().PatternRectangular(workspace_.sketchCanvas_->Selection(), columns->value(), rows->value(),
                                                                                      wide->value(), tall->value()),
                                tr("Added the pattern."));
    }
}

void SketchShapeCommands::OnSketchPatternCircular() {
    if (!workspace_.RequireSketchSelection()) {
        return;
    }
    ParameterDialog dlg(tr("Circular Pattern"), &workspace_);
    const auto* count = dlg.AddCount(QStringLiteral("count"), tr("Copies in all:"), 6, 2, 360);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Total angle:"), 360.0, -360.0, 360.0);
    const auto* u = dlg.AddLength(QStringLiteral("x"), tr("Center X:"), 0.0, -kReach, kReach);
    const auto* v = dlg.AddLength(QStringLiteral("y"), tr("Center Y:"), 0.0, -kReach, kReach);
    if (dlg.Run()) {
        workspace_.EditedSketch(workspace_.sketchCanvas_->Editor().PatternCircular(workspace_.sketchCanvas_->Selection(), {u->value(), v->value()},
                                                                                   count->value(), angle->value()),
                                tr("Added the pattern."));
    }
}

} // namespace spark3d::ui::desktop
