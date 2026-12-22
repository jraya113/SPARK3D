#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"
#ifdef SPARK3D_HAS_AIRCRAFT
#include "aircraft.hpp"
#endif

#include <QTabWidget>

namespace spark3d::ui::desktop {

#ifdef SPARK3D_HAS_AIRCRAFT

void DesktopWorkspace::BuildAircraftTab() {
    aircraft_ = new Aircraft(*this);
    aircraftTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, aircraft_->BuildRibbon(this)), tr("Aircraft"));
}

void DesktopWorkspace::ShowAircraft(bool show) {
    aircraft_->ShowTab(show && viewport_);
}

#else

// Without JSBSim there is nothing to show, but a document keeps its aircraft.
void DesktopWorkspace::BuildAircraftTab() {}

void DesktopWorkspace::ShowAircraft(bool) {}

#endif

} // namespace spark3d::ui::desktop
