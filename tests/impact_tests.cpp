// Impacts are compared with what waves in a bar, a spring with a weight, and the balance of energy say.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/compare.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::simulation;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;

Material Steel(double poisson = 0.0) {
    Material m;
    m.name = "Test steel";
    m.youngMPa = 210000.0;
    m.poisson = poisson;
    m.densityKgM3 = 7850.0;
    return m;
}

/// A study in which the first body has this speed. No floor yet.
RunRequest Moving(std::vector<Shape> bodies, const Vec3& way, double speed) {
    RunRequest r;
    r.study.kind = StudyKind::Impact;
    r.study.bodyId = "a";
    r.study.material = Steel();
    r.study.contact = ContactKind::Touching;
    r.shape = bodies.front();
    for (std::size_t i = 1; i < bodies.size(); ++i) {
        r.study.others.push_back({std::string(1, static_cast<char>('a' + i)), Steel()});
        r.others.push_back(bodies[i]);
    }
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const std::string id(1, static_cast<char>('a' + i));
        for (const auto& face : KernelAdapter::EnumerateFaces(bodies[i])) {
            r.faceIndices[FaceKey(r.study, id, std::to_string(face.index))] = face.index;
        }
    }
    Load load;
    load.id = 1;
    load.name = "Impact 1";
    load.kind = LoadKind::Speed;
    load.magnitude = speed;
    load.along = LoadDirection::Vector;
    load.direction = way;
    load.bodyId = "a";
    r.study.loads.push_back(load);
    return r;
}

Shape Box(const Vec3& at, double x, double y, double z) { return KernelAdapter::MakeBox(x, y, z, at).value; }

void Print(const StudyResult& r) {
    if (std::getenv("SPARK3D_SHOW")) {
        const auto& i = *r.impact;
        std::cout << r.mesh.elements.size() << " elements, " << r.seconds << " s; force " << i.force << " N at " << i.atMs << " ms, lasts " << i.lastsMs
                  << " of " << i.calculatedMs << " ms, " << i.highestG << " g; energy " << i.energyBefore << " -> " << i.energyAfter << " J, bent "
                  << i.bent << "; stress " << RangeOf(ValuesOf(r, 0, Quantity::VonMises)).high.value << '\n';
        for (std::size_t k = 0; k < i.curve.size(); k += std::max<std::size_t>(i.curve.size() / 24, 1)) {
            std::cout << "  " << i.curve[k][0] << " ms " << i.curve[k][1] << " N\n";
        }
    }
}

/// The speed of a part at the end, in mm/s, from the last two moments.
Vec3 SpeedAtEnd(const StudyResult& r, std::size_t part) {
    const auto& a = r.steps[r.steps.size() - 3];
    const auto& b = r.steps.back();
    Vec3 sum{};
    const auto& nodes = r.parts[part].nodes;
    for (std::size_t n = nodes.begin; n < nodes.end; ++n) {
        sum.x += b.displacement[n].x - a.displacement[n].x;
        sum.y += b.displacement[n].y - a.displacement[n].y;
        sum.z += b.displacement[n].z - a.displacement[n].z;
    }
    const double scale = 1.0e3 / ((b.value - a.value) * static_cast<double>(nodes.end - nodes.begin));
    return {sum.x * scale, sum.y * scale, sum.z * scale};
}

// The wave that stops the bar goes up and down once, at the speed of sound in a thin bar.
const double kSound = std::sqrt(210000.0 / 7850.0e-12);                    // mm/s
double WaveStress(double speed) { return 7850.0e-12 * kSound * speed * 1000.0; } // MPa

TEST(ImpactTest, ABarJumpsOffTheFloorAsWavesSay) {
    auto r = Moving({Box({}, 10, 10, 100)}, {0, 0, -1}, 1.0);
    r.study.loads[0].hitsFloor = true;
    const auto out = RunStudy(r);
    ASSERT_TRUE(out) << out.error;
    Print(out.value);
    const auto& i = *out.value.impact;
    EXPECT_NEAR(i.force, 100.0 * WaveStress(1.0), 0.12 * 100.0 * WaveStress(1.0));
    EXPECT_NEAR(i.lastsMs, 2.0e5 / kSound, 0.1 * 2.0e5 / kSound);
    EXPECT_NEAR(i.energyBefore, 0.5 * 0.0785, 0.011 * 0.5 * 0.0785);
    EXPECT_NEAR(i.energyAfter, i.energyBefore, 0.05 * i.energyBefore);
    EXPECT_TRUE(i.finished);
}

