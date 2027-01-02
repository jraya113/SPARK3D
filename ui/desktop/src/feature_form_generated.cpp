// The inputs of the generated parts: gears, shafts, springs, bearings and bolted joints.
#include "feature_form.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/generators/keyways.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <memory>
#include <cmath>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

namespace {

double ValueOf(const FeatureNode& f, const char* name, double other = 0.0) {
    const auto found = f.parameters.find(name);
    return found == f.parameters.end() ? other : found->second;
}

kernel::Vec3 AxisOf(const FeatureNode& f) {
    const int axis = static_cast<int>(ValueOf(f, param::kAxis, 2.0));
    return {axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
}

QString Mm(double value) {
    return QString::number(std::round(value * 1000.0) / 1000.0, 'g', 8);
}

/// True when a line goes through a box in front of its start.
bool Crosses(const kernel::Axis3& line, const kernel::BoundingBox& box) {
    double from = 0.0;
    double to = 1.0e9;
    const std::array<std::array<double, 4>, 3> sides{{{line.origin.x, line.direction.x, box.min.x, box.max.x},
                                                      {line.origin.y, line.direction.y, box.min.y, box.max.y},
                                                      {line.origin.z, line.direction.z, box.min.z, box.max.z}}};
    for (const auto& [at, way, low, high] : sides) {
        if (std::abs(way) < 1.0e-9) {
            if (at < low || at > high) {
                return false;
            }
            continue;
        }
        const double first = (low - at) / way;
        const double second = (high - at) / way;
        from = std::max(from, std::min(first, second));
        to = std::min(to, std::max(first, second));
    }
    return from < to;
}

} // namespace

PickField* FeatureForm::Stand(double reach) {
    auto* place = panel_.AddChoice(QStringLiteral("place"), Tr("Place:"), {Tr("Free"), Tr("On a face")});
    auto* face = TargetFace(Tr("Select a flat face, or a round one to use its axis"));
    place->setCurrentIndex(face->items.empty() ? 0 : 1);
    if (IsNew() && face->items.empty()) {
        start_.origin = workspace_.FreeSpot(reach);
    }
    auto* direction = Choice(param::kAxis, "axis", Tr("Axis along:"), {Tr("X Axis"), Tr("Y Axis"), Tr("Z Axis")}, 2);
    auto* x = panel_.AddLength(QStringLiteral("x"), Tr("X:"), start_.origin.x, -kReach, kReach);
    auto* y = panel_.AddLength(QStringLiteral("y"), Tr("Y:"), start_.origin.y, -kReach, kReach);
    auto* z = panel_.AddLength(QStringLiteral("z"), Tr("Z:"), start_.origin.z, -kReach, kReach);
    auto* u = Length(param::kOffsetU, "offsetU", Tr("Offset along 1:"), 0.0);
    auto* v = Length(param::kOffsetV, "offsetV", Tr("Offset along 2:"), 0.0);
    auto* along = Length(param::kOffset, "offset", Tr("Offset along the axis:"), 0.0);
    Angle(param::kTurnDeg, "turn", Tr("Turn by:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("Turn over"));
    OnChange([=, this]() {
        const bool onFace = place->currentIndex() == 1;
        panel_.SetShown(face->button, onFace);
        for (QWidget* free : {static_cast<QWidget*>(direction), static_cast<QWidget*>(x), static_cast<QWidget*>(y),
                              static_cast<QWidget*>(z)}) {
            panel_.SetShown(free, !onFace);
        }
        const bool isRound = onFace && FaceDiameter(face) > 0.0;
        panel_.SetShown(u, onFace && !isRound);
        panel_.SetShown(v, onFace && !isRound);
        panel_.SetShown(along, onFace);
    });
    OnRead([=](FeatureNode& f) {
        f.origin = {x->value(), y->value(), z->value()};
        if (place->currentIndex() == 0) {
            f.targetBodyId.clear();
            f.parameters[param::kOffset] = 0.0;
            f.formulas.erase(param::kOffset);
        }
    });
    return face;
}

double FeatureForm::FaceDiameter(const PickField* face) const {
    if (face->items.empty()) {
        return 0.0;
    }
    const auto shape = workspace_.session_.GetBodyShape(face->BodyId());
    const auto index = workspace_.session_.ResolveFaceIndex(face->BodyId(), face->FirstId());
    if (!shape || !index) {
        return 0.0;
    }
    const auto cylinder = kernel::DescribeCylinderFace(shape.value, *index);
    return cylinder ? 2.0 * cylinder.value.radius : 0.0;
}

void FeatureForm::GearPair() {
    using generators::GearKind;
    auto* face = Stand(60.0);
    const double shaft = IsNew() ? FaceDiameter(face) : 0.0; // A gear on a shaft gets its bore.
    auto* kind = Choice(param::kKind, "type", Tr("Type:"),
                        {Tr("Spur, helical"), Tr("Gear inside a ring gear"), Tr("Gear and rack"), Tr("Bevel"),
                         Tr("Worm and wheel")}, 0);
    auto* make = Choice(param::kMake, "make", Tr("Make:"), {Tr("Both gears"), Tr("Only the first"), Tr("Only the second")}, 0);
    Positive(param::kModule, "module", Tr("Module:"), 2.0)
        ->setToolTip(Tr("Pitch diameter divided by the number of teeth. Both gears have the same"));
    Number(param::kTeeth, "teeth", Tr("Teeth, first gear:"), Unit::Count, 20.0, 1.0, 400.0)
        ->setToolTip(Tr("For a worm, its number of threads"));
    Number(param::kTeeth2, "teeth2", Tr("Teeth, second gear:"), Unit::Count, 40.0, 1.0, 400.0);
    Positive(param::kWidth, "width", Tr("Width:"), 20.0);
    Angle(param::kPressureAngleDeg, "pressureAngle", Tr("Pressure angle:"), 20.0, 10.0, 35.0);
    auto* helix = Angle(param::kHelixAngleDeg, "helixAngle", Tr("Helix angle:"), 0.0, -45.0, 45.0);
    auto* shaftAngle = Angle(param::kShaftAngleDeg, "shaftAngle", Tr("Angle of the axes:"), 90.0, 10.0, 170.0);
    auto* shift = Number(param::kShift, "shift", Tr("Profile shift, first:"), Unit::Ratio, 0.0, -1.0, 1.5);
    auto* shift2 = Number(param::kShift2, "shift2", Tr("Profile shift, second:"), Unit::Ratio, 0.0, -1.0, 1.5);
    Length(param::kBacklash, "backlash", Tr("Backlash:"), 0.0, 0.0, 10.0);
    auto* wormDiameter = Length(param::kWormDiameter, "wormDiameter", Tr("Worm pitch diameter (0 is automatic):"), 0.0, 0.0);
    auto* wormLength = Length(param::kLength, "wormLength", Tr("Worm length (0 is automatic):"), 0.0, 0.0);
    auto* rim = Length(param::kRim, "rim", Tr("Rim (0 is automatic):"), 0.0, 0.0);

    struct Hub {
        ValueBox* bore;
        ValueBox* diameter;
        ValueBox* length;
        QCheckBox* keyway;
    };
    const double bore = generators::KeyForShaft(shaft) ? shaft : 0.0;
    const Hub first{Length(param::kBore, "bore", Tr("Bore, first (0 is none):"), shaft, 0.0),
                    Length(param::kHubDiameter, "hubDiameter", Tr("Hub diameter, first:"), 0.0, 0.0),
                    Length(param::kHubLength, "hubLength", Tr("Hub length, first:"), 0.0, 0.0),
                    Check(param::kKeyway, "keyway", Tr("Keyway in the first bore"), bore > 0.0)};
    const Hub second{Length(param::kBore2, "bore2", Tr("Bore, second (0 is none):"), 0.0, 0.0),
                     Length(param::kHubDiameter2, "hubDiameter2", Tr("Hub diameter, second:"), 0.0, 0.0),
                     Length(param::kHubLength2, "hubLength2", Tr("Hub length, second:"), 0.0, 0.0),
                     Check(param::kKeyway2, "keyway2", Tr("Keyway in the second bore"))};
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const auto type = static_cast<GearKind>(kind->currentIndex());
        const bool cylindrical = type == GearKind::Cylindrical || type == GearKind::Internal || type == GearKind::Rack;
        panel_.SetShown(helix, cylindrical);
        panel_.SetShown(shaftAngle, type == GearKind::Bevel);
        panel_.SetShown(shift, cylindrical);
        panel_.SetShown(shift2, type == GearKind::Cylindrical || type == GearKind::Internal);
        panel_.SetShown(wormDiameter, type == GearKind::Worm);
        panel_.SetShown(wormLength, type == GearKind::Worm);
        panel_.SetShown(rim, type != GearKind::Cylindrical && type != GearKind::Worm);
        const auto show = [&](const Hub& hub, bool on) {
            panel_.SetShown(hub.bore, on);
            panel_.SetShown(hub.diameter, on);
            panel_.SetShown(hub.length, on && hub.diameter->value() > 0.0);
            panel_.SetShown(hub.keyway, on && hub.bore->value() > 0.0);
        };
        show(first, make->currentIndex() != static_cast<int>(document::GearsMade::Second));
        show(second, make->currentIndex() != static_cast<int>(document::GearsMade::First) &&
                         type != GearKind::Internal && type != GearKind::Rack);

        FeatureNode f = start_;
        for (const auto& write : writers_) {
            write(f);
        }
        const auto facts = generators::DescribeGears(document::GearsOf(f));
        if (!facts) {
            note->clear(); // The preview says why.
            return;
        }
        const auto& g = facts.value;
        const auto size = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        QStringList lines{Tr("Ratio 1 : %1").arg(Mm(g.ratio))};
        if (type == GearKind::Bevel) {
            lines << Tr("Pitch diameters %1 and %2").arg(size(g.pitchDiameter), size(g.matingPitchDiameter));
        } else {
            lines << (type == GearKind::Rack ? Tr("From the axis to the pitch line: %1") : Tr("Center distance %1"))
                         .arg(size(g.centerDistance));
            lines << Tr("Pitch diameter %1, tip diameter %2").arg(size(g.pitchDiameter), size(g.tipDiameter));
        }
        if (g.contactRatio > 0.0) {
            lines << Tr("Contact ratio %1").arg(g.contactRatio, 0, 'f', 2);
        }
        if (g.undercut || g.matingUndercut) {
            lines << Tr("With so few teeth, their roots are undercut. A positive profile shift avoids that.");
        }
        note->setText(lines.join(QLatin1Char('\n')));
    });
}

void FeatureForm::Shaft() {
    Stand(30.0);
    auto* count = Number(param::kCount, "count", Tr("Sections:"), Unit::Count, 3.0, 1.0, param::kMostSections);
    auto* section = panel_.AddChoice(QStringLiteral("section"), Tr("Show section:"), {});
    for (int i = 1; i <= param::kMostSections; ++i) {
        section->addItem(QString::number(i));
    }
    struct Row {
        ValueBox* diameter;
        ValueBox* end;
        ValueBox* length;
        ValueBox* key;
    };
    static constexpr std::array kDiameters{20.0, 30.0, 25.0, 20.0, 17.0, 15.0, 15.0, 15.0, 15.0, 15.0};
    static constexpr std::array kLengths{30.0, 20.0, 40.0, 20.0, 20.0, 20.0, 20.0, 20.0, 20.0, 20.0};
    std::vector<Row> rows;
    for (int i = 0; i < param::kMostSections; ++i) {
        const auto at = static_cast<std::size_t>(i);
        rows.push_back({Positive(param::kSectionDiameter[i], param::kSectionDiameter[i], Tr("Diameter:"), kDiameters[at]),
                        Length(param::kSectionEndDiameter[i], param::kSectionEndDiameter[i],
                               Tr("Diameter at the end (0 is the same):"), 0.0, 0.0),
                        Positive(param::kSectionLength[i], param::kSectionLength[i], Tr("Length:"), kLengths[at]),
                        Length(param::kSectionKey[i], param::kSectionKey[i], Tr("Keyway length (0 is none):"), 0.0, 0.0)});
    }
    Length(param::kChamfer, "chamfer", Tr("Chamfer at the ends:"), 1.0, 0.0);
    Length(param::kFillet, "fillet", Tr("Fillet at the shoulders:"), 0.0, 0.0);
    Length(param::kBore, "bore", Tr("Bore through the shaft (0 is none):"), 0.0, 0.0);
    auto* keys = Check(param::kKeys, "keys", Tr("Make the keys too"));
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const int used = std::clamp(static_cast<int>(std::lround(count->value())), 1, param::kMostSections);
        if (section->currentIndex() >= used) {
            section->setCurrentIndex(used - 1);
        }
        double length = 0.0;
        bool hasKey = false;
        for (int i = 0; i < param::kMostSections; ++i) {
            const auto& row = rows[static_cast<std::size_t>(i)];
            const bool shown = i == section->currentIndex();
            for (auto* box : {row.diameter, row.end, row.length, row.key}) {
                panel_.SetShown(box, shown);
            }
            if (i < used) {
                length += row.length->value();
                hasKey = hasKey || row.key->value() > 0.0;
            }
        }
        panel_.SetShown(keys, hasKey);
        const auto size = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        note->setText(Tr("Total length %1").arg(size(length)));
    });
    OnRead([count](FeatureNode& f) { // Keeps sections that are not used out of the file.
        for (int i = static_cast<int>(std::lround(count->value())); i < param::kMostSections; ++i) {
            for (const char* name : {param::kSectionDiameter[i], param::kSectionEndDiameter[i], param::kSectionLength[i],
                                     param::kSectionKey[i]}) {
                f.parameters.erase(name);
                f.formulas.erase(name);
            }
        }
    });
}

