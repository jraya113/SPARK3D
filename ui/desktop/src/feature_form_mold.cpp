// The inputs of the two halves of a mold.
#include "feature_form.hpp"
#include "spark3d/document/sketch_data.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QString>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace param = document::param;

void FeatureForm::MoldSplit() {
    TargetBody(Tr("Select the part to mold"));
    Choice(param::kAxis, "axis", Tr("Mold opens along:"), {Tr("X"), Tr("Y"), Tr("Z")},
           static_cast<int>(document::StandardAxis::Z));
    Check(param::kFlipped, "flipped", Tr("Cavity on the other side"));
    Length(param::kSideMargin, "sideMargin", Tr("Block, beside the part:"), 30.0, 0.1);
    Length(param::kCavityMargin, "cavityMargin", Tr("Block, on the cavity side:"), 30.0, 0.1);
    Length(param::kCoreMargin, "coreMargin", Tr("Block, on the core side:"), 30.0, 0.1);
    Number(param::kShrinkage, "shrinkage", Tr("Shrinkage in percent:"), Unit::Ratio, 0.0, 0.0, 20.0);
    Check(param::kWallsToCore, "wallsToCore", Tr("Straight outer walls in the core"));
    Length(param::kOpening, "opening", Tr("Show opened by:"), 0.0, 0.0);

    auto* openings = Pick("openings", Tr("Slides:"), Tr("Select side faces with openings"), {Kind::Face}, true, true);
    Fill(openings, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    auto* margin = Length(param::kSlideMargin, "slideMargin", Tr("Slide, around the openings:"), 5.0, 0.1);

    // Sketches of straight lines
    auto* runner = panel_.AddChoice(QStringLiteral("runner"), Tr("Runner along:"), {Tr("None")});
    for (const auto& f : workspace_.session_.ListFeatures()) {
        const bool used = !start_.referenceFeatureIds.empty() && f.id == start_.referenceFeatureIds.front();
        const bool usable = f.type == document::FeatureType::Sketch && document::IsActive(f) && f.sketch &&
                            !f.sketch->curves.empty() &&
                            std::all_of(f.sketch->curves.begin(), f.sketch->curves.end(), [](const auto& curve) {
                                return curve.construction || curve.kind == kernel::SketchCurveKind::Line;
                            });
        if (usable || used) {
            runner->addItem(QString::fromStdString(f.name.empty() ? f.id : f.name), QString::fromStdString(f.id));
            if (used) {
                runner->setCurrentIndex(runner->count() - 1);
            }
        }
    }
    auto* diameter = Positive(param::kRunnerDiameter, "runnerDiameter", Tr("Runner diameter:"), 6.0);
    auto* gate = Positive(param::kGateDiameter, "gateDiameter", Tr("Gate diameter:"), 1.5);
    auto* gateLength = Positive(param::kGateLength, "gateLength", Tr("Gate length:"), 2.0);
    auto* nozzle = Positive(param::kNozzle, "nozzle", Tr("Sprue at the outside:"), 4.0);
    OnRead([this, openings, runner](document::FeatureNode& f) {
        f.targetFaceIds = openings->Ids(Kind::Face);
        const auto id = runner->currentData().toString().toStdString();
        const auto& before = start_.referenceFeatureIds;
        if (id.empty()) {
            f.referenceFeatureIds.clear();
        } else if (before.empty() || id != before.front()) {
            f.referenceFeatureIds = {id};
        } else {
            f.referenceFeatureIds = before; // Commands may have given it several sketches.
        }
    });
    OnChange([=, this]() {
        panel_.SetShown(margin, !openings->items.empty());
        for (QWidget* box : {static_cast<QWidget*>(diameter), static_cast<QWidget*>(gate),
                             static_cast<QWidget*>(gateLength), static_cast<QWidget*>(nozzle)}) {
            panel_.SetShown(box, runner->currentIndex() > 0);
        }
    });
}

} // namespace spark3d::ui::desktop
