// The inputs of the features for plastic parts, and the rule that they share.
#include "feature_form.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/plastic_rule.hpp"
#include "spark3d/kernel/molded_part.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

using document::FeatureNode;
namespace param = document::param;

namespace {

/// A pan head screw: its size, the hole it slips through (ISO 273, medium) and its head (ISO 7045).
struct PanScrew {
    double size;
    double hole;
    double head;
};
constexpr std::array kPanScrews{PanScrew{2.0, 2.4, 4.0}, PanScrew{2.5, 2.9, 5.0}, PanScrew{3.0, 3.4, 5.6},
                                PanScrew{3.5, 3.9, 7.0}, PanScrew{4.0, 4.5, 8.0}, PanScrew{5.0, 5.5, 9.5}};

} // namespace

void FeatureForm::UseRule(ValueBox* box, const char* parameter, double factor) {
    if (!IsNew() || !document::FindPlasticRule(workspace_.session_.ListGlobalParameters())) {
        return;
    }
    const QString name = QString::fromLatin1(parameter);
    box->SetFormula(factor == 1.0 ? name : QStringLiteral("%1 * %2").arg(name).arg(factor));
}

PickField* FeatureForm::MatingBody(const PickField* body, const QString& label, const QString& request) {
    auto* other = Pick("matingBody", label, request, {Kind::Body}, false, true);
    if (!start_.toolBodyId.empty()) {
        Fill(other, Kind::Body, {}, {start_.toolBodyId});
    }
    // Of two bodies, the second one is the other one.
    const auto bodies = workspace_.session_.ListBodies();
    if (IsNew() && bodies.size() == 2 && !body->items.empty()) {
        Fill(other, Kind::Body, {}, {bodies[bodies.front().id == body->BodyId() ? 1 : 0].id});
    }
    OnRead([other](FeatureNode& f) { f.toolBodyId = other->items.empty() ? std::string() : other->BodyId(); });
    return other;
}

void FeatureForm::Boss() {
    Profile(Shape::Points);
    const auto* body = TargetBody(Tr("Select the body that the screw goes through"));
    const auto* other = MatingBody(body, Tr("Body with the thread:"), Tr("Select the body that the screw holds in, or none"));
    auto* kind = Choice(param::kKind, "kind", Tr("Boss for:"), {Tr("The screw head"), Tr("The thread")}, 0);
    AsIcons(kind, {"boss-head", "boss-thread"});
    auto* screw = panel_.AddChoice(QStringLiteral("screw"), Tr("Screw:"), {Tr("Own values")});
    for (const auto& size : kPanScrews) {
        screw->addItem(Tr("%1 mm, for plastic").arg(size.size), size.size);
    }
    auto* hole = Positive(param::kBore, "hole", Tr("Screw hole:"), 3.4);
    auto* outside = Positive(param::kDiameter, "diameter", Tr("Boss diameter:"), 8.2);
    auto* seat = Choice(param::kSeat, "seat", Tr("Screw head:"), {Tr("On the wall"), Tr("Sunk, flat"), Tr("Sunk, countersunk")}, 1);
    AsIcons(seat, {"hole-simple", "hole-counterbore", "hole-countersink"});
    auto* head = Positive(param::kHeadDiameter, "headDiameter", Tr("Head diameter:"), 5.8);
    auto* under = Positive(param::kHeadDepth, "underHead", Tr("Material under the head:"), 3.0);
    auto* threadHole = Positive(param::kBore2, "threadHole", Tr("Thread hole:"), 2.4);
    auto* threadOutside = Positive(param::kDiameterEnd, "threadDiameter", Tr("Boss diameter at the thread:"), 6.0);
    auto* depth = Length(param::kDepth, "depth", Tr("Thread hole depth (0 is through):"), 7.5, 0.0);
    auto* draft = Angle(param::kTaperDeg, "draft", Tr("Draft angle:"), 0.5, 0.0, 30.0);
    auto* radius = Length(param::kFillet, "radius", Tr("Radius at the wall:"), 0.5, 0.0);
    auto* collar = Length(param::kCollar, "collar", Tr("Centering ring (0 is none):"), 0.0, 0.0);
    auto* clearance = Length(param::kClearance, "clearance", Tr("Clearance of the ring:"), 0.1, 0.0);
    auto* ribs = Number(param::kCount, "ribs", Tr("Ribs on each boss:"), Unit::Count, 0.0, 0.0, 12.0);
    auto* ribThickness = Positive(param::kThickness, "ribThickness", Tr("Rib thickness:"), 1.0);
    auto* ribLength = Positive(param::kLength, "ribLength", Tr("Rib length:"), 3.0);
    auto* ribStart = Length(param::kStartOffset, "ribStart", Tr("Ribs start below the top:"), 3.0, 0.0);
    auto* ribTurn = Angle(param::kAngleDeg, "ribTurn", Tr("Turn the ribs:"), 0.0);
    Length(param::kOffset, "offset", Tr("Offset from the sketch:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Swap the two sides"));
    UseRule(draft, document::kPlasticDraft);
    UseRule(radius, document::kPlasticRadius);
    UseRule(ribThickness, document::kPlasticWall, 0.5);

    connect(screw, &QComboBox::currentIndexChanged, &panel_, [=, this](int index) {
        if (index < 1) {
            return;
        }
        const auto& size = kPanScrews[static_cast<std::size_t>(index - 1)];
        const auto rule = document::FindPlasticRule(workspace_.session_.ListGlobalParameters());
        hole->setValue(size.hole);
        head->setValue(size.head + 0.2);
        outside->setValue(size.head + 0.2 + 0.8 * size.size);
        threadHole->setValue(size.size * (rule ? rule->screwHole : document::PlasticRule{}.screwHole));
        threadOutside->setValue(2.0 * size.size);
        depth->setValue(2.5 * size.size);
    });
    if (IsNew()) {
        screw->setCurrentIndex(3);
    }
    OnChange([=, this]() {
        const bool isPair = !other->items.empty();
        const bool hasHead = isPair || kind->currentIndex() == 0;
        const bool hasThread = isPair || kind->currentIndex() == 1;
        panel_.SetShown(kind, !isPair);
        panel_.SetShown(hole, hasHead);
        panel_.SetShown(outside, hasHead);
        panel_.SetShown(seat, hasHead);
        panel_.SetShown(head, hasHead && seat->currentIndex() > 0);
        panel_.SetShown(under, hasHead && seat->currentIndex() > 0);
        panel_.SetShown(threadHole, hasThread);
        panel_.SetShown(threadOutside, hasThread);
        panel_.SetShown(depth, hasThread);
        panel_.SetShown(collar, isPair);
        panel_.SetShown(clearance, isPair && collar->value() > 0.0);
        for (auto* box : {ribThickness, ribLength, ribStart, ribTurn}) {
            panel_.SetShown(box, ribs->value() > 0.0);
        }
    });
}

