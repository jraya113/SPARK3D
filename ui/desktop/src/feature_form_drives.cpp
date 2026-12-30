// The inputs of Belt or Chain, Cam, Spline and O-Ring. See feature_form.hpp.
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
#include <string>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;

FeatureNode FeatureForm::Now() const {
    FeatureNode f = start_;
    for (const auto& write : writers_) {
        write(f);
    }
    return f;
}

void FeatureForm::BeltDrive() {
    using generators::DriveKind;
    auto* face = Stand(80.0);
    const double shaft = IsNew() ? FaceDiameter(face) : 0.0; // A wheel on a shaft gets its bore.
    auto* kind = Choice(param::kKind, "type", Tr("Type:"), {Tr("V-belt"), Tr("Toothed belt"), Tr("Roller chain")}, 0);
    // The sizes of each kind differ, so each has its own list.
    std::array<QComboBox*, 3> sizes{};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        const auto name = QStringLiteral("size%1").arg(i);
        sizes[i] = panel_.AddChoice(name, Tr("Size:"), {});
        for (const auto& size : generators::DriveSizes(static_cast<DriveKind>(i))) {
            sizes[i]->addItem(QString::fromStdString(size));
        }
        const int usual = i == 0 ? sizes[i]->findText(QStringLiteral("SPA")) : i == 1 ? sizes[i]->findText(QStringLiteral("T5"))
                                                                                 : sizes[i]->findText(QStringLiteral("08B"));
        const bool isStored = !IsNew() && kind->currentIndex() == static_cast<int>(i);
        sizes[i]->setCurrentIndex(std::clamp(isStored ? Whole(param::kSize, 0) : std::max(usual, 0), 0, sizes[i]->count() - 1));
    }
    OnRead([=](FeatureNode& f) {
        f.parameters[param::kSize] = sizes[static_cast<std::size_t>(std::max(kind->currentIndex(), 0))]->currentIndex();
    });
    auto* make = Choice(param::kMake, "make", Tr("Make:"), {Tr("Wheels and belt"), Tr("Only the wheels"), Tr("Only the belt")}, 0);
    auto* diameter = Positive(param::kDiameter, "diameter", Tr("Diameter, first pulley:"), 100.0);
    diameter->setToolTip(Tr("The datum diameter, where the belt runs"));
    auto* diameter2 = Positive(param::kMatingDiameter, "diameter2", Tr("Diameter, second pulley:"), 200.0);
    auto* teeth = Number(param::kTeeth, "teeth", Tr("Teeth, first wheel:"), Unit::Count, 20.0, 6.0, 250.0);
    auto* teeth2 = Number(param::kTeeth2, "teeth2", Tr("Teeth, second wheel:"), Unit::Count, 40.0, 6.0, 250.0);
    Positive(param::kDistance, "distance", Tr("Between the axes:"), 300.0);
    Check(param::kStandard, "standard", Tr("Fit a standard length"), true)
        ->setToolTip(Tr("Changes the distance a little, so that a standard belt or a chain with an even number of links fits"));
    auto* strands = Number(param::kCount, "strands", Tr("Belts or strands:"), Unit::Count, 1.0, 1.0, 12.0);
    auto* width = Positive(param::kWidth, "width", Tr("Belt width:"), 15.0);
    auto* flanges = Check(param::kFlanges, "flanges", Tr("Flanges on the first pulley"), true);
    auto* links = Check(param::kLinks, "links", Tr("Show every link or tooth"), true);
    links->setToolTip(Tr("Turn this off to keep a long chain or belt quick to work with"));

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
        const auto type = static_cast<DriveKind>(kind->currentIndex());
        const auto parts = static_cast<document::DriveParts>(make->currentIndex());
        for (std::size_t i = 0; i < sizes.size(); ++i) {
            panel_.SetShown(sizes[i], static_cast<int>(i) == kind->currentIndex());
        }
        const bool isV = type == DriveKind::VBelt;
        panel_.SetShown(diameter, isV);
        panel_.SetShown(diameter2, isV);
        panel_.SetShown(teeth, !isV);
        panel_.SetShown(teeth2, !isV);
        panel_.SetShown(strands, type != DriveKind::TimingBelt);
        panel_.SetShown(width, type == DriveKind::TimingBelt);
        const bool hasWheels = parts != document::DriveParts::OnlyBelt;
        panel_.SetShown(flanges, type == DriveKind::TimingBelt && hasWheels);
        panel_.SetShown(links, !isV && parts != document::DriveParts::WithoutBelt);
        for (const Hub& hub : {first, second}) {
            panel_.SetShown(hub.bore, hasWheels);
            panel_.SetShown(hub.diameter, hasWheels);
            panel_.SetShown(hub.length, hasWheels && hub.diameter->value() > 0.0);
            panel_.SetShown(hub.keyway, hasWheels && hub.bore->value() > 0.0);
        }
        const auto facts = generators::DescribeDrive(document::DriveOf(Now()));
        if (!facts) {
            note->clear(); // The preview says why.
            return;
        }
        const auto& d = facts.value;
        const auto size = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        QStringList lines{Tr("Ratio 1 : %1").arg(d.ratio, 0, 'g', 4), Tr("Center distance %1").arg(size(d.centerDistance))};
        lines << (type == DriveKind::Chain        ? Tr("Chain length %1, %2 links").arg(size(d.length)).arg(d.pitches)
                  : type == DriveKind::TimingBelt ? Tr("Belt length %1, %2 teeth").arg(size(d.length)).arg(d.pitches)
                                                  : Tr("Belt length %1").arg(size(d.length)));
        lines << Tr("The smaller wheel is wrapped by %1°").arg(d.wrap, 0, 'f', 0);
        if (d.breakingLoad > 0.0) {
            lines << Tr("The chain breaks at %1 kN").arg(d.breakingLoad / 1000.0, 0, 'f', 1);
        }
        if (!d.note.empty()) {
            lines << Tr(d.note.c_str());
        }
        note->setText(lines.join(QLatin1Char('\n')));
    });
}

