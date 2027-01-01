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
                                 tr("Adds bolts, nuts and washers, and drills their holes"))),
               large(CommandItem("fillHolesButton", tr("Fill\nHoles"), "design.fill_holes",
                                 tr("Puts fitting screws into all holes that go through several parts")))}},
             {tr("Frame"),
              {large(CommandItem("frameButton", tr("Frame"), "design.frame",
                                 tr("Puts steel sections along lines or edges and joins their corners"))),
               large(CommandItem("trimMemberButton", tr("Trim\nMember"), "design.trim_member",
                                 tr("Ends a member at a face, or fits it around another body"))),
               large(CommandItem("endCapButton", tr("End Cap"), "design.end_cap", tr("Closes the ends of a member with plates"))),
               large(CommandItem("gussetButton", tr("Gusset"), "design.gusset", tr("Stiffens a corner with a plate"))),
               large({QStringLiteral("cutListButton"), tr("Cut List"), QStringLiteral("cut-list"),
                      [this]() { OnShowCutList(); }, tr("Lists the lengths and angles to cut")})}},
             {tr("Weld"), // Also on the tab Assemble, which a part does not have
              {large(CommandItem("bodyWeldButton", tr("Weld"), "asm.weld", tr("Welds two parts together, with a solid bead and the groove for it"))),
               large(CommandItem("bodyWeldAllButton", tr("Weld All\nJoints"), "asm.weld_all",
                                 tr("Finds every place where parts meet and proposes a weld for each")))}},
             {tr("Pipe and Cable"),
              {large(CommandItem("pipeButton", tr("Pipe"), "design.pipe",
                                 tr("Runs a bent tube, or pipes with elbows and flanges, along lines"))),
               large(CommandItem("harnessButton", tr("Harness"), "design.harness",
                                 tr("Runs a bundle of wires along lines and gives the length of each")))}},
             {tr("Power Transmission"),
              {large(CommandItem("gearsButton", tr("Gears"), "design.gears", tr("Makes two gears that run together"))),
               large(CommandItem("shaftButton", tr("Shaft"), "design.shaft", tr("Makes a stepped shaft with keyways"))),
               large(CommandItem("bearingButton", tr("Bearing"), "design.bearing", tr("Adds a standard bearing"))),
               large(CommandItem("beltButton", tr("Belt or\nChain"), "design.belt", tr("Makes a V-belt, toothed belt or roller chain with its two wheels"))),
               large(CommandItem("trackButton", tr("Track"), "design.track", tr("Makes the track of a tracked vehicle: links with pads around two wheels"))),
               large(CommandItem("camButton", tr("Cam"), "design.cam", tr("Makes a cam from the motion of its follower"))),
               large(CommandItem("splineButton", tr("Spline"), "design.spline", tr("Cuts the teeth of a splined shaft or hub into a round face"))),
               large(CommandItem("oRingButton", tr("O-Ring"), "design.o_ring", tr("Cuts the groove for an O-ring and adds the ring")))}},
             {tr("Mold"),
              {large(CommandItem("moldButton", tr("Mold"), "design.mold",
                                 tr("Makes the cavity and core of a mold around a part"))),
               large(CommandItem("moldCoolingButton", tr("Cooling"), "design.mold_cooling",
                                 tr("Drills channels for cooling water into a piece of a mold"))),
               large(CommandItem("ejectorPinsButton", tr("Ejector\nPins"), "design.ejector_pins",
                                 tr("Adds the pins that push the part off the core of a mold"))),
               large(CommandItem("moldBaseButton", tr("Mold\nBase"), "design.mold_base",
                                 tr("Adds the plates, guides and screws around the two halves of a mold")))}},
             {tr("Spring"),
              {large(CommandItem("springButton", tr("Spring"), "design.spring",
                                 tr("Makes a compression, extension, torsion or disc spring")))}},
             {tr("Calculate"),
              {large({QStringLiteral("calculatorsButton"), tr("Calculators"), QStringLiteral("calculator"),
                      [this]() { OnShowCalculators(); }, tr("Checks the strength and life of gears, bearings, shafts, beams, bolts, welds and more")})}}}),
        tr("Design"));
}

} // namespace spark3d::ui::desktop
