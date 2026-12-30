// The inputs of the two halves of a mold.
#include "feature_form.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/mold_base.hpp"
#include "spark3d/kernel/ejector_pins.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QPointF>
#include <QString>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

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

    auto* columns = Count(param::kCountX, "columns", Tr("Parts beside each other:"), 1);
    auto* columnGap = Positive(param::kColumnGap, "columnGap", Tr("Distance between them:"), 20.0);
    auto* turned = Check(param::kTurned, "turned", Tr("Turn every second one around"));
    auto* rows = Count(param::kCountY, "rows", Tr("Rows of parts:"), 1);
    auto* rowGap = Positive(param::kRowGap, "rowGap", Tr("Distance between the rows:"), 20.0);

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
        panel_.SetShown(columnGap, columns->value() > 1.0);
        panel_.SetShown(turned, columns->value() > 1.0);
        panel_.SetShown(rowGap, rows->value() > 1.0);
        for (QWidget* box : {static_cast<QWidget*>(diameter), static_cast<QWidget*>(gate),
                             static_cast<QWidget*>(gateLength), static_cast<QWidget*>(nozzle)}) {
            panel_.SetShown(box, runner->currentIndex() > 0);
        }
    });
}

void FeatureForm::FollowMold(PickField* piece, QComboBox* axis, QCheckBox* flipped) {
    if (!IsNew()) {
        return; // It says what it wants.
    }
    const auto last = std::make_shared<std::string>();
    OnChange([this, piece, axis, flipped, last]() {
        const auto id = piece->BodyId();
        if (id == *last) {
            return;
        }
        *last = id;
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (f.type != FeatureType::MoldSplit || !document::IsActive(f) || f.outputBodyId.empty() || !id.starts_with(f.outputBodyId)) {
                continue;
            }
            const auto rest = id.substr(f.outputBodyId.size());
            if (!rest.empty() && rest != ".core") {
                continue; // A slide, or a body with a longer number
            }
            const auto value = [&](const char* name, int otherwise) {
                const auto it = f.parameters.find(name);
                return it == f.parameters.end() ? otherwise : static_cast<int>(it->second);
            };
            const bool opensDown = value(param::kFlipped, 0) != 0;
            axis->setCurrentIndex(value(param::kAxis, static_cast<int>(document::StandardAxis::Z)));
            flipped->setChecked(rest.empty() ? !opensDown : opensDown);
        }
    });
}

void FeatureForm::MoldCooling() {
    auto* piece = TargetBody(Tr("Select the cavity or the core"));
    auto* way = panel_.AddChoice(QStringLiteral("way"), Tr("Bores:"), {Tr("Straight through, behind the part"), Tr("Lines of a sketch")});
    auto* sketch = SketchChoice("sketch", Tr("Sketch:"), Shape::Open, start_.referenceFeatureId);
    way->setCurrentIndex(start_.referenceFeatureId.empty() ? 0 : 1);
    auto* axis = Choice(param::kAxis, "axis", Tr("Mold opens along:"), {Tr("X"), Tr("Y"), Tr("Z")}, static_cast<int>(document::StandardAxis::Z));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("The part is on the lower side"));
    auto* along = Choice(param::kAxis2, "along", Tr("Bores run along:"), {Tr("X"), Tr("Y"), Tr("Z")}, static_cast<int>(document::StandardAxis::X));
    auto* count = Count(param::kCount, "count", Tr("Number of bores:"), 2);
    Positive(param::kDiameter, "diameter", Tr("Diameter:"), 8.0);
    Positive(param::kWall, "wall", Tr("Steel to the part, at least:"), 10.0);
    Choice(param::kFitting, "fitting", Tr("Thread for fittings:"),
           {Tr("None"), QStringLiteral("G 1/8"), QStringLiteral("G 1/4"), QStringLiteral("G 3/8"), QStringLiteral("G 1/2")},
           static_cast<int>(document::CoolingFitting::None));
    OnRead([way, sketch](document::FeatureNode& f) {
        f.referenceFeatureId = way->currentIndex() == 1 ? sketch->currentData().toString().toStdString() : std::string();
    });
    FollowMold(piece, axis, flipped);
    OnChange([=, this]() {
        const bool drawn = way->currentIndex() == 1;
        panel_.SetShown(sketch, drawn);
        panel_.SetShown(along, !drawn);
        panel_.SetShown(count, !drawn);
        if (along->currentIndex() == axis->currentIndex()) {
            along->setCurrentIndex(axis->currentIndex() == 0 ? 1 : 0);
        }
    });
}