void FeatureForm::Spring() {
    using generators::SpringKind;
    Stand(20.0);
    auto* end = ToolFace("endFace", Tr("Pressed by:"), Tr("Select the flat face that presses on the other end, if there is one"), true);
    auto* kind = Choice(param::kKind, "type", Tr("Type:"),
                        {Tr("Compression"), Tr("Extension, with hooks"), Tr("Torsion, with legs"), Tr("Disc")}, 0);
    auto* ends = Choice(param::kEnds, "ends", Tr("Ends:"), {Tr("Open"), Tr("Closed"), Tr("Closed and ground flat")}, 2);
    Choice(param::kMaterial, "material", Tr("Wire:"), {Tr("Spring steel"), Tr("Stainless spring steel")}, 0);
    auto* wire = Positive(param::kWire, "wire", Tr("Wire diameter:"), 2.0);
    Positive(param::kOuterDiameter, "outerDiameter", Tr("Outer diameter:"), 20.0);
    auto* inner = Positive(param::kInnerDiameter, "innerDiameter", Tr("Inner diameter:"), 10.2);
    auto* turns = Number(param::kTurns, "turns", Tr("Active coils:"), Unit::Ratio, 8.0, 0.1, 200.0);
    auto* length = Positive(param::kLength, "length", Tr("Length without load:"), 50.0);
    auto* legs = Positive(param::kLegLength, "legLength", Tr("Length of the legs:"), 20.0);
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Thickness:"), 1.0);
    auto* height = Positive(param::kHeight, "height", Tr("Height without load:"), 1.6);
    auto* left = Check(param::kLeftHanded, "leftHanded", Tr("Left-handed"));
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const auto type = static_cast<SpringKind>(kind->currentIndex());
        const bool disc = type == SpringKind::Disc;
        const bool compression = type == SpringKind::Compression;
        panel_.SetShown(ends, compression);
        panel_.SetShown(length, compression);
        panel_.SetShown(end->button, compression || disc);
        end->shown = compression || disc;
        panel_.SetShown(legs, type == SpringKind::Torsion);
        for (QWidget* coiled : {static_cast<QWidget*>(wire), static_cast<QWidget*>(turns), static_cast<QWidget*>(left)}) {
            panel_.SetShown(coiled, !disc);
        }
        for (auto* flat : {inner, thickness, height}) {
            panel_.SetShown(flat, disc);
        }
        FeatureNode f = start_;
        for (const auto& write : writers_) {
            write(f);
        }
        const auto facts = generators::DescribeSpring(document::SpringOf(f));
        if (!facts) {
            note->clear();
            return;
        }
        const auto& s = facts.value;
        const auto size = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        QStringList lines;
        switch (type) {
        case SpringKind::Compression:
            lines << Tr("Rate %1 N/mm").arg(s.rate, 0, 'f', 2)
                  << Tr("Pressed together: %1, %2 N, %3 MPa in the wire")
                         .arg(size(s.solidLength)).arg(s.fullLoad, 0, 'f', 0).arg(s.fullLoadStress, 0, 'f', 0);
            break;
        case SpringKind::Extension:
            lines << Tr("Rate %1 N/mm").arg(s.rate, 0, 'f', 2) << Tr("Length inside the hooks %1").arg(size(s.length));
            break;
        case SpringKind::Torsion: lines << Tr("Rate %1 N mm per degree").arg(s.rate, 0, 'f', 2); break;
        case SpringKind::Disc: lines << Tr("Pressed flat: %1 N").arg(s.fullLoad, 0, 'f', 0); break;
        }
        const auto gap = [&]() {
            using Out = kernel::Result<double>;
            if (f.toolFaceId.empty()) {
                return Out::Failure({});
            }
            kernel::Plane3 from{f.origin, AxisOf(f), {}};
            if (!f.targetBodyId.empty()) {
                const auto on = workspace_.session_.GetFacePlane(f.targetBodyId, f.targetFaceId);
                if (!on) {
                    return Out::Failure(on.error); // It stands around the axis of a round face.
                }
                from = on.value;
            }
            const double side = ValueOf(f, param::kFlipped) != 0.0 ? -1.0 : 1.0;
            from.normal = {from.normal.x * side, from.normal.y * side, from.normal.z * side};
            const double lift = ValueOf(f, param::kOffset);
            from.origin = {from.origin.x + from.normal.x * lift, from.origin.y + from.normal.y * lift,
                           from.origin.z + from.normal.z * lift};
            const auto to = workspace_.session_.GetFacePlane(f.toolBodyId, f.toolFaceId);
            return to ? document::SpringGap(from, to.value) : Out::Failure(to.error);
        }();
        if (gap) {
            const auto pressed = gap.value > 0.0 ? generators::PressInto(document::SpringOf(f), gap.value)
                                                 : kernel::Result<generators::PressedSpring>::Failure({});
            if (pressed && pressed.value.isLoose) {
                lines << Tr("The gap of %1 is longer than the spring, so it is loose").arg(size(gap.value));
            } else if (pressed) {
                lines << Tr("In the gap of %1: %2 N").arg(size(gap.value)).arg(pressed.value.force, 0, 'f', pressed.value.force < 100.0 ? 1 : 0);
            }
        }
        note->setText(lines.join(QLatin1Char('\n')));
    });
}

