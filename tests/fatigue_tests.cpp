// Fatigue, refining, bolts and the answers in words, compared with textbooks and calculations by hand.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/simulation/fatigue.hpp"
#include "spark3d/simulation/refine.hpp"
#include "spark3d/simulation/report.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study_answers.hpp"
#include "spark3d/simulation/study_steps.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::simulation;
using spark3d::kernel::Axis3;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::FaceInfo;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;

/// A steel whose estimated curve goes from 450 MPa at a thousand cycles to 250 MPa at a million.
Material Steel() {
    Material m;
    m.name = "Test steel";
    m.youngMPa = 200000.0;
    m.poisson = 0.3;
    m.densityKgM3 = 7850.0;
    m.yieldMPa = 400.0;
    m.breakMPa = 500.0;
    return m;
}

Support Fixed(std::vector<std::string> faces) {
    Support support;
    support.id = 2;
    support.name = "Fixed 1";
    support.faceIds = std::move(faces);
    return support;
}

Load Loaded(int id, std::string name, LoadKind kind, std::vector<std::string> faces, double magnitude, LoadDirection along = LoadDirection::Face, Vec3 direction = {0.0, 0.0, -1.0}) {
    Load load;
    load.id = id;
    load.name = std::move(name);
    load.kind = kind;
    load.faceIds = std::move(faces);
    load.magnitude = magnitude;
    load.along = along;
    load.direction = direction;
    return load;
}

FatigueSettings Polished(LoadCycle cycle, MeanCorrection mean = MeanCorrection::Goodman) {
    FatigueSettings f;
    f.cycle = cycle;
    f.mean = mean;
    f.finish = SurfaceFinish::Polished;
    f.survive = 0.5;
    return f;
}

/// On the straight line of that curve in a plot with logarithmic scales
double ByHand(double amplitude) { return 1.0e3 * std::pow(amplitude / 450.0, std::log(1.0e3) / std::log(250.0 / 450.0)); }

double LifeOf(double stress, const FatigueSettings& settings) {
    const auto curve = CurveOf(Steel(), settings);
    EXPECT_TRUE(curve) << curve.error;
    return LifeAt(stress, SwingsOf(settings), curve.value, Steel(), settings.mean);
}

TEST(RainflowTest, CountsTheExampleOfTheStandard) {
    // ASTM E1049, figure 6
    const std::vector<LoadSwing> expected{{3.0, -0.5, 0.5}, {4.0, -1.0, 0.5}, {4.0, 1.0, 1.0}, {6.0, 1.0, 0.5}, {8.0, 0.0, 0.5}, {8.0, 1.0, 0.5}, {9.0, 0.5, 0.5}};
    EXPECT_EQ(CountRainflow({-2, 1, -3, 5, -1, 3, -4, 4, -2}), expected);
    EXPECT_EQ(CountRainflow({-2, -1, 0, 1, 1, -3, 5, -1, 3, 3, -4, 4, -2}), expected) << "values on the way don't count";
    EXPECT_TRUE(CountRainflow({1, 1, 1}).empty());
}

TEST(RainflowTest, AHistoryThatRepeatsHasOnlyWholeSwings) {
    auto settings = Polished(LoadCycle::History);
    settings.history = {0, 1, 0};
    EXPECT_EQ(SwingsOf(settings), SwingsOf(Polished(LoadCycle::OnAndOff)));
    settings.history = {0, 1, 0.4, 0.8, 0};
    double count = 0.0;
    for (const auto& swing : SwingsOf(settings)) {
        count += swing.count;
    }
    EXPECT_DOUBLE_EQ(count, 2.0);
}

TEST(RainflowTest, ReadsAColumnOfNumbers) {
    const auto read = ReadHistory("0\r\n1.5e0; -0.25,\t+3");
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value, (std::vector<double>{0.0, 1.5, -0.25, 3.0}));
    EXPECT_NE(ReadHistory("0 one 2").error.find("\"one\""), std::string::npos);
    EXPECT_FALSE(ReadHistory("1 1 1"));
    EXPECT_FALSE(ReadHistory(""));
    EXPECT_FALSE(ReadHistory("0 nan"));
    EXPECT_FALSE(ReadHistory("0 1x"));
}

