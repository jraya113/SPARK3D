#include "parameter_dialog.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr double kReach = 100000.0;

} // namespace

bool DesktopWorkspace::HasSketch() const {
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(),
                       [](const auto& f) { return f.type == document::FeatureType::Sketch; });
}

QComboBox* DesktopWorkspace::AddSketchChoice(ParameterDialog& dialog) const {
    dialog.SetSection(ParameterDialog::Section::Input);
    auto* choice = dialog.AddChoice(QStringLiteral("sketch"), tr("Sketch:"), {});
    dialog.SetSection(ParameterDialog::Section::Behavior);
    AddReferences(choice, document::FeatureType::Sketch);
    const int last = choice->findData(QString::fromStdString(lastSketchId_));
    choice->setCurrentIndex(last >= 0 ? last : choice->count() - 1);
    return choice;
}

DesktopWorkspace::ResultChoice DesktopWorkspace::AddResultChoice(
    ParameterDialog& dialog, const QComboBox* sketches) const {
    ResultChoice out;
    dialog.SetSection(ParameterDialog::Section::Output);
    out.operation = dialog.AddChoice(QStringLiteral("operation"), tr("Result:"), {tr("New body")});
    const auto bodies = session_.ListBodies();
    if (bodies.empty()) {
        return out;
    }
    out.operation->addItems({tr("Join to a body"), tr("Cut from a body"), tr("Keep the overlap with a body")});
    QStringList names;
    for (const auto& body : bodies) {
        names << QString::fromStdString(body.id);
    }
    out.body = dialog.AddChoice(QStringLiteral("body"), tr("Body:"), names);
    if (const auto f = session_.GetFeature(sketches->currentData().toString().toStdString())) {
        if (const int on = out.body->findText(QString::fromStdString(f->targetBodyId)); on >= 0) {
            out.body->setCurrentIndex(on);
            out.operation->setCurrentIndex(1); // A sketch on a face usually adds to that body.
        }
    }
    return out;
}

void DesktopWorkspace::ResultChoice::ApplyTo(document::FeatureNode& f) const {
    if (operation->currentIndex() == 0 || !body) {
        return;
    }
    f.targetBodyId = body->currentText().toStdString();
    f.booleanOp = operation->currentIndex() == 1   ? kernel::BooleanOp::Fuse
                  : operation->currentIndex() == 2 ? kernel::BooleanOp::Cut
                                                   : kernel::BooleanOp::Common;
}

void DesktopWorkspace::OnExtrude() {
    if (selection_.kind == viewport::SelectionKind::Face) {
        OnPushPullSelected();
        return;
    }
    if (!HasSketch()) {
        OnPushPullSelected(); // Asks for a face to move, because there is nothing to extrude.
        return;
    }
    ParameterDialog dlg(tr("Extrude"), this);
    const auto* sketches = AddSketchChoice(dlg);
    const auto* distance = dlg.AddLength(QStringLiteral("distance"), tr("Distance:"), 10.0, 0.01, kReach);
    auto* side = dlg.AddChoice(QStringLiteral("side"), tr("Direction:"),
                               {tr("Out of the sketch plane"), tr("Into the sketch plane"), tr("Both ways")});
    const auto result = AddResultChoice(dlg, sketches);
    // Cuts go into the face that the sketch lies on.
    connect(result.operation, &QComboBox::currentIndexChanged, side,
            [side](int operation) { side->setCurrentIndex(operation >= 2 ? 1 : 0); });
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::ExtrudeSketch, "Extrude");
    f.referenceFeatureId = sketches->currentData().toString().toStdString();
    f.parameters = {{document::param::kDistance, distance->value()},
                    {document::param::kSide, static_cast<double>(side->currentIndex())}};
    result.ApplyTo(f);
    Commit(f, tr("Extruded the sketch by %1 mm.").arg(distance->value()));
}

void DesktopWorkspace::OnRevolveSketch() {
    ParameterDialog dlg(tr("Revolve"), this);
    const auto* sketches = AddSketchChoice(dlg);
    auto* axis = dlg.AddChoice(QStringLiteral("axis"), tr("Around:"), {});
    const auto listAxes = [this, sketches, axis]() {
        axis->clear();
        axis->addItem(tr("Vertical axis of the sketch"), document::kSketchAxisV);
        axis->addItem(tr("Horizontal axis of the sketch"), document::kSketchAxisU);
        const auto f = session_.GetFeature(sketches->currentData().toString().toStdString());
        if (!f || !f->sketch) {
            return;
        }
        int number = 0;
        for (const auto& curve : f->sketch->curves) {
            if (curve.kind != kernel::SketchCurveKind::Line) {
                continue;
            }
            const auto ends = document::GeometryOf(*f->sketch, curve).points;
            axis->addItem((curve.construction ? tr("Construction line %1 (%2, %3) to (%4, %5)")
                                              : tr("Line %1 (%2, %3) to (%4, %5)"))
                              .arg(++number)
                              .arg(ends[0].u, 0, 'f', 1)
                              .arg(ends[0].v, 0, 'f', 1)
                              .arg(ends[1].u, 0, 'f', 1)
                              .arg(ends[1].v, 0, 'f', 1),
                          curve.id);
            if (curve.construction && !curve.fixed && axis->currentIndex() == 0) {
                axis->setCurrentIndex(axis->count() - 1); // Most likely drawn to be the axis
            }
        }
    };
    listAxes();
    connect(sketches, &QComboBox::currentIndexChanged, axis, listAxes);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle:"), 360.0, 0.1, 360.0);
    const auto result = AddResultChoice(dlg, sketches);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::RevolveSketch, "Revolve");
    f.referenceFeatureId = sketches->currentData().toString().toStdString();
    f.parameters = {{document::param::kAngleDeg, angle->value()},
                    {document::param::kAxisLine, axis->currentData().toDouble()}};
    result.ApplyTo(f);
    Commit(f, tr("Revolved the sketch by %1 deg.").arg(angle->value()));
}

} // namespace spark3d::ui::desktop