void FeatureForm::Bearing() {
    using generators::BearingSeries;
    auto* face = Stand(60.0);
    auto* series = Choice(param::kKind, "type", Tr("Series:"),
                          {Tr("Deep groove ball 60"), Tr("Deep groove ball 62"), Tr("Deep groove ball 63"),
                           Tr("Cylindrical roller NJ 2"), Tr("Cylindrical roller NJ 3"), Tr("Thrust ball 511")},
                          1);
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"), {});
    const double shaft = IsNew() ? FaceDiameter(face) : 0.0;
    const auto fill = [this, size](int index, double bore) {
        const auto type = static_cast<BearingSeries>(index);
        const QSignalBlocker quiet(size);
        size->clear();
        int best = 0;
        double nearest = 1.0e9;
        for (const auto& s : generators::BearingSizes(type)) {
            size->addItem(Tr("%1: bore %2, outside %3, width %4")
                              .arg(QString::fromStdString(generators::BearingName(type, s.bore)), Mm(s.bore), Mm(s.outer),
                                   Mm(s.width)),
                          s.bore);
            if (std::abs(s.bore - bore) < nearest) {
                nearest = std::abs(s.bore - bore);
                best = size->count() - 1;
            }
        }
        size->setCurrentIndex(best);
    };
    fill(series->currentIndex(), shaft > 0.0 ? shaft : Value(param::kBore, 20.0));
    connect(series, &QComboBox::currentIndexChanged, size,
            [size, fill](int index) { fill(index, size->currentData().toDouble()); });
    OnRead([size](FeatureNode& f) { f.parameters[param::kBore] = size->currentData().toDouble(); });
}