TEST(FatigueTest, TheSteadyPartShortensTheLife) {
    const auto m = Steel();
    EXPECT_NEAR(WithoutMean(200.0, 200.0, m, MeanCorrection::Goodman), 200.0 / (1.0 - 0.4), 1.0e-9);
    EXPECT_NEAR(WithoutMean(200.0, 200.0, m, MeanCorrection::Gerber), 200.0 / (1.0 - 0.16), 1.0e-9);
    EXPECT_NEAR(WithoutMean(200.0, 200.0, m, MeanCorrection::Soderberg), 200.0 / (1.0 - 0.5), 1.0e-9);
    EXPECT_EQ(WithoutMean(200.0, 200.0, m, MeanCorrection::None), 200.0);
    EXPECT_EQ(WithoutMean(200.0, -100.0, m, MeanCorrection::Goodman), 200.0) << "a push is no help";
    EXPECT_TRUE(std::isinf(WithoutMean(10.0, 500.0, m, MeanCorrection::Goodman)));
}

TEST(FatigueTest, LivesFollowTheCurve) {
    EXPECT_NEAR(LifeOf(300.0, Polished(LoadCycle::BackAndForth)), ByHand(300.0), 1.0);
    EXPECT_TRUE(std::isinf(LifeOf(249.0, Polished(LoadCycle::BackAndForth)))) << "below the endurance limit of steel";
    EXPECT_NEAR(LifeOf(400.0, Polished(LoadCycle::OnAndOff)), ByHand(200.0 / 0.6), 1.0);
    EXPECT_NEAR(LifeOf(400.0, Polished(LoadCycle::OnAndOff, MeanCorrection::Gerber)), ByHand(200.0 / 0.84) < 1.0e6 ? ByHand(200.0 / 0.84) : INFINITY, 1.0);
    EXPECT_EQ(LifeOf(500.0, Polished(LoadCycle::OnAndOff)), 1.0) << "breaks at once";
}

TEST(FatigueTest, DamageAddsUpAsMinerSays) {
    const auto settings = Polished(LoadCycle::BackAndForth, MeanCorrection::None);
    const auto curve = CurveOf(Steel(), settings).value;
    const std::vector<LoadSwing> swings{{2.0, 0.0, 1.0}, {1.6, 0.0, 3.0}};
    EXPECT_NEAR(LifeAt(400.0, swings, curve, Steel(), MeanCorrection::None), 1.0 / (1.0 / ByHand(400.0) + 3.0 / ByHand(320.0)), 0.5);
}

TEST(FatigueTest, RoughSurfacesAndSafetyShortenTheLife) {
    auto settings = Polished(LoadCycle::BackAndForth);
    const double best = LifeOf(300.0, settings);
    settings.finish = SurfaceFinish::Machined;
    const double machined = LifeOf(300.0, settings);
    settings.survive = 0.99;
    const double sure = LifeOf(300.0, settings);
    EXPECT_LT(machined, 0.6 * best);
    EXPECT_LT(sure, 0.6 * machined);
    const double machinedLimit = CurveOf(Steel(), settings).value.limit;
    EXPECT_NEAR(machinedLimit, 250.0 * 4.51 * std::pow(500.0, -0.265) * 0.814, 0.1);
}

TEST(FatigueTest, AWeldedSeamHasItsOwnCurve) {
    auto settings = Polished(LoadCycle::OnAndOff);
    settings.finish = SurfaceFinish::Welded;
    auto unknown = Steel();
    unknown.breakMPa = 0.0;
    const auto curve = CurveOf(unknown, settings);
    ASSERT_TRUE(curve) << "it does not depend on the strength";
    // The class says which range the seam takes two million times.
    EXPECT_NEAR(LifeAt(90.0, SwingsOf(settings), curve.value, unknown, settings.mean), 2.0e6, 2.0e3);
    settings.finish = SurfaceFinish::Machined;
    EXPECT_NE(CurveOf(unknown, settings).error.find("Test steel"), std::string::npos);
}