void FeatureForm::Cam() {
    using generators::CamKind;
    auto* face = Stand(40.0);
    const double shaft = IsNew() ? FaceDiameter(face) : 0.0;
    auto* kind = Choice(param::kKind, "type", Tr("Type:"), {Tr("Disc"), Tr("Plate that slides"), Tr("Drum with a groove")}, 0);
    Choice(param::kMethod, "motion", Tr("Motion:"),
           {Tr("Cycloidal"), Tr("Harmonic"), Tr("Polynomial 3-4-5"), Tr("Constant acceleration"), Tr("Constant speed")}, 0)
        ->setToolTip(Tr("How the follower gets up and down. Cycloidal and polynomial suit fast cams"));
    auto* base = Positive(param::kRadius, "base", Tr("Base radius:"), 25.0);
    Positive(param::kHeight, "lift", Tr("Lift:"), 10.0);
    Angle(param::kRiseDeg, "rise", Tr("Rises over:"), 120.0, 1.0, 360.0);
    Angle(param::kHoldDeg, "hold", Tr("Stays up for:"), 60.0, 0.0, 358.0);
    Angle(param::kFallDeg, "fall", Tr("Falls over:"), 120.0, 1.0, 360.0);
    Positive(param::kRadius2, "roller", Tr("Roller radius:"), 5.0);
    auto* offset = Length(param::kOffset2, "followerOffset", Tr("Follower beside the axis:"), 0.0);
    auto* width = Positive(param::kWidth, "width", Tr("Width:"), 12.0);
    if (IsNew()) {
        // A drum has to be longer than a disc is wide.
        QObject::connect(kind, &QComboBox::currentIndexChanged, width, [width](int now) {
            const bool isDrum = now == static_cast<int>(CamKind::Cylinder);
            if (width->value() == (isDrum ? 12.0 : 40.0)) {
                width->setValue(isDrum ? 40.0 : 12.0);
            }
        });
    }
    auto* length = Positive(param::kLength, "length", Tr("Length of a cycle:"), 200.0);
    auto* depth = Positive(param::kDepth, "depth", Tr("Depth of the groove:"), 6.0);
    auto* bore = Length(param::kBore, "bore", Tr("Bore (0 is none):"), shaft, 0.0);
    auto* hub = Length(param::kHubDiameter, "hubDiameter", Tr("Hub diameter:"), 0.0, 0.0);
    auto* hubLength = Length(param::kHubLength, "hubLength", Tr("Hub length:"), 0.0, 0.0);
    auto* keyway = Check(param::kKeyway, "keyway", Tr("Keyway"), generators::KeyForShaft(shaft).has_value());
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const auto type = static_cast<CamKind>(kind->currentIndex());
        const bool turns = type != CamKind::Linear;
        panel_.SetLabel(width, type == CamKind::Cylinder ? Tr("Drum length:") : Tr("Width:"));
        panel_.SetLabel(base, type == CamKind::Disc     ? Tr("Base radius:")
                              : type == CamKind::Linear ? Tr("Lowest height:")
                                                        : Tr("Drum radius:"));
        panel_.SetShown(offset, type == CamKind::Disc);
        panel_.SetShown(length, !turns);
        panel_.SetShown(depth, type == CamKind::Cylinder);
        panel_.SetShown(bore, turns);
        panel_.SetShown(hub, turns);
        panel_.SetShown(hubLength, turns && hub->value() > 0.0);
        panel_.SetShown(keyway, turns && bore->value() > 0.0);
        const auto facts = generators::DescribeCam(document::CamOf(Now()));
        if (!facts) {
            note->clear();
            return;
        }
        QStringList lines{Tr("Largest pressure angle %1°").arg(facts.value.largestPressureAngle, 0, 'f', 1)};
        if (facts.value.largestPressureAngle > 30.0) {
            lines << Tr("More than 30° can jam a sliding follower. A larger base or a longer rise helps.");
        }
        if (facts.value.undercut) {
            lines << Tr("The roller is too large for the bends, so the follower would not reach every height.");
        }
        note->setText(lines.join(QLatin1Char('\n')));
    });
}