namespace {

/// What a bolt can hold, and how its strength classes are called
void ShowBoltFacts(const generators::BoltSize& bolt, QComboBox& grade, QLabel& note) {
    const QStringList grades = bolt.inch ? QStringList{DesktopWorkspace::tr("SAE grade 5"), DesktopWorkspace::tr("SAE grade 8"), DesktopWorkspace::tr("ASTM A574")}
                                          : QStringList{DesktopWorkspace::tr("8.8"), DesktopWorkspace::tr("10.9"), DesktopWorkspace::tr("12.9")};
    for (int i = 0; i < grades.size(); ++i) {
        grade.setItemText(i, grades[i]);
    }
    const auto strength = generators::StrengthOf(bolt, static_cast<generators::BoltClass>(grade.currentIndex()));
    note.setText(DesktopWorkspace::tr("Each bolt can clamp with %1 kN. That takes about %2 N m, with an ordinary dry thread.")
                      .arg(strength.preload / 1000.0, 0, 'f', 1)
                      .arg(strength.torque, 0, 'g', 3));
}

} // namespace

/// The bodies under the first one that the bolts go through
PickField* FeatureForm::BoltBodies(const PickField* face) {
    PickField others;
    others.request = Tr("Select the other bodies that the bolts go through");
    others.kinds = {Kind::Body};
    others.many = true;
    others.manyBodies = true;
    others.optional = true;
    auto* bodies = panel_.AddPickField(QStringLiteral("toolBodies"), Tr("Other bodies:"), others);
    Fill(bodies, Kind::Body, {}, start_.toolBodyIds);
    if (const auto all = workspace_.session_.ListBodies(); IsNew() && all.size() == 2 && !face->items.empty()) {
        Fill(bodies, Kind::Body, {}, {all[0].id == face->BodyId() ? all[1].id : all[0].id});
    }
    OnRead([bodies](FeatureNode& f) { f.toolBodyIds = bodies->Ids(Kind::Body); });
    return bodies;
}