TEST(FatigueTest, TestsOfTheMaterialWinOverTheEstimate) {
    const auto* aluminum = spark3d::materials::Find("Aluminum 6061-T6");
    const auto& all = spark3d::materials::Library();
    const auto tested = std::ranges::count_if(all, [](const auto& m) { return !m.fatigue.empty(); });
    EXPECT_EQ(tested, 3);
    for (const auto& m : all) {
        for (std::size_t i = 1; i < m.fatigue.size(); ++i) {
            EXPECT_GT(m.fatigue[i][0], m.fatigue[i - 1][0]) << m.name;
            EXPECT_LT(m.fatigue[i][1], m.fatigue[i - 1][1]) << m.name;
        }
    }
    if (aluminum) {
        const auto curve = CurveOf(FromLibrary(*aluminum), Polished(LoadCycle::BackAndForth));
        ASSERT_TRUE(curve) << curve.error;
        EXPECT_FALSE(curve.value.estimated);
        // MMPDS: log N = 20.68 - 9.84 log Seq, with Seq = Smax (1 - R)^0.63 in ksi. Back and forth, R is -1.
        const double ksi = std::pow(10.0, (20.68 - 6.0) / 9.84) / std::pow(2.0, 0.63);
        EXPECT_NEAR(curve.value.CyclesAt(ksi * 6.894757), 1.0e6, 1.0e5);
    }
}

TEST(FatigueTest, TheStudyIsSavedAndReadAgain) {
    StudyBook book;
    auto& s = book.studies.emplace_back();
    s.id = book.active = 1;
    s.kind = StudyKind::Fatigue;
    s.material = Steel();
    s.material.fatigue = {{1.0e4, 300.0}, {1.0e6, 200.0}};
    s.fatigue = {LoadCycle::History, 0.0, {0.0, 1.0, 0.5}, MeanCorrection::Gerber, SurfaceFinish::Ground, 5.0e5, 0.95};
    auto& bolted = book.studies.emplace_back();
    bolted.id = 2;
    bolted.loads.push_back(Loaded(3, "Bolt Preload 1", LoadKind::Preload, {"f"}, 17000.0));
    book.nextId = 4;
    const auto read = Parse(Serialize(book));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value, book);
}

TEST(RefineTest, TellsAPeakFromACorner) {
    EXPECT_EQ(JudgeRounds({100.0}, 0.05), RefineEnd::NotYet);
    EXPECT_EQ(JudgeRounds({100.0, 103.0}, 0.05), RefineEnd::Settled);
    EXPECT_EQ(JudgeRounds({100.0, 130.0, 140.0}, 0.05), RefineEnd::NotYet) << "each rise is smaller";
    EXPECT_EQ(JudgeRounds({100.0, 135.0, 182.0}, 0.05), RefineEnd::SharpCorner);
}

std::vector<const StudyStep*> Open(const std::vector<StudyStep>& steps) {
    std::vector<const StudyStep*> out;
    for (const auto& step : steps) {
        if (!step.done && !step.optional) {
            out.push_back(&step);
        }
    }
    return out;
}

TEST(StudyStepsTest, LeadThroughAStudy) {
    ASSERT_EQ(StepsOf(nullptr, ResultState::None).size(), 1U);
    Study s;
    s.bodyId = "body";
    auto steps = StepsOf(&s, ResultState::None);
    ASSERT_FALSE(Open(steps).empty());
    EXPECT_EQ(Open(steps).front()->kind, StudyStepKind::Bodies) << "the material is not known";
    s.material = Steel();
    steps = StepsOf(&s, ResultState::None);
    EXPECT_EQ(Open(steps).front()->kind, StudyStepKind::Supports);
    s.supports.push_back(Fixed({"a"}));
    steps = StepsOf(&s, ResultState::None);
    EXPECT_EQ(Open(steps).front()->kind, StudyStepKind::Loads);
    s.loads.push_back(Loaded(2, "Force 1", LoadKind::Force, {"b"}, 100.0));
    steps = StepsOf(&s, ResultState::None);
    EXPECT_EQ(Open(steps).front()->kind, StudyStepKind::Solve);
    steps = StepsOf(&s, ResultState::Current);
    EXPECT_TRUE(Open(steps).empty());
}