TEST(ImpactTest, TwoEqualBarsSwapTheirSpeeds) {
    // They are 7 mm apart, which takes much longer to fly than the impact lasts.
    const auto out = RunStudy(Moving({Box({}, 100, 10, 10), Box({107, 0, 0}, 100, 10, 10)}, {1, 0, 0}, 1.0));
    ASSERT_TRUE(out) << out.error;
    Print(out.value);
    EXPECT_NEAR(out.value.impact->force, 50.0 * WaveStress(1.0), 0.12 * 50.0 * WaveStress(1.0));
    EXPECT_NEAR(SpeedAtEnd(out.value, 0).x, 0.0, 60.0);
    EXPECT_NEAR(SpeedAtEnd(out.value, 1).x, 1000.0, 60.0);
}

TEST(ImpactTest, AWeightOnABeamSwingsLikeOnASpring) {
    // The beam is held at both ends, and a heavy block hits its middle. It goes down by speed * sqrt(mass / stiffness).
    auto r = Moving({Box({90, 0, 6}, 20, 20, 60), Box({}, 200, 20, 6)}, {0, 0, -1}, 0.5);
    r.study.material.densityKgM3 = 7850.0 * 4;
    Support support;
    support.id = 2;
    support.name = "Ends";
    r.study.elementSize = 7.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(r.others[0])) {
        if (std::abs(face.centroid.x - 100.0) > 99.0) {
            support.faceIds.push_back(FaceKey(r.study, "b", std::to_string(face.index)));
        }
    }
    r.study.supports.push_back(support);
    const auto out = RunStudy(r);
    ASSERT_TRUE(out) << out.error;
    Print(out.value);
    const double inertia = 20.0 * 6.0 * 6.0 * 6.0 / 12.0;
    const double stiffness = 192.0 * 210000.0 * inertia / std::pow(190.0, 3); // The block keeps some of the middle straight.
    const double mass = 24000.0 * 7850.0e-12 * 4;
    double lowest = 0.0; // Of the beam
    for (const auto& step : out.value.steps) {
        for (std::size_t n = out.value.parts[1].nodes.begin; n < out.value.parts[1].nodes.end; ++n) {
            lowest = std::min(lowest, step.displacement[n].z);
        }
    }
    EXPECT_NEAR(-lowest, 500.0 * std::sqrt(mass / stiffness), 0.12 * 500.0 * std::sqrt(mass / stiffness));
    EXPECT_NEAR(out.value.impact->lastsMs, 1.0e3 * 3.1416 * std::sqrt(mass / stiffness), 0.25 * 1.0e3 * 3.1416 * std::sqrt(mass / stiffness));
}

TEST(ImpactTest, YieldingTakesUpTheEnergy) {
    auto r = Moving({KernelAdapter::MakeCylinder(5.0, 40.0, {}).value}, {0, 0, -1}, 60.0);
    r.study.loads[0].hitsFloor = true;
    r.study.loads[0].friction = 0.2;
    r.study.material = {"Test aluminum", 70000.0, 0.33, 2700.0, 100.0, 0.0, 0.0, 150.0, 0.2};
    const auto out = RunStudy(r);
    ASSERT_TRUE(out) << out.error;
    Print(out.value);
    const auto& i = *out.value.impact;
    EXPECT_GT(i.bent, 0.7 * i.energyBefore);
    EXPECT_LT(i.bent + i.energyAfter, 1.02 * i.energyBefore);
    EXPECT_GT(RangeOf(ValuesOf(out.value, 0, Quantity::Stretch)).high.value, 2.0);
}

TEST(ImpactTest, GluedPartsMoveAsOne) {
    auto r = Moving({Box({}, 10, 10, 50), Box({0, 0, 50}, 10, 10, 50)}, {0, 0, -1}, 1.0);
    r.study.contact = ContactKind::Glued;
    r.study.loads[0].hitsFloor = true;
    const auto out = RunStudy(r);
    ASSERT_TRUE(out) << out.error;
    Print(out.value);
    EXPECT_NEAR(out.value.impact->force, 100.0 * WaveStress(1.0), 0.12 * 100.0 * WaveStress(1.0));
    EXPECT_NEAR(out.value.impact->lastsMs, 2.0e5 / kSound, 0.1 * 2.0e5 / kSound);
}

TEST(ImpactTest, StopsEarlyAndKeepsWhatItFound) {
    auto r = Moving({Box({0, 0, 0}, 10, 10, 100)}, {0, 0, -1}, 1.0);
    r.study.loads[0].hitsFloor = true;
    r.study.loads[0].bodyId.clear();
    r.study.impactMs = 1000.0;
    std::atomic<bool> enough = false;
    r.enough = &enough;
    r.onTime = [&enough](int microseconds) { enough = microseconds > 20; };
    const auto out = RunStudy(r);
    ASSERT_TRUE(out) << out.error;
    EXPECT_FALSE(out.value.impact->finished);
    EXPECT_LT(out.value.impact->calculatedMs, 0.1);
    EXPECT_GT(out.value.impact->force, 1000.0);
    ASSERT_FALSE(out.value.warnings.empty());
    const auto highest = RangeOf(ValuesOf(out.value, 0, Quantity::VonMises)).high.value;
    for (std::size_t s = 1; s < out.value.steps.size(); ++s) {
        EXPECT_LE(RangeOf(ValuesOf(out.value, s, Quantity::VonMises)).high.value, highest);
    }
}

