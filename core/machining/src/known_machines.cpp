#include "spark3d/machining/known_machines.hpp"

#include "spark3d/machining/job.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::machining {

namespace {

constexpr double kInch = 25.4;

/// 0 is not known, as in Machine.
Machine Router(std::string name, kernel::Vec3 travel, double fastest = 0.0, double fastestSpindle = 0.0) {
    Machine out = UsualMachine(MachineKind::Mill, Controller::Grbl);
    out.name = std::move(name);
    out.travel = travel;
    out.fastest = fastest;
    out.rapid = fastest > 0.0 ? fastest : out.rapid;
    out.fastestSpindle = fastestSpindle;
    return out;
}

Machine Router(std::string name, double inchesX, double inchesY, double inchesZ, double inchesPerMinute = 0.0) {
    return Router(std::move(name), kernel::Vec3{inchesX * kInch, inchesY * kInch, inchesZ * kInch}, inchesPerMinute * kInch);
}

/// These take a tool with M6 and measure its length themselves. Their firmware comes from Smoothieware, not from GRBL.
Machine Carvera(std::string name, kernel::Vec3 travel, double fastest, double fastestSpindle) {
    Machine out = Router(std::move(name), travel, fastest, fastestSpindle);
    out.controller = Controller::Other;
    out.changesTools = true;
    return out;
}

Machine Laser(std::string name, double x, double y, double fastest) {
    Machine out = UsualMachine(MachineKind::Laser, Controller::Grbl);
    out.name = std::move(name);
    out.travel = {x, y, 0.0};
    out.fastest = fastest;
    out.rapid = fastest;
    return out;
}

bool SlowDown(double& feed, const Machine& machine) {
    if (!(machine.fastest > 0.0) || feed <= machine.fastest) {
        return false;
    }
    feed = machine.fastest;
    return true;
}

bool SlowDown(double& spindle, double& feed, double& plunge, const Machine& machine) {
    bool isChanged = false;
    if (machine.fastestSpindle > 0.0 && spindle > machine.fastestSpindle) {
        const double part = machine.fastestSpindle / spindle;
        spindle = machine.fastestSpindle;
        feed *= part;
        plunge *= part;
        isChanged = true;
    }
    isChanged = SlowDown(feed, machine) || isChanged;
    return SlowDown(plunge, machine) || isChanged;
}

} // namespace

// From the pages of the makers and of Easel, December 2026. Where two pages differ, the smaller number is here.
const std::vector<Machine>& KnownMachines() {
    static const std::vector<Machine> kAll{
        Carvera("Makera Carvera", {360.0, 240.0, 140.0}, 6000.0, 15000.0),
        Carvera("Makera Carvera Air", {300.0, 200.0, 130.0}, 4000.0, 13000.0),
        Router("FoxAlien Masuter Pro", {400.0, 400.0, 60.0}, 0.0, 10000.0),
        Router("Genmitsu 3018-PRO", {300.0, 180.0, 45.0}, 1000.0),
        Router("Genmitsu 3018-PROVer", {260.0, 155.0, 35.0}, 0.0, 10000.0),
        Router("Genmitsu 3018-PROVer V2", {290.0, 180.0, 40.0}),
        Router("Genmitsu 4040-PRO", {400.0, 400.0, 78.0}),
        Router("Genmitsu PROVerXL 4030 V2", {400.0, 300.0, 110.0}, 5000.0, 10000.0),
        Router("Genmitsu PROVerXL 6050 Plus", {600.0, 500.0, 115.0}, 2000.0, 12000.0),
        Router("Inventables X-Carve 1000 mm", {750.0, 750.0, 0.0}),
        Router("Shapeoko 5 Pro 2x2", 24.53, 24.53, 6.1),
        Router("Shapeoko 5 Pro 4x2", 48.7, 24.53, 6.1),
        Router("Shapeoko 5 Pro 4x4", 48.7, 48.7, 6.1),
        Router("Sienci LongMill MK2.5 12x30", 32.0, 14.0, 4.9),
        Router("Sienci LongMill MK2.5 30x30", 32.0, 34.0, 4.9),
        Router("Sienci LongMill MK2.5 48x30", 50.0, 34.0, 4.9),
        Router("Sienci LongMill MK3 30x30", 32.0, 32.0, 5.1, 275.0),
        Laser("Creality Falcon2 22W", 400.0, 415.0, 25000.0),
        Laser("Ortur Laser Master 3", 400.0, 400.0, 20000.0),
        Laser("Sculpfun S9", 410.0, 400.0, 6000.0),
        Laser("Sculpfun S30 Pro Max", 370.0, 360.0, 25000.0),
    };
    return kAll;
}

int SlowDownToMachine(MillSetup& setup) {
    return static_cast<int>(std::count_if(setup.operations.begin(), setup.operations.end(), [&](Operation& each) {
        return SlowDown(each.spindle, each.feed, each.plunge, setup.machine);
    }));
}

int SlowDownToMachine(FlatSetup& setup) {
    auto& process = setup.process;
    if (setup.machine.kind == MachineKind::Mill) {
        return SlowDown(process.spindle, process.feed, process.plunge, setup.machine) ? 1 : 0;
    }
    return SlowDown(process.feed, setup.machine) ? 1 : 0;
}

} // namespace spark3d::machining