TEST(StudyStepsTest, TheBodyWithoutAMaterialComesFirst) {
    Study s;
    s.bodyId = "a";
    EXPECT_EQ(BodyToGiveMaterial(s), 0);
    s.material = Steel();
    s.others.resize(2);
    s.others[0].bodyId = "b";
    s.others[0].material = Steel();
    s.others[1].bodyId = "c";
    EXPECT_EQ(BodyToGiveMaterial(s), 2);
    s.others[1].material = Steel();
    EXPECT_EQ(BodyToGiveMaterial(s), 0);
}

/// The IDs of the faces that fit. In these tests an ID is the index as text.
std::vector<std::string> Faces(const Shape& shape, const std::function<bool(const FaceInfo&)>& fits, const std::string& before = {}) {
    std::vector<std::string> out;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (fits(face)) {
            out.push_back(before + std::to_string(face.index));
        }
    }
    return out;
}

std::vector<std::string> FlatAt(const Shape& shape, double Vec3::*axis, double place, const std::string& before = {}) {
    return Faces(shape, [&](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Plane && std::abs(f.centroid.*axis - place) < 1.0e-6 && std::abs(f.normal.*axis) > 0.99; }, before);
}

Shape Joined(const Shape& a, const Shape& b, BooleanOp op) {
    const auto made = KernelAdapter::Boolean(a, b, op);
    EXPECT_TRUE(made) << made.error;
    return made.value;
}

Shape Rod(double radius, double height, Vec3 at) {
    Axis3 axis;
    axis.origin = at;
    return KernelAdapter::MakeCylinder(radius, height, axis).value;
}

RunRequest Request(const Shape& shape, const Study& study) {
    RunRequest r;
    r.study = study;
    r.shape = shape;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        r.faceIndices[std::to_string(face.index)] = face.index;
    }
    return r;
}

double Highest(const StudyResult& r, Quantity q) { return RangeOf(ValuesOf(r, 0, q)).high.value; }

class SolveFatigueTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!SolverIsInstalled()) {
            GTEST_SKIP() << "CalculiX is not installed";
        }
    }

    /// A plate of 120 x 60 x 5 mm with a hole of 6 mm, pulled with `stress` in MPa
    static Study PulledPlate(const Shape& plate, double stress) {
        Study s;
        s.id = 1;
        s.bodyId = "body";
        s.material = Steel();
        s.elementSize = 6.0;
        Support held;
        held.id = 2;
        held.kind = SupportKind::Frictionless;
        for (const auto& [axis, place] : {std::pair{&Vec3::x, 0.0}, std::pair{&Vec3::y, 0.0}, std::pair{&Vec3::z, 0.0}}) {
            const auto faces = FlatAt(plate, axis, place);
            held.faceIds.insert(held.faceIds.end(), faces.begin(), faces.end());
        }
        s.supports.push_back(held);
        s.loads.push_back(Loaded(3, "Pull", LoadKind::Pressure, FlatAt(plate, &Vec3::x, 120.0), -stress));
        return s;
    }
    static Shape Plate() { return Joined(KernelAdapter::MakeBox(120.0, 60.0, 5.0).value, Rod(3.0, 5.0, {60.0, 30.0, 0.0}), BooleanOp::Cut); }
};

