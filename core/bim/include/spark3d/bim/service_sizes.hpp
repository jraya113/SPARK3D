#pragma once

#include "spark3d/bim/equipment.hpp"

#include <string>
#include <vector>

/// Sizes of ducts and pipes from what flows through them
namespace spark3d::bim {

struct SizeRules {
    double airSpeed = 4.0;       // m/s at most
    double airFriction = 1.0;    // Pa/m at most
    double waterSpeed = 2.0;     // m/s at most, for drinking water
    double heatFriction = 100.0; // Pa/m at most, for heating
    double heatDrop = 10.0;      // K between the flow and the return of the heating
    bool isUs = false;           // Sizes in inches
};

struct RunSize {
    std::string id;
    std::string name;
    double flow = 0.0;     // l/s
    double oldWidth = 0.0; // Meters. Of pipes the outside
    double oldHeight = 0.0;
    double width = 0.0;
    double height = 0.0;
    double speed = 0.0;    // m/s with the new size
    double friction = 0.0; // Pa/m
};
struct Network { // All that one fan, boiler or water meter feeds
    std::string source; // Its name
    Service service = Service::Air;
    double flow = 0.0; // l/s
    double loss = 0.0; // Pa on the way to the least favorable device, with bends and branches
    std::string farthest; // That device
};
struct SizePlan {
    std::vector<RunSize> runs;
    std::vector<Network> networks;
    std::vector<std::string> notes;
};
/// Adds up the devices behind each duct and pipe. Fails when nothing is connected, or when runs form a ring.
[[nodiscard]] Result<SizePlan> PlanSizes(const IfcDocument& building, const SizeRules& rules);
void GiveSizes(IfcDocument& building, const SizePlan& plan);

/// How much rubs at the wall, after Colebrook and White, or 64 / Re for slow flows
[[nodiscard]] double FrictionFactor(double reynolds, double roughnessToDiameter);
/// The most that flows at a time through a pipe for drinking water of a home, in l/s: DIN 1988-300
[[nodiscard]] double PeakWaterFlow(double sum, double largest);

} // namespace spark3d::bim