void FeatureForm::EjectorPins() {
    auto* core = TargetBody(Tr("Select the core"));
    auto* way = panel_.AddChoice(QStringLiteral("way"), Tr("Places:"), {Tr("Found under the part"), Tr("Points of a sketch")});
    auto* sketch = SketchChoice("sketch", Tr("Sketch:"), Shape::Points, start_.referenceFeatureId);
    way->setCurrentIndex(start_.referenceFeatureId.empty() ? 0 : 1);
    auto* cavity = Pick("cavity", Tr("Cavity:"), Tr("Select the cavity half"), {Kind::Body}, false, true);
    if (!start_.toolBodyId.empty()) {
        Fill(cavity, Kind::Body, {}, {start_.toolBodyId});
    }
    auto* axis = Choice(param::kAxis, "axis", Tr("Mold opens along:"), {Tr("X"), Tr("Y"), Tr("Z")}, static_cast<int>(document::StandardAxis::Z));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("The part is on the lower side"));
    auto* count = Count(param::kCount, "count", Tr("Number of pins:"), 4);
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Diameter:"), {});
    const double diameter = Value(param::kDiameter, 4.0);
    for (const auto& each : kernel::kEjectorSizes) {
        size->addItem(viewport::LengthText(each.diameter, panel_.Unit()), each.diameter);
        if (std::abs(each.diameter - diameter) < 1.0e-6) {
            size->setCurrentIndex(size->count() - 1);
        }
    }
    Positive(param::kBehind, "behind", Tr("Length behind the core:"), 40.0);
    Positive(param::kGuide, "guide", Tr("Length of the close fit:"), 15.0);
    Length(param::kClearance, "clearance", Tr("Wider below that, by:"), 0.5, 0.0);
    OnRead([way, sketch, cavity, size](document::FeatureNode& f) {
        const bool drawn = way->currentIndex() == 1;
        f.referenceFeatureId = drawn ? sketch->currentData().toString().toStdString() : std::string();
        f.toolBodyId = drawn ? std::string() : cavity->BodyId();
        f.parameters[param::kDiameter] = size->currentData().toDouble();
    });
    FollowMold(core, axis, flipped);
    OnChange([=, this]() {
        const bool drawn = way->currentIndex() == 1;
        panel_.SetShown(sketch, drawn);
        panel_.SetShown(count, !drawn);
        panel_.SetShown(cavity->button, !drawn);
        FindOtherHalf(core, cavity);
    });
}

void FeatureForm::FindOtherHalf(PickField* core, PickField* cavity) {
    const auto id = core->BodyId();
    if (!cavity->items.empty() || !id.ends_with(".core")) {
        return;
    }
    const auto half = id.substr(0, id.size() - 5);
    const auto bodies = workspace_.session_.ListBodies();
    if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& body) { return body.id == half; })) {
        Fill(cavity, Kind::Body, {}, {half});
    }
}