TEST_F(SolveFatigueTest, RefiningFindsTheStressAtAHole) {
    const Shape plate = Plate();
    const auto refined = RefineStudy(Request(plate, PulledPlate(plate, 100.0)));
    ASSERT_TRUE(refined) << refined.error;
    EXPECT_EQ(refined.value.end, RefineEnd::Settled) << InWords(refined.value);
    // Three times the stress of the whole plate, as a hole that is small against the plate has
    EXPECT_NEAR(refined.value.rounds.back().stress, 303.0, 15.0);
    EXPECT_LT(refined.value.rounds.back().size, refined.value.rounds.front().size) << "at the hole";
    EXPECT_NE(InWords(refined.value).find("real peak"), std::string::npos);
}

TEST_F(SolveFatigueTest, RefiningNamesASharpCorner) {
    const Shape angle = Joined(KernelAdapter::MakeBox(60.0, 10.0, 10.0).value, KernelAdapter::MakeBox(10.0, 10.0, 60.0).value, BooleanOp::Fuse);
    Study s;
    s.id = 1;
    s.bodyId = "body";
    s.material = Steel();
    s.elementSize = 5.0;
    s.supports.push_back(Fixed(FlatAt(angle, &Vec3::z, 60.0)));
    s.loads.push_back(Loaded(3, "Push", LoadKind::Force, FlatAt(angle, &Vec3::x, 60.0), 100.0, LoadDirection::Vector, {0.0, 0.0, -1.0}));
    const auto refined = RefineStudy(Request(angle, s));
    ASSERT_TRUE(refined) << refined.error;
    EXPECT_EQ(refined.value.end, RefineEnd::SharpCorner) << InWords(refined.value);
    EXPECT_FALSE(refined.value.result.warnings.empty());
}

TEST_F(SolveFatigueTest, ANotchedPartLastsAsLongAsItsPeakAllows) {
    const Shape plate = Plate();
    Study s = PulledPlate(plate, 120.0);
    s.kind = StudyKind::Fatigue;
    s.fatigue = Polished(LoadCycle::OnAndOff);
    s.fatigue.wantedCycles = 1.0e5;
    s.elementSize = 3.0;
    const auto solved = RunStudy(Request(plate, s));
    ASSERT_TRUE(solved) << solved.error;
    ASSERT_TRUE(solved.value.fatigue);
    const auto& fatigue = *solved.value.fatigue;
    const double peak = fatigue.stress;
    EXPECT_NEAR(peak, Highest(solved.value, Quantity::VonMises), 0.01);
    EXPECT_NEAR(fatigue.shortest, ByHand(0.5 * peak / (1.0 - 0.5 * peak / 500.0)), 0.01 * fatigue.shortest);
    const Vec3 at = solved.value.mesh.nodes[static_cast<std::size_t>(fatigue.node)];
    EXPECT_NEAR(std::hypot(at.x - 60.0, at.y - 30.0), 3.0, 0.1) << "at the hole";
    const auto answer = InWords(solved.value);
    ASSERT_FALSE(answer.sentences.empty());
    EXPECT_EQ(answer.verdict == Verdict::Good, fatigue.shortest >= 1.0e5);
}

TEST_F(SolveFatigueTest, ACantileverIsAnsweredInWords) {
    const Shape beam = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s;
    s.id = 1;
    s.bodyId = "body";
    s.material = Steel();
    s.material.poisson = 0.0; // So that nothing peaks at the held end
    s.elementSize = 3.0;
    s.supports.push_back(Fixed(FlatAt(beam, &Vec3::x, 0.0)));
    s.loads.push_back(Loaded(3, "Force 1", LoadKind::Force, FlatAt(beam, &Vec3::x, 100.0), 300.0, LoadDirection::Vector, {0.0, 0.0, -1.0}));
    auto solved = RunStudy(Request(beam, s));
    ASSERT_TRUE(solved) << solved.error;
    // M c / I = 180 MPa of 400
    EXPECT_NEAR(RangeOf(ValuesOf(solved.value, 0, Quantity::Safety)).low.value, 400.0 / 180.0, 0.15);
    auto answer = InWords(solved.value);
    EXPECT_EQ(answer.verdict, Verdict::Good);
    EXPECT_TRUE(answer.sentences.front().starts_with("It holds, and could take 2.")) << answer.sentences.front();
    s.loads[0].magnitude = 900.0;
    solved = RunStudy(Request(beam, s));
    ASSERT_TRUE(solved) << solved.error;
    answer = InWords(solved.value);
    EXPECT_EQ(answer.verdict, Verdict::Bad);
    EXPECT_TRUE(answer.sentences.front().starts_with("It does not hold.")) << answer.sentences.front();
}