void FeatureForm::SnapFit() {
    Profile(Shape::Points);
    const auto* body = TargetBody(Tr("Select the body that the arms stand on"));
    MatingBody(body, Tr("Other body:"), Tr("Select the body that the arms snap into, or none"));
    auto* kind = Choice(param::kKind, "kind", Tr("Type:"), {Tr("Hook and groove"), Tr("Loop and hook")}, 0);
    AsIcons(kind, {"snap-hook", "snap-loop"});
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Arm thickness:"), 1.5);
    Positive(param::kWidth, "width", Tr("Arm width:"), 8.0);
    Positive(param::kReach, "reach", Tr("Reach over the parting plane:"), 6.0);
    Positive(param::kDepth, "depth", Tr("Hook depth:"), 1.0);
    Length(param::kLanding, "landing", Tr("Flat top of the hook:"), 0.5, 0.0);
    Angle(param::kEntryDeg, "entry", Tr("Angle that slides in:"), 30.0, 5.0, 80.0);
    auto* hold = Angle(param::kHoldDeg, "hold", Tr("Angle that holds:"), 90.0, 20.0, 90.0);
    hold->setToolTip(Tr("At 90 degrees it stays shut. With less, it opens again when you pull"));
    Length(param::kClearance, "clearance", Tr("Clearance:"), 0.2, 0.0);
    auto* radius = Length(param::kFillet, "radius", Tr("Radius at the wall:"), 0.5, 0.0);
    Choice(param::kParallel, "facing", Tr("Hooks face:"), {Tr("Away from the middle of the body"), Tr("All the same way")}, 0);
    Angle(param::kAngleDeg, "angle", Tr("Turn:"), 0.0);
    Length(param::kOffset, "offset", Tr("Offset from the sketch:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Arms to the other side"));
    UseRule(thickness, document::kPlasticWall, 0.75);
    UseRule(radius, document::kPlasticRadius);
}

