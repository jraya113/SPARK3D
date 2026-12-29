// What a run gives besides its results: its log, its input file, and readings at a place.
#include "spark3d/simulation/probe_reading.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "study_fixture.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

namespace {

using namespace spark3d::tests;

/// A bar of 100 x 10 x 10 mm that is held at one end and pulled at the other. It must not be skipped:
/// CalculiX comes with SPARK3D.
class StudyRunTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(SolverIsInstalled()) << "CalculiX is not installed. scripts/setup_tools installs it"; }

    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study Pulled(double force = 1000.0) const {
        Study s = NewStudy(StudyKind::Stress, 5.0);
        AddSupport(s, SupportKind::Fixed, FlatAt(bar, &Vec3::x, 0.0));
        Along(AddLoad(s, LoadKind::Force, force, FlatAt(bar, &Vec3::x, 100.0)), {1, 0, 0});
        return s;
    }
};

TEST_F(StudyRunTest, SuppressedItemsAreLeftOut) {
    Study s = Pulled();
    Along(AddLoad(s, LoadKind::Force, 5000.0, FlatAt(bar, &Vec3::x, 100.0)), {0, 0, -1}).suppressed = true;
    AddSupport(s, SupportKind::Fixed, FlatAt(bar, &Vec3::x, 100.0)).suppressed = true;
    const auto r = RunStudy(Request(bar, s));
    ASSERT_TRUE(r) << r.error;
    EXPECT_NEAR(r.value.appliedForce.x, 1000.0, 1.0e-6);
    EXPECT_NEAR(r.value.appliedForce.z, 0.0, 1.0e-6);
    EXPECT_EQ(r.value.reactions.size(), 1U);
    // F L / (E A)
    EXPECT_NEAR(RangeOf(ValuesOf(r.value, 0, Quantity::DisplacementX)).high.value, 1000.0 * 100.0 / (200000.0 * 100.0), 1.0e-4);
}

TEST_F(StudyRunTest, TheLogHasTheLinesOfBothPrograms) {
    std::vector<std::string> lines;
    auto request = Request(bar, Pulled());
    request.onLog = [&lines](const std::string& line) { lines.push_back(line); };
    ASSERT_TRUE(RunStudy(request));
    const auto has = [&lines](const char* text) {
        return std::any_of(lines.begin(), lines.end(), [text](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    EXPECT_TRUE(has("Meshing 3D")) << "of Gmsh";
    EXPECT_TRUE(has("Job finished")) << "of CalculiX";
}

TEST_F(StudyRunTest, CalculixStopsWhenItIsCancelled) {
    std::atomic<bool> cancel{false};
    bool started = false;
    auto request = Request(bar, Pulled());
    request.study.elementSize = 1.2; // Long enough that it is still at work
    request.cancel = &cancel;
    request.onLog = [&](const std::string& line) {
        if (line.find("CalculiX") != std::string::npos) {
            started = true;
            cancel = true;
        }
    };
    const auto r = RunStudy(request);
    EXPECT_TRUE(started);
    EXPECT_FALSE(r);
    EXPECT_TRUE(r.error.empty()) << r.error;
}

TEST_F(StudyRunTest, TheInputFileUsesTonnesMillimetersAndSeconds) {
    Study s = Pulled();
    Along(AddLoad(s, LoadKind::Gravity, 9.81), {0, 0, -1});
    const auto input = WriteSolverInput(Request(bar, s));
    ASSERT_TRUE(input) << input.error;
    EXPECT_NE(input.value.find("*NODE"), std::string::npos);
    const auto after = [&input](const std::string& word) {
        const auto at = input.value.find(word);
        return at == std::string::npos ? -1.0 : std::stod(input.value.substr(input.value.find('\n', at) + 1, 40));
    };
    EXPECT_NEAR(after("*ELASTIC"), 200000.0, 1.0e-6) << "MPa";
    EXPECT_NEAR(after("*DENSITY"), 8.0e-9, 1.0e-15) << "8000 kg/m3 in t/mm3";

    s.kind = StudyKind::Impact;
    EXPECT_FALSE(WriteSolverInput(Request(bar, s))) << "it has no input for CalculiX";
}

TEST_F(StudyRunTest, AProbeReadsBetweenTheNodes) {
    const auto r = RunStudy(Request(bar, Pulled()));
    ASSERT_TRUE(r) << r.error;
    // Far from the support, the bar stretches evenly.
    const auto at = [&](double x) { return ReadProbe(r.value, 0, Quantity::DisplacementX, {1, "Probe", "body", {x, 4.3, 10.0}}); };
    ASSERT_TRUE(at(50.0) && at(83.0));
    EXPECT_NEAR(*at(83.0) - *at(50.0), 10.0 * 33.0 / 200000.0, 1.0e-6);
    EXPECT_NEAR(ReadProbe(r.value, 0, Quantity::VonMises, {1, "Probe", "body", {61.7, 4.3, 10.0}}).value_or(0.0), 10.0, 0.05);

    const auto place = ClosestOnSurface(r.value, "body", {50.0, 5.0, 14.0});
    ASSERT_TRUE(place);
    EXPECT_NEAR(place->at.z, 10.0, 1.0e-9);
    EXPECT_NEAR(place->distance, 4.0, 1.0e-9);
    EXPECT_FALSE(ClosestOnSurface(r.value, "another body", {}));
    EXPECT_FALSE(ReadProbe(r.value, 0, Quantity::Temperature, {1, "Probe", "body", {}})) << "the study has no temperatures";
    EXPECT_FALSE(ReadProbe(r.value, 5, Quantity::VonMises, {1, "Probe", "body", {}}));
}

} // namespace