/// Two plates with a bolt through both. The upper one is pulled along X.
class BoltedJointTest : public SolveFatigueTest {
protected:
    static RunRequest Joint(double preload, double pull) {
        const Shape low = Joined(KernelAdapter::MakeBox(60.0, 30.0, 8.0).value, Rod(4.5, 8.0, {30.0, 15.0, 0.0}), BooleanOp::Cut);
        const Shape top = Joined(KernelAdapter::MakeBox(60.0, 30.0, 8.0, {0.0, 0.0, 8.0}).value, Rod(4.5, 8.0, {30.0, 15.0, 8.0}), BooleanOp::Cut);
        const Shape bolt = Joined(Joined(Rod(4.0, 16.0, {30.0, 15.0, 0.0}), Rod(7.0, 5.0, {30.0, 15.0, 16.0}), BooleanOp::Fuse), Rod(7.0, 5.0, {30.0, 15.0, -5.0}), BooleanOp::Fuse);
        RunRequest r;
        auto& s = r.study;
        s.id = 1;
        s.bodyId = "low";
        s.material = Steel();
        s.others = {{"top", Steel()}, {"bolt", Steel()}};
        s.contact = ContactKind::Touching;
        s.friction = 0.2;
        s.elementSize = 4.0;
        s.supports.push_back(Fixed(FlatAt(low, &Vec3::x, 0.0)));
        s.loads.push_back(Loaded(3, "Bolt 1", LoadKind::Preload,
                           Faces(bolt, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder && std::abs(f.centroid.z - 8.0) < 0.1; }, "bolt#"), preload));
        if (pull > 0.0) {
            s.loads.push_back(Loaded(4, "Pull", LoadKind::Force, FlatAt(top, &Vec3::x, 60.0, "top#"), pull, LoadDirection::Vector, {1.0, 0.0, 0.0}));
        }
        r.shape = low;
        r.others = {top, bolt};
        r.names = {"Low", "Top", "Bolt"};
        for (const auto& [id, shape] : {std::pair<std::string, const Shape*>{"low", &low}, {"top", &top}, {"bolt", &bolt}}) {
            for (const auto& face : KernelAdapter::EnumerateFaces(*shape)) {
                r.faceIndices[FaceKey(s, id, std::to_string(face.index))] = face.index;
            }
        }
        return r;
    }
};

TEST_F(BoltedJointTest, FrictionHoldsWhatTheBoltPressesTogether) {
    const auto solved = RunStudy(Joint(10000.0, 500.0));
    ASSERT_TRUE(solved) << solved.error;
    ASSERT_EQ(solved.value.bolts.size(), 1U);
    EXPECT_NEAR(solved.value.bolts[0].preload, 10000.0, 1.0);
    EXPECT_NEAR(solved.value.bolts[0].force, 10000.0, 300.0) << "a pull across the bolt hardly changes its force";
    const auto between = std::ranges::find_if(solved.value.contacts, [](const ContactForce& c) { return c.bodyIds[0] != "bolt" && c.bodyIds[1] != "bolt"; });
    ASSERT_NE(between, solved.value.contacts.end());
    EXPECT_NEAR(between->pressed, 10000.0, 300.0);
    EXPECT_NEAR(between->sideways, 500.0, 50.0);
    EXPECT_LT(Highest(solved.value, Quantity::Displacement), 0.05);
    const auto answer = InWords(solved.value);
    EXPECT_TRUE(std::ranges::any_of(answer.sentences, [](const std::string& s) { return s.find("do not slip") != std::string::npos; }));
}

} // namespace