void FeatureForm::Lip() {
    auto* rim = Pick("rim", Tr("Rim or edges:"), Tr("Select the flat rim of a body, or edges of it"), {Kind::Face, Kind::Edge}, true);
    Fill(rim, Kind::Edge, start_.targetBodyId, start_.targetEdgeIds);
    if (!start_.targetFaceId.empty()) {
        Fill(rim, Kind::Face, start_.targetBodyId, {start_.targetFaceId});
    }
    OnRead([rim](FeatureNode& f) {
        f.targetBodyId = rim->BodyId();
        f.targetEdgeIds = rim->Ids(Kind::Edge);
        const auto faces = rim->Ids(Kind::Face);
        f.targetFaceId = faces.empty() ? std::string() : faces.front();
    });
    auto* kind = Choice(param::kKind, "kind", Tr("Type:"), {Tr("Lip"), Tr("Groove")}, 0);
    AsIcons(kind, {"lip-raised", "lip-groove"});
    auto* other = MatingBody(rim, Tr("Body with the groove:"), Tr("Select the body that lies on the rim, or none"));
    auto* along = Choice(param::kOutside, "along", Tr("Along:"), {Tr("The opening"), Tr("The outside")}, 0);
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 1.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height:"), 1.0);
    auto* draft = Angle(param::kTaperDeg, "draft", Tr("Draft angle:"), 0.0, 0.0, 45.0);
    Length(param::kClearance, "clearance", Tr("Clearance of the groove:"), 0.1, 0.0);
    UseRule(width, document::kPlasticWall, 0.5);
    UseRule(height, document::kPlasticWall, 0.5);
    UseRule(draft, document::kPlasticDraft);
    OnChange([=, this]() {
        panel_.SetShown(other->button, kind->currentIndex() == 0);
        panel_.SetShown(along, rim->Ids(Kind::Edge).empty());
    });
    OnRead([=](FeatureNode& f) {
        if (kind->currentIndex() != 0) {
            f.toolBodyId.clear();
        }
        if (!f.targetEdgeIds.empty()) {
            f.parameters.erase(param::kOutside);
        }
    });
}

