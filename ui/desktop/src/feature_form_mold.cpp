// The inputs of the two halves of a mold.
#include "feature_form.hpp"

#include <QCheckBox>
#include <QComboBox>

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
}

} // namespace spark3d::ui::desktop