bool FeatureForm::IsHoleFace(const PickField* face) const {
    if (face->items.empty()) {
        return false;
    }
    const auto shape = workspace_.session_.GetBodyShape(face->BodyId());
    const auto index = workspace_.session_.ResolveFaceIndex(face->BodyId(), face->FirstId());
    return shape && index && kernel::IsHoleWall(shape.value, *index);
}

void FeatureForm::SplineCut() {
    using generators::SplineKind;
    auto* face = TargetFace(Tr("Select the round face of a shaft, or the wall of a hole"));
    auto* kind = Choice(param::kKind, "type", Tr("Type:"), {Tr("Straight sides (ISO 14)"), Tr("Involute (30°)")}, 0);
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"), {});
    for (const auto& s : generators::ParallelSplines()) {
        size->addItem(QString::fromStdString(s.Name()));
    }
    size->setCurrentIndex(std::clamp(Whole(param::kSize, 0), 0, size->count() - 1));
    OnRead([size](FeatureNode& f) { f.parameters[param::kSize] = size->currentIndex(); });
    auto* module = Positive(param::kModule, "module", Tr("Module:"), 2.0);
    auto* teeth = Number(param::kTeeth, "teeth", Tr("Teeth:"), Unit::Count, 12.0, 6.0, 100.0);
    Length(param::kLength, "length", Tr("Length (0 is the whole face):"), 0.0, 0.0);
    Length(param::kOffset, "offset", Tr("Start from the end:"), 0.0, 0.0);
    auto* play = Length(param::kClearance, "play", Tr("Play between the sides:"), 0.05, 0.0, 1.0);
    Check(param::kFlipped, "flipped", Tr("From the other end"));
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    // A face that was just picked chooses the size that fits it.
    auto fitted = std::make_shared<std::string>(IsNew() ? std::string() : face->FirstId());
    OnChange([=, this]() {
        const double diameter = FaceDiameter(face);
        const bool isHole = IsHoleFace(face);
        if (diameter > 0.0 && *fitted != face->FirstId()) {
            *fitted = face->FirstId();
            size->setCurrentIndex(generators::NearestSpline(diameter, !isHole));
        }
        const bool parallel = kind->currentIndex() == static_cast<int>(SplineKind::Parallel);
        panel_.SetShown(size, parallel);
        panel_.SetShown(module, !parallel);
        panel_.SetShown(teeth, !parallel);
        panel_.SetShown(play, isHole);
        const auto facts = generators::DescribeSpline(document::SplineOf(Now()));
        if (!facts || diameter <= 0.0) {
            note->clear();
            return;
        }
        const auto text = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        note->setText(isHole ? Tr("The hole is %1 wide. This hub needs one of at most %2.").arg(text(diameter), text(facts.value.hubInner))
                             : Tr("The shaft is %1 thick. This spline needs at least %2.").arg(text(diameter), text(facts.value.shaftOuter)));
    });
}

