// The list of known machines, and speeds that a machine cannot reach.
#include "spark3d/machining/job.hpp"
#include "spark3d/machining/known_machines.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <string>

namespace {

using namespace spark3d::machining;

const Machine& Known(const std::string& name) {
    const auto& all = KnownMachines();
    const auto found = std::find_if(all.begin(), all.end(), [&](const Machine& each) { return each.name == name; });
    EXPECT_NE(found, all.end()) << name;
    return found == all.end() ? all.front() : *found;
}

TEST(MachiningMachines, KnownOnesMakeSense) {
    std::set<std::string> names;
    for (const auto& each : KnownMachines()) {
        SCOPED_TRACE(each.name);
        EXPECT_TRUE(names.insert(each.name).second) << "twice";
        for (const double length : {each.travel.x, each.travel.y}) {
            EXPECT_GT(length, 100.0);
            EXPECT_LT(length, 1500.0);
        }
        EXPECT_LT(each.travel.z, 200.0);
        EXPECT_TRUE(each.fastest == 0.0 || (each.fastest >= 1000.0 && each.fastest <= 30000.0));
        EXPECT_GT(each.rapid, 0.0);
        EXPECT_LE(each.slowestSpindle, each.fastestSpindle);
        EXPECT_NE(each.kind, MachineKind::Plasma);
        EXPECT_FALSE(each.controller == Controller::Grbl && each.changesTools) << "GRBL knows no G43";
    }
    EXPECT_NEAR(Known("Shapeoko 5 Pro 4x2").travel.x, 1236.98, 1e-6);
    EXPECT_TRUE(Known("Makera Carvera").changesTools);
}

TEST(MachiningMachines, ProgramsForKnownOnesAreUnderstood) {
    for (const auto& each : KnownMachines()) {
        SCOPED_TRACE(each.name);
        FlatSetup setup;
        setup.machine = each;
        SlowDownToMachine(setup);
        std::vector<Motion> motions(2);
        motions[0].from = {0, 0, 5};
        motions[0].to = {0, 0, -1};
        motions[0].feed = setup.process.plunge;
        motions[1].from = motions[0].to;
        motions[1].to = {50, 0, -1};
        motions[1].feed = setup.process.feed;
        if (each.kind == MachineKind::Laser) {
            motions[0].to.z = motions[0].from.z = 0;
            motions.erase(motions.begin());
            motions[0].from.z = motions[0].to.z = 0;
            motions[0].on = true;
        }
        const auto file = WriteFlatProgram(motions, setup.process, each, {});
        const auto program = Read(file.text, each);
        EXPECT_TRUE(program.issues.empty()) << program.issues.front().message << "\n" << file.text;
        EXPECT_FALSE(program.motions.empty());
    }
}

TEST(MachiningMachines, SpeedsComeDownToWhatTheMachineCanDo) {
    auto setup = StarterSetup("body");
    ASSERT_EQ(setup.operations.size(), 3U);
    EXPECT_EQ(SlowDownToMachine(setup), 0) << "nothing is known about the machine";
    setup.machine = Known("Genmitsu 3018-PROVer");
    setup.operations[1].spindle = 9000.0;
    EXPECT_EQ(SlowDownToMachine(setup), 2);
    EXPECT_DOUBLE_EQ(setup.operations[0].spindle, 10000.0);
    EXPECT_NEAR(setup.operations[0].feed, 1000.0 * 10.0 / 18.0, 1e-9) << "each edge cuts as much as before";
    EXPECT_NEAR(setup.operations[0].plunge, 300.0 * 10.0 / 18.0, 1e-9);
    EXPECT_DOUBLE_EQ(setup.operations[1].feed, 1000.0);
    EXPECT_EQ(SlowDownToMachine(setup), 0) << "once is enough";
    setup.machine = Known("Genmitsu 3018-PRO");
    setup.operations[2].feed = 5000.0;
    EXPECT_EQ(SlowDownToMachine(setup), 1);
    EXPECT_DOUBLE_EQ(setup.operations[2].feed, 1000.0);

    FlatSetup laser;
    laser.machine = Known("Sculpfun S9");
    laser.process.feed = 9000.0;
    EXPECT_EQ(SlowDownToMachine(laser), 1);
    EXPECT_DOUBLE_EQ(laser.process.feed, 6000.0);
}

} // namespace