TEST(ImpactTest, TwoFallsCanBeCompared) {
    std::vector<StudyResult> falls;
    for (const double speed : {1.0, 2.0}) {
        auto r = Moving({Box({0, 0, 0}, 10, 10, 50)}, {0, 0, -1}, speed);
        r.study.loads[0].hitsFloor = true;
        r.study.loads[0].bodyId.clear();
        auto out = RunStudy(r);
        ASSERT_TRUE(out) << out.error;
        falls.push_back(std::move(out.value));
    }
    const auto rows = Compare({&falls[0], &falls[1]});
    const auto row = [&rows](const std::string& title) { return std::ranges::find(rows, title, &ComparedValue::title); };
    ASSERT_NE(row("Mass"), rows.end());
    EXPECT_NEAR(ChangeInPercent(*row("Mass")).value_or(-1.0), 0.0, 1.0e-6);
    ASSERT_NE(row("Highest force of the impact"), rows.end());
    EXPECT_NEAR(ChangeInPercent(*row("Highest force of the impact")).value_or(0.0), 100.0, 3.0); // Twice the speed, twice the force
    EXPECT_EQ(row("Natural frequency 1"), rows.end());

    auto other = falls[1];
    other.impact.reset();
    const auto mixed = Compare({&falls[0], &other});
    const auto force = std::ranges::find(mixed, "Highest force of the impact", &ComparedValue::title);
    ASSERT_NE(force, mixed.end());
    EXPECT_FALSE(force->values[1]);
    EXPECT_FALSE(ChangeInPercent(*force));
}

TEST(ImpactTest, SaysWhatIsMissing) {
    EXPECT_NE(RunStudy(Moving({Box({}, 10, 10, 10)}, {0, 0, -1}, 1.0)).error.find("Nothing is in the way"), std::string::npos);
    const auto away = RunStudy(Moving({Box({}, 10, 10, 10), Box({0, 0, 30}, 10, 10, 10)}, {0, 0, -1}, 1.0));
    EXPECT_NE(away.error.find("does not hit anything"), std::string::npos) << away.error;
    auto still = Moving({Box({}, 10, 10, 10)}, {0, 0, -1}, 0.0);
    EXPECT_NE(RunStudy(still).error.find("how fast"), std::string::npos);
}

TEST(ImpactTest, ABodyThatIsListedTwiceIsRefused) {
    auto r = Moving({Box({}, 10, 10, 10)}, {0, 0, -1}, 1.0);
    r.study.loads[0].hitsFloor = true;
    r.study.others.push_back({"a", Steel()});
    r.study.leftOutHoles = 1.0;
    EXPECT_NE(RunStudy(r).error.find("no longer exists"), std::string::npos);
}

TEST(ImpactTest, ASpeedBeyondReasonEndsWithAMessage) {
    // The parts are torn into pieces that reach far through the space.
    auto r = Moving({Box({}, 20, 10, 10), Box({21, 0, 0}, 20, 10, 10)}, {1, 0, 0}, 1.0e4);
    Support support;
    support.id = 2;
    support.name = "Wall";
    for (const auto& face : KernelAdapter::EnumerateFaces(r.others[0])) {
        if (face.centroid.x > 40.9) {
            support.faceIds.push_back(FaceKey(r.study, "b", std::to_string(face.index)));
        }
    }
    r.study.supports.push_back(support);
    const auto out = RunStudy(r);
    ASSERT_FALSE(out);
    // Both happen within a step or two, and the rounding of the compiler decides which comes first.
    EXPECT_TRUE(out.error.find("did not stay stable") != std::string::npos || out.error.find("crushed so much") != std::string::npos) << out.error;
}

TEST(ImpactTest, AWideGapForContactsStaysQuick) {
    auto r = Moving({Box({}, 10, 10, 10), Box({11, 0, 0}, 10, 10, 10)}, {0, 0, -1}, 1.0);
    r.study.loads[0].hitsFloor = true;
    r.study.contact = ContactKind::Glued;
    r.study.contactGap = 1.0e5;
    const auto out = RunStudy(r);
    EXPECT_TRUE(out) << out.error;
}

} // namespace