void FeatureForm::MoldBase() {
    const generators::MoldBaseSpec standard;
    auto* core = TargetBody(Tr("Select the core"));
    auto* cavity = Pick("cavity", Tr("Cavity:"), Tr("Select the cavity half"), {Kind::Body}, false, true);
    if (!start_.toolBodyId.empty()) {
        Fill(cavity, Kind::Body, {}, {start_.toolBodyId});
    }
    auto* pins = panel_.AddChoice(QStringLiteral("pins"), Tr("Ejector pins:"), {Tr("None")});
    auto* axis = Choice(param::kAxis, "axis", Tr("Mold opens along:"), {Tr("X"), Tr("Y"), Tr("Z")}, static_cast<int>(document::StandardAxis::Z));
    auto* flipped = Check(param::kFlipped, "flipped", Tr("The part is on the lower side"));

    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"), {Tr("Smallest that fits"), Tr("Own size")});
    const double before = Value(param::kWidth, 0.0);
    size->setCurrentIndex(before > 0.0 ? 1 : 0);
    for (const auto& each : generators::MoldBaseSizes()) {
        size->addItem(Tr("%1 x %2").arg(viewport::NumberText(each.width / document::MillimetersIn(panel_.Unit())), viewport::LengthText(each.length, panel_.Unit())),
                      QPointF(each.width, each.length));
        if (each.width == before && each.length == Value(param::kLength, 0.0)) {
            size->setCurrentIndex(size->count() - 1);
        }
    }
    auto* width = Length(param::kWidth, "width", Tr("Width, across the guides:"), 246.0, 0.0);
    auto* length = Length(param::kLength, "length", Tr("Length:"), 296.0, 0.0);
    Check(param::kTurned, "turned", Tr("Guides on the other two sides"));
    Positive(param::kClampPlate, "clampPlate", Tr("Clamping plates:"), standard.clampPlate);
    Length(param::kOverhang, "overhang", Tr("Clamping plates stand out by:"), standard.overhang, 0.0);
    Positive(param::kSupportPlate, "supportPlate", Tr("Support plate:"), standard.supportPlate);
    Positive(param::kRetainerPlate, "retainerPlate", Tr("Ejector retainer plate:"), standard.retainerPlate);
    Positive(param::kEjectorPlate, "ejectorPlate", Tr("Ejector plate:"), standard.ejectorPlate);
    auto* stroke = Length(param::kStroke, "stroke", Tr("Ejector stroke (0 is automatic):"), standard.stroke, 0.0);
    Length(param::kLocatingRing, "locatingRing", Tr("Locating ring (0 for none):"), standard.locatingRing, 0.0);
    OnRead([cavity, pins, size](document::FeatureNode& f) {
        f.toolBodyId = cavity->BodyId();
        f.referenceFeatureId = pins->currentData().toString().toStdString();
        if (size->currentIndex() != 1) {
            const auto chosen = size->currentData().toPointF(); // 0 by 0 for the smallest
            f.parameters[param::kWidth] = chosen.x();
            f.parameters[param::kLength] = chosen.y();
            f.formulas.erase(param::kWidth);
            f.formulas.erase(param::kLength);
        }
    });
    FollowMold(core, axis, flipped);
    const auto last = std::make_shared<std::string>();
    OnChange([=, this]() {
        FindOtherHalf(core, cavity);
        if (const auto id = core->BodyId(); id != *last) { // Only the pins of this core
            *last = id;
            while (pins->count() > 1) {
                pins->removeItem(1);
            }
            for (const auto& f : workspace_.session_.ListFeatures()) {
                if (f.type == FeatureType::EjectorPins && document::IsActive(f) && f.targetBodyId == id) {
                    pins->addItem(QString::fromStdString(f.name.empty() ? f.id : f.name), QString::fromStdString(f.id));
                    if (IsNew() || f.id == start_.referenceFeatureId) {
                        pins->setCurrentIndex(pins->count() - 1);
                    }
                }
            }
        }
        panel_.SetShown(width, size->currentIndex() == 1);
        panel_.SetShown(length, size->currentIndex() == 1);
        panel_.SetShown(stroke, pins->currentIndex() == 0);
    });
}

} // namespace spark3d::ui::desktop