/// Takes the flat face that a sketch was drawn on, if it is still there.
void FeatureForm::TakeFaceOfSketch(PickField* face, const QComboBox* sketch) {
    const auto chosen = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
    if (!chosen || chosen->targetFaceId.empty()) {
        return;
    }
    const auto faces = workspace_.session_.ListFaces(chosen->targetBodyId);
    if (std::ranges::any_of(faces, [&](const auto& each) { return each.id == chosen->targetFaceId; })) {
        Fill(face, Kind::Face, chosen->targetBodyId, {chosen->targetFaceId});
    }
}

/// Takes the bodies behind the click, until the user picks others. The bolt skips those that it misses.
void FeatureForm::FindBodiesBehind(PickField* bodies, const HolePlaceInputs& at, const std::function<bool()>& inHoles) {
    auto filled = std::make_shared<std::vector<std::string>>(bodies->Ids(Kind::Body));
    OnChange([=, this]() {
        if (inHoles() && !filled->empty() && bodies->Ids(Kind::Body) == *filled) {
            filled->clear(); // Each hole finds the bodies under it.
            panel_.SetItems(bodies, {});
        }
        const auto axis = HoleAt(at);
        if (!axis || bodies->Ids(Kind::Body) != *filled) {
            return;
        }
        std::vector<std::string> behind;
        for (const auto& body : workspace_.session_.ListBodies()) {
            if (body.id != at.face->BodyId() && !workspace_.hiddenBodies_.contains(body.id) && Crosses(*axis, body.bounds)) {
                behind.push_back(body.id);
            }
        }
        if (behind != *filled) {
            *filled = behind;
            bodies->items.clear();
            Fill(bodies, Kind::Body, {}, behind);
        }
    });
}

