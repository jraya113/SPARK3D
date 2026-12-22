#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"

#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildDesignTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Fasten"),
              {large(CommandItem("boltedJointButton", tr("Bolted\nJoint"), "design.bolts",
                                 tr("Adds bolts, nuts and washers, and drills their holes")))}},
             {tr("Power Transmission"),
              {large(CommandItem("gearsButton", tr("Gears"), "design.gears", tr("Makes two gears that run together"))),
               large(CommandItem("shaftButton", tr("Shaft"), "design.shaft", tr("Makes a stepped shaft with keyways"))),
               large(CommandItem("bearingButton", tr("Bearing"), "design.bearing", tr("Adds a standard bearing")))}},
             {tr("Spring"),
              {large(CommandItem("springButton", tr("Spring"), "design.spring",
                                 tr("Makes a compression, extension, torsion or disc spring")))}}}),
        tr("Design"));
}

} // namespace spark3d::ui::desktop