void FeatureForm::SealRing() {
    using generators::SealUse;
    auto* face = TargetFace(Tr("Select a round face of a shaft or bore, or a flat face"));
    auto* use = Choice(param::kKind, "type", Tr("Use:"), {Tr("Stands still"), Tr("Slides, as on a piston or rod")}, 0);
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Thickness:"), {});
    static constexpr std::array kThicknesses{1.78, 2.62, 3.53, 5.33, 6.99};
    for (const double each : kThicknesses) {
        size->addItem(viewport::LengthText(each, panel_.Unit()));
    }
    size->addItem(Tr("Other"));
    const double stored = Value(param::kThickness, 3.53);
    const auto known = std::find(kThicknesses.begin(), kThicknesses.end(), stored);
    size->setCurrentIndex(static_cast<int>(known - kThicknesses.begin()));
    auto* thickness = Positive(param::kThickness, "thickness", Tr("Other thickness:"), 3.53);
    OnRead([=](FeatureNode& f) {
        if (const auto i = static_cast<std::size_t>(size->currentIndex()); i < kThicknesses.size()) {
            f.parameters[param::kThickness] = kThicknesses[i];
            f.formulas.erase(param::kThickness);
        }
    });
    auto* diameter = Positive(param::kDiameter, "diameter", Tr("Groove diameter, middle:"), 40.0);
    auto* offset = Length(param::kOffset, "offset", Tr("From the end (0 is the middle):"), 0.0, 0.0);
    auto* u = Length(param::kOffsetU, "offsetU", Tr("Offset along 1:"), 0.0);
    auto* v = Length(param::kOffsetV, "offsetV", Tr("Offset along 2:"), 0.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("From the other end"));
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const double round = FaceDiameter(face);
        const bool isFlat = !face->items.empty() && round <= 0.0;
        panel_.SetShown(thickness, size->currentIndex() == static_cast<int>(kThicknesses.size()));
        panel_.SetShown(use, !isFlat);
        panel_.SetShown(diameter, isFlat);
        panel_.SetShown(u, isFlat);
        panel_.SetShown(v, isFlat);
        panel_.SetShown(offset, !isFlat);
        panel_.SetShown(flipped, !isFlat);
        const auto now = Now();
        const double t = now.parameters.at(param::kThickness);
        const auto how = isFlat ? SealUse::Flat : static_cast<SealUse>(use->currentIndex());
        const auto groove = generators::GrooveFor(t, how);
        if (!groove || face->items.empty()) {
            note->clear();
            return;
        }
        const auto text = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        const double inner = generators::RingFor(isFlat ? diameter->value() : round, t, how, IsHoleFace(face));
        note->setText(QStringList{Tr("Ring %1 x %2").arg(text(inner), text(t)),
                                  Tr("Groove %1 deep and %2 wide").arg(text(groove.value.depth), text(groove.value.width)),
                                  Tr("Pressed together by %1 %, and fills %2 % of the groove")
                                      .arg(groove.value.squeeze, 0, 'f', 0)
                                      .arg(groove.value.fill, 0, 'f', 0),
                                  Tr("Check the maker's catalog for pressure, temperature and speed.")}
                          .join(QLatin1Char('\n')));
    });
}

} // namespace spark3d::ui::desktop