void FeatureForm::BoltedJoint() {
    using generators::BoltHead;
    auto* place = panel_.AddChoice(QStringLiteral("place"), Tr("Place:"), {Tr("At one point of a face")});
    const auto inHoles = [place]() { return place->currentData().toBool(); };
    auto* holes = BoltHoles(inHoles); // First, because it takes the holes that were selected before the command.
    HolePlaceInputs at = AddHolePlace(Tr("Click where the bolt goes on the flat face under its head"));
    auto* face = at.face;
    at.onFace = [place]() { return place->currentIndex() == 0; };
    QComboBox* sketch = nullptr;
    if (workspace_.HasSketch()) {
        place->addItem(Tr("At the points of a sketch"));
        sketch = SketchChoice("sketch", Tr("Sketch:"), Shape::Points, start_.referenceFeatureId);
        const auto chosen = workspace_.session_.GetFeature(sketch->currentData().toString().toStdString());
        const bool hasPoints = chosen && chosen->sketch && !document::LoosePointsOf(*chosen->sketch).empty();
        place->setCurrentIndex((IsNew() ? hasPoints : !start_.referenceFeatureId.empty()) ? 1 : 0);
    }
    place->addItem(Tr("In holes that are there"), true);
    at.needsFace = [inHoles]() { return !inHoles(); }; // The heads of a sketch's bolts lie on it too.
    if (!holes->items.empty()) {
        place->setCurrentIndex(place->count() - 1);
    }
    OnRead([place, sketch, at](FeatureNode& f) {
        f.referenceFeatureId = place->currentIndex() == 1 && sketch ? sketch->currentData().toString().toStdString() : std::string();
        ReadHolePlace(at, f);
    });
    if (sketch && IsNew()) {
        const auto take = [=, this]() {
            if (place->currentIndex() == 1 && face->items.empty()) {
                TakeFaceOfSketch(face, sketch);
            }
        };
        take();
        connect(place, &QComboBox::currentIndexChanged, this, take);
        connect(sketch, &QComboBox::currentIndexChanged, this, take);
    }
    auto* bodies = BoltBodies(face);

    auto* head = Choice(param::kKind, "head", Tr("Bolt:"),
                        {Tr("Hex head"), Tr("Socket head"), Tr("Countersunk")}, 0);
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"), {});
    for (const auto& s : generators::BoltSizes()) {
        size->addItem(QString::fromStdString(generators::BoltThreadName(s)), s.diameter);
    }
    if (const auto* chosen = generators::FindBoltSize(Value(param::kDiameter, 8.0))) {
        size->setCurrentIndex(static_cast<int>(chosen - generators::BoltSizes().data()));
    }
    OnRead([size](FeatureNode& f) { f.parameters[param::kDiameter] = size->currentData().toDouble(); });
    auto* end = Choice(param::kEnd, "end", Tr("Held by:"), {Tr("A nut"), Tr("A threaded hole in the last body")}, 0);
    auto* washer = Check(param::kHeadWasher, "headWasher", Tr("Washer under the head"), true);
    auto* nutWasher = Check(param::kNutWasher, "nutWasher", Tr("Washer under the nut"), true);
    auto* engagement = Length(param::kEngagement, "engagement", Tr("Length in the thread (0 is automatic):"), 0.0, 0.0);
    Length(param::kLength, "length", Tr("Bolt length (0 is automatic):"), 0.0, 0.0);
    Check(param::kModeled, "modeled", Tr("Cut the threads into the solids"));
    auto* grade = Choice(param::kGrade, "grade", Tr("Strength class:"), {Tr("8.8"), Tr("10.9"), Tr("12.9")}, 0);
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    PlaceByClicks(at);
    if (IsNew()) {
        FindBodiesBehind(bodies, at, inHoles);
    }
    OnChange([=, this]() {
        const bool atPoint = place->currentIndex() == 0;
        panel_.SetShown(holes->button, inHoles());
        const bool nut = end->currentIndex() == static_cast<int>(document::BoltEnd::Nut);
        if (sketch) {
            panel_.SetShown(sketch, !atPoint && !inHoles());
        }
        ShowHolePlace(at);
        panel_.SetShown(washer, head->currentIndex() != static_cast<int>(BoltHead::Countersunk));
        panel_.SetShown(nutWasher, nut);
        panel_.SetShown(engagement, !nut);
        if (const auto* bolt = generators::FindBoltSize(size->currentData().toDouble())) {
            ShowBoltFacts(*bolt, *grade, *note);
        }
    });
    FitBoltToHoles(size, holes, inHoles);
    ReadBoltHoles(holes, at.face, inHoles); // Last, because it copies all other choices.
}

} // namespace spark3d::ui::desktop