void FeatureForm::Rest() {
    Areas(Profile());
    TargetBody(Tr("Select the body with the wall"));
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 2.0);
    auto* draft = Angle(param::kTaperDeg, "draft", Tr("Draft angle:"), 0.0, 0.0, 30.0);
    Check(param::kHollow, "hollow", Tr("Hollow behind, with an even wall"), true);
    Check(param::kClearAbove, "clearAbove", Tr("Cut away what stands on the landing"), true);
    Length(param::kOffset, "offset", Tr("Offset from the sketch:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("The wall is on the other side"));
    UseRule(thickness, document::kPlasticWall);
    UseRule(draft, document::kPlasticDraft);
}

void FeatureForm::MoldedPart() {
    TargetFaces(Tr("Open sides:"), Tr("Select the flat sides that stay open"));
    auto* wall = Positive(param::kThickness, "thickness", Tr("Wall thickness:"), 2.0);
    UseRule(wall, document::kPlasticWall);
}

void FeatureForm::MoldedElement() {
    using kernel::MoldedRole;
    auto* kind = Choice(param::kKind, "kind", Tr("What it is for:"),
                        {Tr("Outer shape, gets hollowed"), Tr("Pocket, with a wall around it"), Tr("Rib or post inside"),
                         Tr("Space that ribs leave free"), Tr("Cutout through everything")}, 0);
    auto* source = panel_.AddChoice(QStringLiteral("source"), Tr("Made from:"), {Tr("A sketch"), Tr("A body")});
    auto* sketch = Profile(Shape::Any);
    auto* areas = Areas(sketch);
    auto* part = TargetBody(Tr("Select the molded part"));
    if (part->items.empty()) {
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (f.type == document::FeatureType::MoldedPart && !f.suppressed) {
                part->items.clear();
                Fill(part, Kind::Body, {}, {f.targetBodyId});
            }
        }
    }
    auto* body = Pick("toolBody", Tr("Body:"), Tr("Select the body that becomes the element"), {Kind::Body});
    if (!start_.toolBodyId.empty()) {
        body->items.clear();
        Fill(body, Kind::Body, {}, {start_.toolBodyId});
        source->setCurrentIndex(1);
    }
    auto* extent = Choice(param::kExtent, "extent", Tr("Reach:"), {Tr("Up to the walls, or through them"), Tr("Distance")}, 1);
    auto* distance = Positive(param::kDistance, "distance", Tr("Distance:"), 10.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Rib thickness:"), 1.0);
    auto* draft = Angle(param::kTaperDeg, "draft", Tr("Draft angle:"), 0.0, 0.0, 30.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("Go to the other side"));
    auto* keep = Check(param::kKeepTools, "keepBody", Tr("Keep the body"));
    UseRule(thickness, document::kPlasticWall, 0.5);
    UseRule(draft, document::kPlasticDraft);
    connect(kind, &QComboBox::currentIndexChanged, &panel_, [=](int index) {
        const auto role = static_cast<MoldedRole>(index);
        extent->setCurrentIndex(role == MoldedRole::Shape || role == MoldedRole::Pocket ? 1 : 0);
        keep->setChecked(role == MoldedRole::KeepOut);
    });
    OnChange([=, this]() {
        const bool drawn = source->currentIndex() == 0;
        const bool isRib = kind->currentIndex() == static_cast<int>(MoldedRole::Rib);
        panel_.SetShown(sketch, drawn);
        if (areas) { // Not on the tablet
            panel_.SetShown(areas->button, drawn && !isRib);
            areas->shown = drawn && !isRib;
        }
        panel_.SetShown(body->button, !drawn);
        body->shown = !drawn;
        panel_.SetShown(extent, drawn);
        panel_.SetShown(distance, drawn && extent->currentIndex() == 1);
        panel_.SetShown(thickness, drawn && isRib);
        panel_.SetShown(draft, drawn);
        panel_.SetShown(flipped, drawn);
        panel_.SetShown(keep, !drawn);
    });
    OnRead([=](FeatureNode& f) {
        const bool drawn = source->currentIndex() == 0;
        f.toolBodyId = drawn || body->items.empty() ? std::string() : body->BodyId();
        if (!drawn) {
            f.referenceFeatureId.clear();
            f.areas.clear();
        }
    });
}

void DesktopWorkspace::OnPlasticRule() {
    const auto now = document::FindPlasticRule(session_.ListGlobalParameters());
    const document::PlasticRule rule = now.value_or(document::PlasticRule{});
    ParameterDialog dlg(tr("Plastic Rule"), this);
    auto* plastic = dlg.AddChoice(QStringLiteral("plastic"), tr("Plastic:"), {tr("Own values")});
    const auto plastics = document::Plastics();
    for (std::size_t i = 0; i < plastics.size(); ++i) {
        plastic->addItem(QString::fromLatin1(plastics[i].name));
        const auto same = [](double a, double b) { return std::abs(a - b) < 1.0e-6; };
        if (plastic->currentIndex() == 0 && same(plastics[i].leastWall, rule.leastWall) && same(plastics[i].mostWall, rule.mostWall) &&
            same(plastics[i].screwHole, rule.screwHole)) {
            plastic->setCurrentIndex(static_cast<int>(i) + 1);
        }
    }
    auto* wall = dlg.AddLength(QStringLiteral("wall"), tr("Wall thickness:"), rule.wall, 0.1, 100.0);
    auto* draft = dlg.AddAngle(QStringLiteral("draft"), tr("Draft angle:"), rule.draftDegrees, 0.0, 30.0);
    auto* radius = dlg.AddLength(QStringLiteral("radius"), tr("Radius of inner corners:"), rule.radius, 0.0, 50.0);
    auto* least = dlg.AddLength(QStringLiteral("least"), tr("Thinnest wall:"), rule.leastWall, 0.1, 100.0);
    auto* most = dlg.AddLength(QStringLiteral("most"), tr("Thickest wall:"), rule.mostWall, 0.1, 100.0);
    auto* screw = dlg.AddRatio(QStringLiteral("screwHole"), tr("Hole for a screw of diameter 1:"), rule.screwHole, 0.5, 1.0);
    auto* note = dlg.AddNote(QStringLiteral("facts"));
    connect(plastic, &QComboBox::currentIndexChanged, &dlg, [=](int index) {
        if (index > 0) {
            const auto& chosen = plastics[static_cast<std::size_t>(index - 1)];
            least->setValue(chosen.leastWall);
            most->setValue(chosen.mostWall);
            screw->setValue(chosen.screwHole);
        }
    });
    const auto check = [&]() {
        const bool fits = wall->value() >= least->value() && wall->value() <= most->value();
        note->setText(fits ? tr("New bosses, snap fits, lips, rests, shells and drafts use these values.")
                           : tr("This wall is outside the range that the plastic is usually molded in."));
    };
    connect(&dlg, &ParameterDialog::ValueChanged, &dlg, check);
    check();
    if (!dlg.Run()) {
        return;
    }
    // A box shows fewer digits than the value has, so one that was not touched keeps it.
    const auto read = [](const QDoubleSpinBox* box, double before) {
        return std::abs(box->value() - before) < 0.6 * std::pow(10.0, -box->decimals()) ? before : box->value();
    };
    document::PlasticRule wanted{read(wall, rule.wall),       read(draft, rule.draftDegrees), read(radius, rule.radius),
                                 read(least, rule.leastWall), read(most, rule.mostWall),      read(screw, rule.screwHole)};
    if (plastic->currentIndex() > 0) {
        const auto& chosen = plastics[static_cast<std::size_t>(plastic->currentIndex() - 1)];
        wanted.leastWall = read(least, chosen.leastWall);
        wanted.mostWall = read(most, chosen.mostWall);
    }
    const auto inputs = document::PlasticParameters(wanted, now);
    if (inputs.empty()) {
        return;
    }
    const auto result = session_.SetGlobalParameters(inputs);
    if (!result.ok) {
        ShowError(QString::fromStdString(result.error));
        return;
    }
    RefreshFromDocument();
    emit StatusMessage(tr("The part has a plastic rule now. Its values are in the list of parameters."));
}

} // namespace spark3d::ui::desktop
