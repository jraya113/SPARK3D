// The inputs of Track. See feature_form.hpp.
#include "background_work.hpp"
#include "feature_form.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/prepared_shapes.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QToolButton>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::TrackParts;
using generators::TrackPad;

void FeatureForm::Track() {
    if (IsNew()) {
        start_.parameters[param::kAxis] = 1.0; // The wheels stand upright, and the vehicle drives along X.
    }
    const generators::TrackSpec usual;
    auto* face = Stand(80.0);
    const double shaft = IsNew() ? FaceDiameter(face) : 0.0; // A wheel on a shaft gets its bore.
    auto* make = Choice(param::kMake, "make", Tr("Make:"), {Tr("Wheels and track"), Tr("Only the wheels"), Tr("Only the track"), Tr("One link and its pin")}, 0);
    make->setToolTip(Tr("One link lies flat with its pad up, ready for a 3D printer"));
    Positive(param::kPitch, "pitch", Tr("Length of a link:"), usual.pitch)->setToolTip(Tr("From pin to pin"));
    auto* teeth = Number(param::kTeeth, "teeth", Tr("Teeth, first wheel:"), Unit::Count, usual.teeth, 6.0, 120.0);
    auto* teeth2 = Number(param::kTeeth2, "teeth2", Tr("Teeth, second wheel:"), Unit::Count, usual.matingTeeth, 6.0, 120.0);
    auto* distance = Positive(param::kDistance, "distance", Tr("Between the axes:"), usual.centerDistance);
    distance->setToolTip(Tr("Changes a little, so that whole links fit"));
    Positive(param::kWidth, "width", Tr("Track width:"), usual.width);
    Positive(param::kThickness, "thickness", Tr("Link thickness:"), usual.thickness);
    Positive(param::kDiameter, "pin", Tr("Pin diameter:"), usual.pin);
    Length(param::kClearance, "play", Tr("Play:"), usual.play, 0.0)->setToolTip(Tr("Around the pins, between the links, and beside the teeth"));
    Positive(param::kOpening, "window", Tr("Window for the teeth:"), usual.window)->setToolTip(Tr("Its width, across the track"));
    auto* pad = Choice(param::kKind, "pad", Tr("Pads:"), {Tr("None"), Tr("Flat"), Tr("Bar"), Tr("Chevron")}, static_cast<int>(usual.pad));
    auto* padHeight = Positive(param::kHeight, "padHeight", Tr("Pad height:"), usual.padHeight);

    struct Hub {
        ValueBox* bore;
        ValueBox* diameter;
        ValueBox* length;
        QCheckBox* keyway;
    };
    const Hub first{Length(param::kBore, "bore", Tr("Bore, first (0 is none):"), shaft, 0.0), Length(param::kHubDiameter, "hubDiameter", Tr("Hub diameter, first:"), 0.0, 0.0),
                    Length(param::kHubLength, "hubLength", Tr("Hub length, first:"), 0.0, 0.0), Check(param::kKeyway, "keyway", Tr("Keyway in the first bore"))};
    const Hub second{Length(param::kBore2, "bore2", Tr("Bore, second (0 is none):"), 0.0, 0.0), Length(param::kHubDiameter2, "hubDiameter2", Tr("Hub diameter, second:"), 0.0, 0.0),
                     Length(param::kHubLength2, "hubLength2", Tr("Hub length, second:"), 0.0, 0.0), Check(param::kKeyway2, "keyway2", Tr("Keyway in the second bore"))};
    slowPreviewMs_ = 20000; // The window stays alive meanwhile, and a tablet needs about 4 s.
    forPreview_ = [this](const FeatureNode& f) {
        WorkAside([f]() { viewport::PrepareParts(document::MakeTrackAhead(f)); },
                  [this]() {
                      panel_.SetHint(Tr("Making the track…"));
                      panel_.SetMessage({});
                  });
        panel_.SetHint({});
    };
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnChange([=, this]() {
        const auto parts = static_cast<TrackParts>(make->currentIndex());
        const bool isWhole = parts != TrackParts::OnlyLink;
        const bool hasWheels = isWhole && parts != TrackParts::OnlyTrack;
        for (ValueBox* box : {teeth, teeth2, distance}) {
            panel_.SetShown(box, isWhole);
        }
        panel_.SetShown(padHeight, pad->currentIndex() != static_cast<int>(TrackPad::None));
        for (const Hub& hub : {first, second}) {
            panel_.SetShown(hub.bore, hasWheels);
            panel_.SetShown(hub.diameter, hasWheels);
            panel_.SetShown(hub.length, hasWheels && hub.diameter->value() > 0.0);
            panel_.SetShown(hub.keyway, hasWheels && hub.bore->value() > 0.0);
        }
        const auto facts = generators::DescribeTrack(document::TrackOf(Now()));
        if (!isWhole || !facts) {
            note->clear(); // The preview says what is wrong.
            return;
        }
        const auto& d = facts.value;
        const auto size = [this](double mm) { return viewport::LengthText(mm, panel_.Unit()); };
        note->setText(QStringList{Tr("%1 links, track length %2").arg(d.links).arg(size(d.length)), Tr("Center distance %1").arg(size(d.centerDistance)),
                                  Tr("Height over the pads %1").arg(size(d.height)), Tr("Drive diameter of the first wheel %1, for Vehicle").arg(size(d.driveDiameter))}
                          .join(QLatin1Char('\n')));
    });
}

} // namespace spark3d::ui::desktop
