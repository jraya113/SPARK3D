// Every study is compared with a case that has a known answer.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/simulation/deck.hpp"
#include "spark3d/simulation/optimize_print.hpp"
#include "spark3d/simulation/print_mesh.hpp"
#include "spark3d/simulation/report.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::simulation;
using spark3d::kernel::Axis3;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::FaceInfo;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Result;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;

constexpr double kPi = std::numbers::pi;

Material TestSteel() {
    Material m;
    m.name = "Test steel";
    m.youngMPa = 200000.0;
    m.poisson = 0.3;
    m.densityKgM3 = 8000.0;
    m.yieldMPa = 250.0;
    m.conductivityWmK = 50.0;
    m.expansionPerK = 1.2e-5;
    return m;
}

/// The IDs of the faces that fit. In these tests an ID is the index as text.
std::vector<std::string> Faces(const Shape& shape, const std::function<bool(const FaceInfo&)>& fits) {
    std::vector<std::string> out;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (fits(face)) {
            out.push_back(std::to_string(face.index));
        }
    }
    return out;
}

std::vector<std::string> FlatAt(const Shape& shape, double Vec3::*axis, double place) {
    return Faces(shape, [&](const FaceInfo& f) {
        return f.surfaceType == FaceSurfaceType::Plane && std::abs(f.centroid.*axis - place) < 1.0e-6 &&
               std::abs(f.normal.*axis) > 0.99;
    });
}

std::vector<std::string> Round(const Shape& shape) {
    return Faces(shape, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; });
}

Study NewStudy(StudyKind kind, double elementSize) {
    Study s;
    s.id = 1;
    s.name = "Study 1";
    s.kind = kind;
    s.bodyId = "body";
    s.material = TestSteel();
    s.elementSize = elementSize;
    return s;
}

Support& AddSupport(Study& s, SupportKind kind, std::vector<std::string> faces) {
    Support support;
    support.id = static_cast<int>(s.supports.size()) + 10;
    support.name = "Support " + std::to_string(support.id);
    support.kind = kind;
    support.faceIds = std::move(faces);
    s.supports.push_back(support);
    return s.supports.back();
}

Load& AddLoad(Study& s, LoadKind kind, double magnitude, std::vector<std::string> faces = {}) {
    Load load;
    load.id = static_cast<int>(s.loads.size()) + 50;
    load.name = "Load " + std::to_string(load.id);
    load.kind = kind;
    load.magnitude = magnitude;
    load.faceIds = std::move(faces);
    s.loads.push_back(load);
    return s.loads.back();
}

Load& Along(Load& load, Vec3 direction) {
    load.along = LoadDirection::Vector;
    load.direction = direction;
    return load;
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

double Highest(const StudyResult& r, Quantity q, std::size_t step = 0) {
    return RangeOf(ValuesOf(r, step, q)).high.value;
}

/// The mean of a quantity over the nodes near a place.
double MeanNear(const StudyResult& r, Quantity q, const std::function<bool(const Vec3&)>& isNear) {
    const auto values = ValuesOf(r, 0, q);
    double sum = 0.0;
    int count = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (isNear(r.mesh.nodes[i])) {
            sum += values[i];
            ++count;
        }
    }
    EXPECT_GT(count, 0);
    return sum / count;
}

class SolveTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!SolverIsInstalled()) {
            GTEST_SKIP() << "CalculiX is not installed";
        }
    }
};

#define SOLVE(name, shape, study)                    \
    const auto name = RunStudy(Request(shape, study)); \
    ASSERT_TRUE(name) << name.error

/// Two nodes in the way that CalculiX writes them.
double SumOfResults(const std::string& first, const std::string& second) {
    const auto file = std::filesystem::temp_directory_path() / "spark3d_exponents.frd";
    std::ofstream(file, std::ios::binary) << "  100CL  101 1.000000000           2                     0    1           1\n"
                                          << " -4  STRESS      6    1\n -1         1" << first << "\n -1         2" << second << "\n -3\n";
    const auto steps = ReadFrd(file, 2);
    std::filesystem::remove(file);
    if (!steps) {
        return -1.0;
    }
    double sum = 0.0;
    for (const auto& stress : steps.value.at(0).stress) {
        for (std::size_t i = 0; i < 6; ++i) {
            sum += stress[i] * static_cast<double>(i + 1);
        }
    }
    return sum;
}

TEST(ReadFrdTest, ExponentsHaveTwoOrThreeDigits) {
    const double expected = 1.0 - 4.0 + 9.0 - 0.16 - 0.25 + 3600.0 + 1.0;
    EXPECT_NEAR(SumOfResults(" 1.00000E+00-2.00000E+00 3.00000E+00-4.00000E-02-5.00000E-02 6.00000E+02",
                             " 1.00000E+00 0.00000E+00 0.00000E+00 0.00000E+00 0.00000E+00 0.00000E+00"), expected, 1.0e-9);
    EXPECT_NEAR(SumOfResults("1.00000E+000-2.00000E+0003.00000E+000-4.00000E-002-5.00000E-0026.00000E+002\r",
                             "1.00000E+0000.00000E+0000.00000E+0000.00000E+0000.00000E+0000.00000E+000\r"), expected, 1.0e-9);
    EXPECT_EQ(SumOfResults(" 1.00000E+00         NaN 3.00000E+00 4.00000E+00 5.00000E+00 6.00000E+00",
                           " 1.00000E+00 0.00000E+00 0.00000E+00 0.00000E+00 0.00000E+00 0.00000E+00"), -1.0);
}

TEST_F(SolveTest, ABeamBendsAsTheTextbookSays) {
    const Shape beam = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 4.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Force, 100.0, FlatAt(beam, &Vec3::x, 100.0)), {0, 0, -2});
    SOLVE(r, beam, s);
    // Bending and shear of a beam: F L^3 / (3 E I) + F L / (k G A)
    const double inertia = 1.0e4 / 12.0;
    const double bend = 100.0 * 1.0e6 / (3.0 * 200000.0 * inertia) + 100.0 * 100.0 / (5.0 / 6.0 * 76923.0 * 100.0);
    EXPECT_NEAR(-RangeOf(ValuesOf(r.value, 0, Quantity::DisplacementZ)).low.value, bend, 0.02 * bend);
    // M c / I in the middle of the beam
    const double stress = MeanNear(r.value, Quantity::MaxPrincipal, [](const Vec3& p) {
        return std::abs(p.x - 50.0) < 4.0 && p.z > 9.99;
    });
    EXPECT_NEAR(stress, 100.0 * 50.0 * 5.0 / inertia, 1.0);
    ASSERT_EQ(r.value.reactions.size(), 1U);
    EXPECT_NEAR(r.value.reactions[0].force.z, 100.0, 0.1);
    EXPECT_NEAR(r.value.appliedForce.z, -100.0, 1.0e-6);
    EXPECT_NEAR(r.value.massKg, 0.08, 1.0e-6);
    EXPECT_TRUE(r.value.warnings.empty());
}

Material TestPlastic() {
    Material m;
    m.name = "Test plastic";
    m.youngMPa = 3000.0;
    m.poisson = 0.35;
    m.densityKgM3 = 1200.0;
    m.yieldMPa = 50.0;
    m.expansionPerK = 7.0e-5;
    return m;
}

/// A bar of 100 x 10 x 10 mm along X that is printed, held at one end and loaded at the other.
Study PrintedBar(const Shape& bar, double force, Vec3 along) {
    Study s = NewStudy(StudyKind::Stress, 4.0);
    s.material = TestPlastic();
    s.printing.on = true;
    AddSupport(s, SupportKind::Fixed, FlatAt(bar, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Force, force, FlatAt(bar, &Vec3::x, 100.0)), along);
    return s;
}

TEST(PrintMeshTest, WallsAndInsideFillTheBody) {
    struct Case {
        Shape shape;
        double walls = 0.0; // Their volume
        double all = 0.0;
    };
    const Case cases[] = {{KernelAdapter::MakeBox(100.0, 10.0, 10.0).value, 1.0e4 - 98.0 * 64.0, 1.0e4},
                          {KernelAdapter::MakeBox(60.0, 20.0, 1.5).value, 1800.0, 1800.0},
                          {KernelAdapter::MakeCylinder(10.0, 30.0).value, kPi * (3000.0 - 81.0 * 28.0), kPi * 3000.0}};
    for (const auto& c : cases) {
        for (const double size : {2.0, 4.0}) {
            SCOPED_TRACE(std::to_string(c.all) + " " + std::to_string(size));
            spark3d::meshing::VolumeMeshOptions options;
            options.size = size;
            const auto body = spark3d::meshing::GmshMesher::MeshSolid(c.shape, options);
            ASSERT_TRUE(body) << body.error;
            const auto print = MakePrintMesh(body.value, [](const Vec3&) { return 1.0; });
            ASSERT_EQ(print.solid.size(), print.mesh.elements.size());
            double walls = 0.0;
            for (const auto& wedge : print.wedges) {
                for (const auto& point : PointsOf(print.mesh, wedge)) {
                    EXPECT_GT(point.volume, 0.0);
                    walls += point.volume;
                }
            }
            double all = walls;
            for (std::size_t e = 0; e < print.solid.size(); ++e) {
                const auto at = [&](std::size_t i) { return print.mesh.nodes[static_cast<std::size_t>(print.mesh.elements[e][i])]; };
                const auto from = [&](std::size_t i) { return Vec3{at(i).x - at(0).x, at(i).y - at(0).y, at(i).z - at(0).z}; };
                const Vec3 a = from(1);
                const Vec3 b = from(2);
                const Vec3 d = from(3);
                const double volume = std::abs(a.x * (b.y * d.z - b.z * d.y) - a.y * (b.x * d.z - b.z * d.x) + a.z * (b.x * d.y - b.y * d.x)) / 6.0;
                walls += print.solid[e] * volume;
                all += volume;
            }
            EXPECT_NEAR(walls, c.walls, 0.01 * c.walls);
            EXPECT_NEAR(all, c.all, 0.02 * c.all); // The tetrahedra are counted with straight edges.
        }
    }
}

TEST_F(SolveTest, AStopWhileSolvingGivesNoResultAndNoMessage) {
    const Shape beam = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 4.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Force, 100.0, FlatAt(beam, &Vec3::x, 100.0));
    std::atomic<bool> cancel = false;
    bool isRead = false;
    auto request = Request(beam, s);
    request.cancel = &cancel;
    request.onStage = [&](RunStage stage) {
        cancel = cancel || stage == RunStage::Solving;
        isRead = isRead || stage == RunStage::Reading;
    };
    const auto stopped = RunStudy(request);
    EXPECT_FALSE(stopped);
    EXPECT_TRUE(stopped.error.empty()) << stopped.error;
    EXPECT_FALSE(isRead);
}

TEST_F(SolveTest, APrintedBarStretchesMoreAcrossItsLayers) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = PrintedBar(bar, 1000.0, {1, 0, 0});
    SOLVE(flat, bar, s);
    // F L / (E A)
    EXPECT_NEAR(Highest(flat.value, Quantity::DisplacementX), 1000.0 * 100.0 / (3000.0 * 100.0), 0.005);
    s.printing.up = {1, 0, 0};
    SOLVE(standing, bar, s);
    EXPECT_NEAR(Highest(standing.value, Quantity::DisplacementX), 1000.0 * 100.0 / (0.83 * 3000.0 * 100.0), 0.005);
    const auto middle = [](const Vec3& p) { return std::abs(p.x - 50.0) < 10.0; };
    EXPECT_NEAR(MeanNear(standing.value, Quantity::MaxPrincipal, middle), 10.0, 0.05);
    EXPECT_NEAR(MeanNear(standing.value, Quantity::LayerLoad, middle), 100.0 * 10.0 / (0.64 * 50.0), 0.3);
    EXPECT_NEAR(MeanNear(standing.value, Quantity::Safety, middle), 3.2, 0.03);
    EXPECT_NEAR(MeanNear(flat.value, Quantity::Safety, middle), 5.0, 0.03);
    EXPECT_NEAR(standing.value.reactions.at(0).force.x, -1000.0, 1.0);
    EXPECT_TRUE(standing.value.warnings.empty()) << standing.value.warnings.front();
}

TEST_F(SolveTest, LayersThatComeApartGiveAWarning) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = PrintedBar(bar, 3300.0, {1, 0, 0});
    s.printing.up = {1, 0, 0};
    SOLVE(r, bar, s);
    ASSERT_FALSE(r.value.warnings.empty());
    EXPECT_NE(r.value.warnings.front().find("layers would come apart"), std::string::npos);
}

TEST_F(SolveTest, APrintedBeamBendsAsItsWallsAndInfillDo) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = PrintedBar(bar, 10.0, {0, 0, -1});
    s.printing.infill = 0.2;
    s.printing.infillAngle = 0.0;
    s.printing.wall = 1.0;
    s.printing.topAndBottom = 1.0;
    SOLVE(r, bar, s);
    // A hollow box around a core of 8 x 8 mm. The core is about half as stiff as its share of plastic.
    const double core = 4096.0 / 12.0;
    const double walls = 1.0e4 / 12.0 - core;
    const double stiff = 3000.0 * walls + PrintedPlastic(s.material, s.printing).Infill()[0][0] * core;
    const double shear = 0.83 * 3000.0 / 2.7 * 20.0; // Of the two upright walls
    const double bend = 10.0 * 1.0e6 / (3.0 * stiff) + 10.0 * 100.0 / shear;
    EXPECT_NEAR(-RangeOf(ValuesOf(r.value, 0, Quantity::DisplacementZ)).low.value, bend, 0.03 * bend);
    const double stress = MeanNear(r.value, Quantity::MaxPrincipal, [](const Vec3& p) { return std::abs(p.x - 50.0) < 4.0 && p.z > 9.99; });
    EXPECT_NEAR(stress, 10.0 * 50.0 * 5.0 * 3000.0 / stiff, 0.3);
    ASSERT_EQ(r.value.reactions.size(), 1U);
    EXPECT_NEAR(r.value.reactions[0].force.z, 10.0, 0.05);
    // The walls without their share of the ends, which are walls too
    EXPECT_NEAR(r.value.massKg, 1200.0e-9 * (0.2 * 1.0e4 + 0.8 * (1.0e4 - 98.0 * 64.0)), 1.0e-5);
}

TEST_F(SolveTest, APrintedPartBendsLikeOneWithEveryWallOfItsInfill) {
    // The infill of the first part is really there: walls of 1 mm, 5 mm apart, along X and Y.
    Shape real = KernelAdapter::MakeBox(47.0, 12.0, 12.0).value;
    for (int i = 0; i < 9; ++i) {
        for (int j = 0; j < 2; ++j) {
            const auto hollow = KernelAdapter::MakeBox(4.0, 4.0, 10.0, {1.5 + 5.0 * i, 1.5 + 5.0 * j, 1.0});
            real = KernelAdapter::Boolean(real, hollow.value, BooleanOp::Cut).value;
        }
    }
    const Shape box = KernelAdapter::MakeBox(47.0, 12.0, 12.0).value;
    const auto solve = [&](const Shape& shape, double size, bool printed, Vec3 along) {
        Study s = NewStudy(StudyKind::Stress, size);
        s.material = TestPlastic();
        s.printing.on = printed;
        s.printing.layerStiffness = s.printing.layerStrength = s.printing.layerShear = 1.0;
        s.printing.infill = 0.36;
        s.printing.infillAngle = 0.0;
        s.printing.wall = s.printing.topAndBottom = 1.0;
        AddSupport(s, SupportKind::Fixed, FlatAt(shape, &Vec3::x, 0.0));
        Along(AddLoad(s, LoadKind::Force, 20.0, FlatAt(shape, &Vec3::x, 47.0)), along);
        return RunStudy(Request(shape, s));
    };
    for (const Vec3 along : {Vec3{0, -1, 0}, Vec3{0, 0, -1}}) {
        const auto expected = solve(real, 2.0, false, along);
        const auto found = solve(box, 4.0, true, along);
        ASSERT_TRUE(expected) << expected.error;
        ASSERT_TRUE(found) << found.error;
        const auto bend = [](const StudyResult& r) { return Highest(r, Quantity::Displacement); };
        EXPECT_NEAR(bend(found.value), bend(expected.value), 0.1 * bend(expected.value));
        EXPECT_NEAR(found.value.massKg, expected.value.massKg, 0.03 * expected.value.massKg);
        const auto side = [&](const Vec3& p) { return std::abs(p.x - 23.5) < 5.0 && (along.z != 0.0 ? p.z > 11.99 : p.y > 11.99); };
        const double stress = MeanNear(expected.value, Quantity::MaxPrincipal, side);
        EXPECT_NEAR(MeanNear(found.value, Quantity::MaxPrincipal, side), stress, 0.1 * stress);
    }
}

TEST_F(SolveTest, WallsThatMeetMakeAPlateSolid) {
    const Shape plate = KernelAdapter::MakeBox(60.0, 20.0, 1.5).value;
    Study s = NewStudy(StudyKind::Stress, 3.0);
    s.material = TestPlastic();
    AddSupport(s, SupportKind::Fixed, FlatAt(plate, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Force, 1.0, FlatAt(plate, &Vec3::x, 60.0)), {0, 0, -1});
    s.printing.on = true;
    SOLVE(solid, plate, s);
    s.printing.infill = 0.1;
    SOLVE(filled, plate, s);
    const double expected = Highest(solid.value, Quantity::Displacement);
    EXPECT_NEAR(Highest(filled.value, Quantity::Displacement), expected, 0.01 * expected);
    EXPECT_NEAR(filled.value.massKg, solid.value.massKg, 0.01 * solid.value.massKg);
}

TEST_F(SolveTest, InfillLowersTheWeightAndKeepsTheReactions) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 4.0);
    s.material = TestPlastic();
    s.printing.on = true;
    s.printing.infill = 0.15;
    s.printing.pattern = InfillPattern::Gyroid;
    AddSupport(s, SupportKind::Fixed, FlatAt(bar, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Gravity, 9.81).along = LoadDirection::Vector;
    SOLVE(r, bar, s);
    EXPECT_LT(r.value.massKg, 0.55 * 0.012);
    EXPECT_NEAR(r.value.appliedForce.z, -9.81 * r.value.massKg, 1.0e-6);
    EXPECT_NEAR(r.value.reactions.at(0).force.z, 9.81 * r.value.massKg, 1.0e-4);
}

TEST_F(SolveTest, ReinforcingMakesAPartStrongerWithLittlePlastic) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 20.0, 20.0).value;
    Study s = PrintedBar(bar, 200.0, {0, 0, -1});
    s.elementSize = 5.0;
    s.printing.infill = 0.15;
    ReinforceOptions options;
    options.thickerWalls = false;
    options.mostRounds = 2;
    const auto infill = ReinforceInfill(Request(bar, s), options);
    ASSERT_TRUE(infill) << infill.error;
    EXPECT_FALSE(infill.value.result.study.printing.denser.IsEmpty());
    EXPECT_GT(infill.value.safetyAfter, 1.1 * infill.value.safetyBefore);
    Study even = s; // As strong as with the same infill everywhere, but lighter
    even.printing.infill = 0.4;
    SOLVE(dense, bar, even);
    EXPECT_GT(infill.value.safetyAfter, PrintSafety(dense.value));
    EXPECT_LT(infill.value.result.massKg, dense.value.massKg);

    // In a beam, the walls are far from the middle and help more.
    options.thickerWalls = true;
    options.mostRounds = 1;
    const auto walls = ReinforceInfill(Request(bar, s), options);
    ASSERT_TRUE(walls) << walls.error;
    EXPECT_NEAR(walls.value.result.study.printing.wall, 1.25, 1.0e-9);
    EXPECT_GT(walls.value.safetyAfter, 1.2 * walls.value.safetyBefore);
    s.printing.infill = 1.0;
    EXPECT_FALSE(ReinforceInfill(Request(bar, s), options));
}

/// An ABS bar that sets at 95 degrees and is printed in air of 75 degrees.
Study WarpingBar(const Shape& bar) {
    Study s = PrintedBar(bar, 0.0, {0, 0, -1});
    s.kind = StudyKind::Warping;
    s.supports.clear();
    s.loads.clear();
    s.material.youngMPa = 1500.0;
    s.material.poisson = 0.35;
    s.material.expansionPerK = 60.0e-6;
    s.printing.infill = 1.0;
    s.printing.layerStiffness = 1.0;
    s.printing.heat = {95.0, 75.0, 75.0, 0.0};
    s.freeTemperature = 20.0;
    s.elementSize = 2.5;
    return s;
}

TEST_F(SolveTest, APrintedBarShrinksAndBendsAsCalculatedByHand) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 5.0, 3.0).value;
    Study s = WarpingBar(bar);
    // A bed that only keeps the bar flat. Every slice then shares its pull with those below, and
    // what is left bends the bar when it comes off.
    s.printing.heat.bedStiffness = 1.0e-4;
    SOLVE(sliding, bar, s);
    ASSERT_TRUE(sliding.value.warp);
    ASSERT_EQ(sliding.value.steps.size(), 2U);
    constexpr int kSlices = 6;
    std::array<double, kSlices> stretch{};
    for (int i = 0; i < kSlices; ++i) {
        for (int k = 0; k <= i; ++k) {
            stretch[static_cast<std::size_t>(k)] += (k == i ? 1.0 : 0.0) - 1.0 / (i + 1);
        }
    }
    double moment = 0.0; // For a height and a shrinkage of 1
    for (int i = 0; i < kSlices; ++i) {
        moment += stretch[static_cast<std::size_t>(i)] * ((i + 0.5) / kSlices - 0.5) / kSlices;
    }
    const double lift = 12.0 * moment * 60.0e-6 * 20.0 / 3.0 * 100.0 * 100.0 / 8.0;
    EXPECT_NEAR(sliding.value.warp->lift, lift, 0.05 * lift);
    EXPECT_DOUBLE_EQ(sliding.value.warp->loose, 0.0);
    // It cools by 75 degrees altogether.
    const auto x = RangeOf(ValuesOf(sliding.value, 0, Quantity::DisplacementX));
    const double shorter = 60.0e-6 * 75.0 * 100.0;
    EXPECT_NEAR(x.high.value - x.low.value, shorter, 0.12 * shorter); // The bent ends lean over too
    EXPECT_NEAR(sliding.value.massKg, 1.5e-6 * s.material.densityKgM3, 1.0e-9 * s.material.densityKgM3);

    // A rigid bed takes the whole pull, so hardly anything is left to bend the bar.
    s.printing.heat.bedStiffness = 0.0;
    SOLVE(rigid, bar, s);
    EXPECT_LT(rigid.value.warp->lift, 0.1 * lift);
    const auto stress = RangeOf(ValuesOf(rigid.value, 1, Quantity::MaxPrincipal));
    EXPECT_GT(stress.high.value, 1500.0 * 60.0e-6 * 20.0);
}

TEST_F(SolveTest, WarpingIsCloseToMeasuredPlatesAndLessInWarmAir) {
    // Armillotta, Bellotti and Cavallaro measured 0.67 mm for this plate of ABS. About 0.28 mm of
    // that is the roughness of its surface.
    const Shape plate = KernelAdapter::MakeBox(100.0, 20.0, 3.5).value;
    Study s = WarpingBar(plate);
    s.elementSize = 4.0;
    SOLVE(warped, plate, s);
    EXPECT_NEAR(warped.value.warp->lift, 0.39, 0.15);
    // The same when it stands another way in the model
    const Shape turned = KernelAdapter::MakeBox(3.5, 100.0, 20.0).value;
    Study other = s;
    other.printing.up = {-1.0, 0.0, 0.0};
    SOLVE(sideways, turned, other);
    EXPECT_NEAR(sideways.value.warp->lift, warped.value.warp->lift, 0.05 * warped.value.warp->lift);

    s.printing.heat.air = s.printing.heat.bed = 85.0;
    SOLVE(warm, plate, s);
    EXPECT_NEAR(warm.value.warp->lift, 0.5 * warped.value.warp->lift, 0.02);

    s.printing.heat = {95.0, 75.0, 75.0, 0.5};
    SOLVE(loose, plate, s);
    EXPECT_GT(loose.value.warp->loose, 0.05);
    EXPECT_LE(loose.value.warp->strongestPull, 0.5);
    EXPECT_FALSE(loose.value.warnings.empty());
    EXPECT_NE(WriteReport(loose.value, {}).find("comes off the bed"), std::string::npos);
}

TEST_F(SolveTest, TheStrongestDirectionHasTheLayersAlongThePull) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 20.0).value;
    Study s = PrintedBar(bar, 1000.0, {1, 0, 0});
    s.printing.up = {1, 0, 0};
    SOLVE(standing, bar, s);
    const auto ways = RankDirections(standing.value, bar);
    ASSERT_EQ(ways.size(), 6U);
    EXPECT_NEAR(ways.front().up.x, 0.0, 1.0e-9);
    EXPECT_NEAR(ways.front().height, 10.0, 1.0e-6);
    EXPECT_NEAR(ways.front().onBed, 2000.0, 1.0e-6);
    EXPECT_NEAR(std::abs(ways.back().up.x), 1.0, 1.0e-9);
    EXPECT_GT(ways.back().layerUse, 1.5 * ways.front().layerUse);
}

TEST_F(SolveTest, WarmingAPrintedPartGivesNoStress) {
    const Shape bar = KernelAdapter::MakeBox(40.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 4.0);
    s.material = TestPlastic();
    s.printing.on = true;
    s.printing.infill = 0.3;
    for (double Vec3::*axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
        AddSupport(s, SupportKind::Frictionless, FlatAt(bar, axis, 0.0));
    }
    AddLoad(s, LoadKind::Warming, 30.0);
    SOLVE(r, bar, s);
    EXPECT_NEAR(Highest(r.value, Quantity::DisplacementX), 40.0 * 30.0 * 7.0e-5, 1.0e-4);
    EXPECT_LT(Highest(r.value, Quantity::VonMises), 0.01);
}

TEST_F(SolveTest, APrintedBarVibratesFasterWhenItsInsideIsLight) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Vibration, 4.0);
    s.material = TestPlastic();
    s.modes = 2;
    AddSupport(s, SupportKind::Fixed, FlatAt(bar, &Vec3::x, 0.0));
    s.printing.on = true;
    SOLVE(solid, bar, s);
    s.printing.infill = 0.2;
    s.printing.infillAngle = 0.0;
    s.printing.wall = s.printing.topAndBottom = 1.0;
    SOLVE(light, bar, s);
    const double core = 4096.0 / 1.0e4;
    const double stiff = 1.0 - core + core * PrintedPlastic(s.material, s.printing).Infill()[0][0] / 3000.0;
    const double heavy = 0.2 + 0.8 * 0.36;
    const double expected = solid.value.steps.at(0).value * std::sqrt(stiff / heavy);
    EXPECT_NEAR(light.value.steps.at(0).value, expected, 0.04 * expected);
}

TEST_F(SolveTest, PressureInATubeGivesTheStressOfLame) {
    const Shape tube = KernelAdapter::Boolean(
        KernelAdapter::MakeCylinder(20.0, 20.0).value, KernelAdapter::MakeCylinder(10.0, 20.0).value, BooleanOp::Cut).value;
    Study s = NewStudy(StudyKind::Stress, 3.0);
    const auto bore = Faces(tube, [](const FaceInfo& f) {
        return f.surfaceType == FaceSurfaceType::Cylinder && f.area < 2 * kPi * 15.0 * 20.0;
    });
    const auto outside = Faces(tube, [](const FaceInfo& f) {
        return f.surfaceType == FaceSurfaceType::Cylinder && f.area > 2 * kPi * 15.0 * 20.0;
    });
    ASSERT_FALSE(bore.empty());
    AddLoad(s, LoadKind::Pressure, 30.0, bore);
    AddSupport(s, SupportKind::Frictionless, FlatAt(tube, &Vec3::z, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(tube, &Vec3::z, 20.0));
    auto& pin = AddSupport(s, SupportKind::Pin, outside);
    pin.holdsRadial = false;
    pin.holdsAxial = false;
    pin.holdsTurning = true; // Leaves the tube free to grow
    SOLVE(r, tube, s);
    const double ratio = (400.0 + 100.0) / (400.0 - 100.0);
    const double hoop = MeanNear(r.value, Quantity::MaxPrincipal, [](const Vec3& p) {
        return std::hypot(p.x, p.y) < 10.05 && p.z > 5.0 && p.z < 15.0;
    });
    EXPECT_NEAR(hoop, 30.0 * ratio, 0.05 * 30.0 * ratio);
}

TEST_F(SolveTest, AMomentTwistsAShaft) {
    const Shape shaft = KernelAdapter::MakeCylinder(5.0, 60.0).value;
    Study s = NewStudy(StudyKind::Stress, 2.5);
    AddSupport(s, SupportKind::Fixed, FlatAt(shaft, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Moment, 10.0, FlatAt(shaft, &Vec3::z, 60.0));
    SOLVE(r, shaft, s);
    const double polar = kPi * 625.0 / 2.0;
    const double shear = 10000.0 * 5.0 / polar;
    const double vonMises = MeanNear(r.value, Quantity::VonMises, [](const Vec3& p) {
        return std::abs(p.z - 30.0) < 5.0 && std::hypot(p.x, p.y) > 4.95;
    });
    EXPECT_NEAR(vonMises, std::sqrt(3.0) * shear, 0.05 * vonMises);
    const double travel = 10000.0 * 60.0 / (76923.0 * polar) * 5.0;
    EXPECT_NEAR(Highest(r.value, Quantity::Displacement), travel, 0.03 * travel);
}

TEST_F(SolveTest, ABearingLoadPushesOnOneSideOfTheHole) {
    const Shape plate = KernelAdapter::Boolean(
        KernelAdapter::MakeBox(60.0, 40.0, 8.0).value,
        KernelAdapter::MakeCylinder(6.0, 20.0, Axis3{{30.0, 20.0, -5.0}, {0, 0, 1}}).value, BooleanOp::Cut).value;
    Study s = NewStudy(StudyKind::Stress, 6.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(plate, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Bearing, 500.0, Round(plate)), {1, 0, 0});
    SOLVE(r, plate, s);
    EXPECT_NEAR(r.value.appliedForce.x, 500.0, 2.0);
    EXPECT_NEAR(r.value.appliedForce.y, 0.0, 2.0);
    EXPECT_NEAR(r.value.reactions[0].force.x, -r.value.appliedForce.x, 0.5);
}

TEST_F(SolveTest, WeightHangsFromTheSupport) {
    const Shape bar = KernelAdapter::MakeBox(10.0, 10.0, 100.0).value;
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(bar, &Vec3::z, 100.0));
    Along(AddLoad(s, LoadKind::Gravity, 10.0), {0, 0, -1});
    SOLVE(r, bar, s);
    EXPECT_NEAR(r.value.reactions[0].force.z, 0.8, 0.001);
}

TEST_F(SolveTest, WarmingGrowsAFreePartWithoutStress) {
    const Shape box = KernelAdapter::MakeBox(20.0, 30.0, 40.0).value;
    Study s = NewStudy(StudyKind::Stress, 10.0);
    AddSupport(s, SupportKind::Frictionless, FlatAt(box, &Vec3::x, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(box, &Vec3::y, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(box, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Warming, 100.0);
    SOLVE(r, box, s);
    EXPECT_NEAR(Highest(r.value, Quantity::DisplacementZ), 0.048, 1.0e-4);
    EXPECT_LT(Highest(r.value, Quantity::VonMises), 0.1);
}

TEST_F(SolveTest, WarmingAClampedBarGivesTheKnownStress) {
    const Shape bar = KernelAdapter::MakeBox(60.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 5.0);
    for (const auto& [axis, place] : {std::pair{&Vec3::x, 0.0}, std::pair{&Vec3::x, 60.0}, std::pair{&Vec3::y, 0.0}, std::pair{&Vec3::z, 0.0}}) {
        AddSupport(s, SupportKind::Frictionless, FlatAt(bar, axis, place));
    }
    AddLoad(s, LoadKind::Warming, 50.0);
    SOLVE(r, bar, s);
    // E times the expansion that the walls hold back: 200000 MPa x 0.000012 x 50 K
    EXPECT_NEAR(Highest(r.value, Quantity::VonMises), 120.0, 0.2);
}

TEST_F(SolveTest, ASlantedSupportWithADistanceMovesThePart) {
    // A box turned by 30 degrees slides on its faces, and one end is pulled by 0.1 mm.
    const double c = std::cos(kPi / 6.0);
    const double t = std::sin(kPi / 6.0);
    const auto profile = KernelAdapter::MakePolygonFace(
        {{0, 0}, {50 * c, 50 * t}, {50 * c - 10 * t, 50 * t + 10 * c}, {-10 * t, 10 * c}});
    ASSERT_TRUE(profile) << profile.error;
    const auto box = KernelAdapter::Extrude(profile.value, {0, 0, 1}, 10.0);
    ASSERT_TRUE(box) << box.error;
    const auto facing = [&](double x, double y) {
        return Faces(box.value, [&](const FaceInfo& f) { return f.normal.x * x + f.normal.y * y > 0.99; });
    };
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Frictionless, facing(-c, -t));
    AddSupport(s, SupportKind::Frictionless, facing(t, -c));
    AddSupport(s, SupportKind::Frictionless, FlatAt(box.value, &Vec3::z, 0.0));
    auto& pull = AddSupport(s, SupportKind::Displacement, facing(c, t));
    pull.displacement = {0.1 * c, 0.1 * t, std::nullopt};
    SOLVE(r, box.value, s);
    const double stress = MeanNear(r.value, Quantity::VonMises, [&](const Vec3& p) {
        return std::abs(p.x * c + p.y * t - 25.0) < 5.0;
    });
    EXPECT_NEAR(stress, 200000.0 * 0.1 / 50.0, 8.0);
    EXPECT_FALSE(r.value.warnings.empty()); // More than the strength of 250 MPa
}

TEST_F(SolveTest, ACantileverVibratesAtItsNaturalFrequency) {
    const Shape beam = KernelAdapter::MakeBox(200.0, 12.0, 10.0).value;
    Study s = NewStudy(StudyKind::Vibration, 6.0);
    s.modes = 3;
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    SOLVE(r, beam, s);
    ASSERT_EQ(r.value.steps.size(), 3U);
    const auto natural = [](double thickness) {
        return 1.8751 * 1.8751 / (2.0 * kPi * 0.2 * 0.2) * std::sqrt(2.0e11 * thickness * thickness / 12.0 / 8000.0);
    };
    EXPECT_NEAR(r.value.steps[0].value, natural(0.010), 0.02 * natural(0.010));
    EXPECT_NEAR(r.value.steps[1].value, natural(0.012), 0.02 * natural(0.012));
}

TEST_F(SolveTest, TheLastShapeIsAsExactAsTheFirst) {
    const Shape beam = KernelAdapter::MakeBox(200.0, 12.0, 10.0).value;
    Study s = NewStudy(StudyKind::Vibration, 7.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    s.modes = 12;
    SOLVE(many, beam, s);
    ASSERT_EQ(many.value.steps.size(), 12U);
    for (const int modes : {1, 2, 3, 4}) {
        s.modes = modes;
        SOLVE(r, beam, s);
        ASSERT_EQ(r.value.steps.size(), static_cast<std::size_t>(modes));
        const double exact = many.value.steps[static_cast<std::size_t>(modes) - 1].value;
        EXPECT_NEAR(r.value.steps.back().value, exact, 0.005 * exact) << modes;
    }
}

TEST_F(SolveTest, AColumnBucklesAtTheLoadOfEuler) {
    const Shape column = KernelAdapter::MakeBox(12.0, 10.0, 200.0).value;
    Study s = NewStudy(StudyKind::Buckling, 6.0);
    s.modes = 2;
    AddSupport(s, SupportKind::Fixed, FlatAt(column, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Force, 1000.0, FlatAt(column, &Vec3::z, 200.0));
    SOLVE(r, column, s);
    ASSERT_EQ(r.value.steps.size(), 2U);
    const double euler = kPi * kPi * 200000.0 * (12.0 * 1000.0 / 12.0) / (4.0 * 200.0 * 200.0) / 1000.0;
    EXPECT_NEAR(r.value.steps[0].value, euler, 0.02 * euler);
}

TEST_F(SolveTest, HeatFlowsThroughABarToTheAir) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Heat, 5.0);
    AddLoad(s, LoadKind::HeatFlow, 2.0, FlatAt(bar, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Convection, 500.0, FlatAt(bar, &Vec3::x, 100.0)).ambient = 25.0;
    SOLVE(r, bar, s);
    // 2 W through 1e-4 m2: 40 K over the film, and 40 K along the bar
    const auto range = RangeOf(ValuesOf(r.value, 0, Quantity::Temperature));
    EXPECT_NEAR(range.low.value, 65.0, 0.1);
    EXPECT_NEAR(range.high.value, 105.0, 0.1);
    EXPECT_NEAR(Highest(r.value, Quantity::HeatFlux), 20000.0, 50.0);
}

TEST_F(SolveTest, AHeatSpotInTheMiddleOfAPlateIsTheHottestPlace) {
    // Heat that enters a disk in a round spot and leaves at the rim. The disk is thin compared with
    // the spot, so the heat only spreads outward.
    const double k = 50.0;
    const double thickness = 1.0;
    const double spot = 5.0;
    const double rim = 40.0;
    const Shape disk = KernelAdapter::MakeCylinder(rim, thickness).value;
    Study s = NewStudy(StudyKind::Heat, 4.0);
    auto& heat = AddLoad(s, LoadKind::HeatSpot, 3.0, FlatAt(disk, &Vec3::z, thickness));
    heat.at = {0.0, 0.0, thickness};
    heat.diameter = 2.0 * spot;
    AddLoad(s, LoadKind::Temperature, 20.0, Round(disk));
    SOLVE(r, disk, s);
    const double perMeter = 3.0 / (2.0 * kPi * k * thickness * 1.0e-3);
    const double expected = perMeter * (std::log(rim / spot) + 0.5);
    ASSERT_EQ(r.value.spots.size(), 1U);
    EXPECT_EQ(r.value.spots[0].loadId, s.loads[0].id);
    EXPECT_NEAR(r.value.spots[0].celsius - 20.0, expected, 0.01 * expected);
    EXPECT_NEAR(Highest(r.value, Quantity::Temperature), r.value.spots[0].celsius, 0.01 * expected);
    EXPECT_NE(WriteReport(r.value, {}).find("Temperature of the heat spots"), std::string::npos);
}

TEST_F(SolveTest, HeatSpotsWarmTheirOwnSideAndLeaveThroughTheAir) {
    const Shape board = KernelAdapter::MakeBox(60.0, 40.0, 1.6).value;
    Study s = NewStudy(StudyKind::Heat, 3.0);
    s.material.conductivityWmK = 8.0;
    const auto add = [&](double watts, Vec3 at, double diameter) {
        auto& heat = AddLoad(s, LoadKind::HeatSpot, watts, FlatAt(board, &Vec3::z, at.z));
        heat.at = at;
        heat.diameter = diameter;
    };
    add(0.5, {15.0, 20.0, 1.6}, 6.0);
    add(0.1, {45.0, 20.0, 0.0}, 2.0);
    add(0.0, {59.0, 39.0, 1.6}, 4.0); // Partly over the edge
    AddLoad(s, LoadKind::Convection, 10.0, Faces(board, [](const FaceInfo&) { return true; })).ambient = 25.0;
    SOLVE(r, board, s);
    ASSERT_EQ(r.value.spots.size(), 3U);
    EXPECT_GT(r.value.spots[0].celsius, r.value.spots[1].celsius);
    EXPECT_GT(r.value.spots[1].celsius, r.value.spots[2].celsius);
    // All heat leaves through the air, so the average of the surface is known.
    const double area = 2.0 * (60.0 * 40.0 + 60.0 * 1.6 + 40.0 * 1.6) * 1.0e-6;
    const double average = 25.0 + 0.6 / (10.0 * area);
    const auto range = RangeOf(ValuesOf(r.value, 0, Quantity::Temperature));
    EXPECT_LT(range.low.value, average);
    EXPECT_GT(range.high.value, average);
}

TEST_F(SolveTest, SmallHolesCanBeLeftOut) {
    Shape plate = KernelAdapter::MakeBox(40.0, 20.0, 1.6).value;
    for (int i = 0; i < 12; ++i) {
        spark3d::kernel::Axis3 axis;
        axis.origin = {5.0 + 2.54 * i, 10.0, -1.0};
        plate = KernelAdapter::Boolean(plate, KernelAdapter::MakeCylinder(0.5, 5.0, axis).value, BooleanOp::Cut).value;
    }
    Study s = NewStudy(StudyKind::Heat, 4.0);
    AddLoad(s, LoadKind::HeatFlow, 1.0, FlatAt(plate, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Temperature, 20.0, FlatAt(plate, &Vec3::x, 40.0));
    AddLoad(s, LoadKind::Convection, 1.0e-6, Faces(plate, [](const FaceInfo&) { return true; }));
    SOLVE(all, plate, s);
    s.leftOutHoles = 1.0;
    SOLVE(few, plate, s);
    EXPECT_LT(2 * few.value.mesh.nodes.size(), all.value.mesh.nodes.size());
    EXPECT_NEAR(Highest(few.value, Quantity::Temperature), 20.0 + 1.0 * 0.04 / (50.0 * 20.0 * 1.6e-6), 0.1);
    EXPECT_GT(Highest(all.value, Quantity::Temperature), Highest(few.value, Quantity::Temperature));

    AddLoad(s, LoadKind::HeatFlow, 1.0, {Round(plate).front()});
    const auto refused = RunStudy(Request(plate, s));
    EXPECT_FALSE(refused);
    EXPECT_NE(refused.error.find("left out"), std::string::npos) << refused.error;
}

TEST(DeckTest, RefusesAHeatSpotBesideItsFace) {
    const Shape plate = KernelAdapter::MakeBox(20.0, 20.0, 2.0).value;
    Study s = NewStudy(StudyKind::Heat, 5.0);
    auto& heat = AddLoad(s, LoadKind::HeatSpot, 1.0, FlatAt(plate, &Vec3::z, 2.0));
    heat.at = {30.0, 10.0, 2.0};
    heat.diameter = 4.0;
    AddLoad(s, LoadKind::Temperature, 20.0, FlatAt(plate, &Vec3::x, 0.0));
    spark3d::meshing::VolumeMeshOptions options;
    options.size = 5.0;
    const auto mesh = spark3d::meshing::GmshMesher::MeshSolid(plate, options);
    ASSERT_TRUE(mesh) << mesh.error;
    const auto index = [](std::string_view id) { return std::stoi(std::string(id)); };
    const auto refused = BuildDeck(s, mesh.value, index);
    EXPECT_FALSE(refused);
    EXPECT_NE(refused.error.find("not on its face"), std::string::npos);
    s.loads[0].at = {10.0, 10.0, 2.0};
    const auto deck = BuildDeck(s, mesh.value, index);
    ASSERT_TRUE(deck) << deck.error;
    EXPECT_DOUBLE_EQ(deck.value.totalHeat, 1.0);
}

TEST_F(SolveTest, HeatMadeInsideLeavesThroughTheEnd) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Heat, 5.0);
    AddLoad(s, LoadKind::HeatSource, 2.0);
    AddLoad(s, LoadKind::Temperature, 20.0, FlatAt(bar, &Vec3::x, 100.0));
    SOLVE(r, bar, s);
    EXPECT_NEAR(Highest(r.value, Quantity::Temperature), 20.0 + 20.0, 0.1); // q L^2 / (2 k)
}

TEST_F(SolveTest, AHotPartBetweenWallsIsPressed) {
    const Shape bar = KernelAdapter::MakeBox(50.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::HeatStress, 5.0);
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::x, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::x, 50.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::y, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Temperature, 70.0, FlatAt(bar, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Temperature, 70.0, FlatAt(bar, &Vec3::x, 50.0));
    SOLVE(r, bar, s);
    EXPECT_NEAR(RangeOf(ValuesOf(r.value, 0, Quantity::MinPrincipal)).low.value, -200000.0 * 1.2e-5 * 50.0, 1.5);
    ASSERT_EQ(r.value.reactions.size(), 4U);
    EXPECT_NEAR(r.value.reactions[0].force.x, 12000.0, 100.0);
}

TEST_F(SolveTest, SpinningPullsTheRimOutward) {
    const Shape disk = KernelAdapter::MakeCylinder(50.0, 5.0).value;
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Frictionless, FlatAt(disk, &Vec3::z, 0.0));
    auto& pin = AddSupport(s, SupportKind::Pin, Round(disk));
    pin.holdsRadial = false;
    pin.holdsAxial = false;
    pin.holdsTurning = true;
    AddLoad(s, LoadKind::Spin, 10000.0, Round(disk));
    SOLVE(r, disk, s);
    // In the middle of a thin disk: (3 + v) / 8 rho w^2 R^2
    const double speed = 10000.0 * 2.0 * kPi / 60.0;
    const double stress = 3.3 / 8.0 * 8.0e-9 * speed * speed * 2500.0;
    const double middle = MeanNear(r.value, Quantity::MaxPrincipal, [](const Vec3& p) { return std::hypot(p.x, p.y) < 6.0; });
    EXPECT_NEAR(middle, stress, 0.04 * stress);
}

TEST_F(SolveTest, ARunCanBeCancelled) {
    const Shape box = KernelAdapter::MakeBox(20.0, 20.0, 20.0).value;
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(box, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Force, 10.0, FlatAt(box, &Vec3::z, 20.0));
    auto request = Request(box, s);
    std::atomic<bool> cancel{true};
    request.cancel = &cancel;
    const auto r = RunStudy(request);
    EXPECT_FALSE(r);
    EXPECT_TRUE(r.error.empty()) << r.error;
}

/// What the deck says about a study that cannot be solved.
std::string ReasonFor(const Shape& shape, const Study& study) {
    spark3d::meshing::VolumeMeshOptions options;
    options.size = 8.0;
    const auto mesh = spark3d::meshing::GmshMesher::MeshSolid(shape, options);
    EXPECT_TRUE(mesh) << mesh.error;
    const auto count = static_cast<int>(mesh.value.faces.size());
    return BuildDeck(study, mesh.value, [count](std::string_view id) {
        const int index = std::stoi(std::string(id));
        return index < count ? index : -1;
    }).error;
}

TEST(DeckTest, SaysHowAPartCanStillMove) {
    const Shape box = KernelAdapter::MakeBox(20.0, 20.0, 20.0).value;
    Study s = NewStudy(StudyKind::Stress, 8.0);
    AddLoad(s, LoadKind::Force, 10.0, FlatAt(box, &Vec3::z, 20.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(box, &Vec3::z, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(box, &Vec3::y, 0.0));
    EXPECT_NE(ReasonFor(box, s).find("slide in the X direction"), std::string::npos) << ReasonFor(box, s);
    AddSupport(s, SupportKind::Frictionless, FlatAt(box, &Vec3::x, 0.0));
    EXPECT_EQ(ReasonFor(box, s), "");
}

TEST(DeckTest, APinLetsAShaftTurn) {
    const Shape shaft = KernelAdapter::MakeCylinder(10.0, 30.0).value;
    Study s = NewStudy(StudyKind::Stress, 8.0);
    AddLoad(s, LoadKind::Moment, 1.0, FlatAt(shaft, &Vec3::z, 30.0));
    auto& pin = AddSupport(s, SupportKind::Pin, Round(shaft));
    EXPECT_NE(ReasonFor(shaft, s).find("turn around the Z direction"), std::string::npos) << ReasonFor(shaft, s);
    pin.holdsTurning = true;
    EXPECT_EQ(ReasonFor(shaft, s), "");
}

TEST(DeckTest, NamesTheLoadWhoseFaceIsGone) {
    const Shape box = KernelAdapter::MakeBox(20.0, 20.0, 20.0).value;
    Study s = NewStudy(StudyKind::Stress, 8.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(box, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Force, 10.0, {"99"}).name = "Push";
    EXPECT_NE(ReasonFor(box, s).find("\"Push\" no longer exists"), std::string::npos) << ReasonFor(box, s);
}

TEST(DeckTest, AForceOnAWholeCylinderNeedsADirection) {
    const Shape shaft = KernelAdapter::MakeCylinder(10.0, 30.0).value;
    Study s = NewStudy(StudyKind::Stress, 8.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(shaft, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Force, 10.0, Round(shaft));
    EXPECT_NE(ReasonFor(shaft, s).find("needs a direction"), std::string::npos);
    s.loads[0].kind = LoadKind::Bearing;
    EXPECT_NE(ReasonFor(shaft, s).find("needs a direction"), std::string::npos);
    Along(s.loads[0], {0, 0, 1});
    EXPECT_NE(ReasonFor(shaft, s).find("points along its face"), std::string::npos);
}

StudyResult SmallResult() {
    StudyResult r;
    r.study = NewStudy(StudyKind::Stress, 5.0);
    r.study.name = "Arm <b> & \"co\"";
    AddSupport(r.study, SupportKind::Fixed, {"1"}).name = "Wall";
    Along(AddLoad(r.study, LoadKind::Force, 100.0, {"2"}), {0, 0, -1}).name = "Push";
    r.mesh.nodes = {{0, 0, 0}, {10, 0, 0}};
    ResultStep step;
    step.displacement = {{0, 0, 0}, {0, 0, -0.25}};
    step.stress = {{125, 0, 0, 0, 0, 0}, {10, 0, 0, 0, 0, 0}};
    r.steps.push_back(step);
    r.reactions.push_back({10, {0, 0, 100}});
    r.appliedForce = {0, 0, -100};
    r.massKg = 0.5;
    r.warnings.push_back("Mind the gap");
    return r;
}

TEST(ReportTest, HoldsTheStudyAndItsResults) {
    const auto html = WriteReport(SmallResult(), {{"Von Mises stress", "iVBORw0KGgo="}});
    for (const char* part : {"Arm &lt;b&gt; &amp; &quot;co&quot;", "Test steel", "Wall", "Push", "100 N along (0, 0, -1)",
                             "125 MPa", "0.25 mm", "Mind the gap", "data:image/png;base64,iVBORw0KGgo=", "Safety factor"}) {
        EXPECT_NE(html.find(part), std::string::npos) << part;
    }
    EXPECT_EQ(html.find("Arm <b>"), std::string::npos);
}

TEST(ReportTest, ListsTheFrequencies) {
    auto r = SmallResult();
    r.study.kind = StudyKind::Vibration;
    r.reactions.clear();
    r.steps[0].stress.clear();
    r.steps[0].value = 123.4;
    r.steps.push_back(r.steps[0]);
    r.steps[1].value = 567.8;
    const auto html = WriteReport(r, {});
    EXPECT_NE(html.find("123.4 Hz"), std::string::npos);
    EXPECT_NE(html.find("567.8 Hz"), std::string::npos);
    EXPECT_EQ(html.find("0.25 mm"), std::string::npos); // The size of a vibration means nothing.
}

TEST(StressTest, VonMisesAndPrincipalStresses) {
    EXPECT_NEAR(VonMises({100, 0, 0, 0, 0, 0}), 100.0, 1e-9);
    EXPECT_NEAR(VonMises({0, 0, 0, 10, 0, 0}), std::sqrt(300.0), 1e-9);
    EXPECT_NEAR(VonMises({7, 7, 7, 0, 0, 0}), 0.0, 1e-9);
    const auto p = PrincipalStresses({0, 0, 5, 10, 0, 0});
    EXPECT_NEAR(p[0], 10.0, 1e-9);
    EXPECT_NEAR(p[1], 5.0, 1e-9);
    EXPECT_NEAR(p[2], -10.0, 1e-9);
}

// --- Several parts ---

struct Part {
    std::string id;
    Shape shape;
};

RunRequest PartsRequest(const Study& given, const std::vector<Part>& parts) {
    RunRequest r;
    r.study = given;
    r.study.bodyId = parts.front().id;
    r.shape = parts.front().shape;
    for (std::size_t i = 1; i < parts.size(); ++i) {
        if (r.study.others.size() < i) {
            r.study.others.push_back({parts[i].id, given.material});
        }
        r.others.push_back(parts[i].shape);
    }
    for (const auto& part : parts) {
        for (const auto& face : KernelAdapter::EnumerateFaces(part.shape)) {
            r.faceIndices[FaceKey(r.study, part.id, std::to_string(face.index))] = face.index;
        }
    }
    return r;
}

std::vector<std::string> On(const std::string& body, std::vector<std::string> faces) {
    for (auto& f : faces) {
        f = body + "#" + f;
    }
    return faces;
}

Shape BoxAt(double x, double y, double z, double sx, double sy, double sz) {
    return KernelAdapter::MakeBox(sx, sy, sz, {x, y, z}).value;
}

double Lowest(const StudyResult& r, Quantity q) {
    return RangeOf(ValuesOf(r, 0, q)).low.value;
}

TEST_F(SolveTest, GluedPartsBendLikeOneBeam) {
    const std::vector<Part> parts{{"a", BoxAt(0, 0, 0, 40, 10, 10)}, {"b", BoxAt(40, 0, 0, 60, 10, 10)}};
    Study s = NewStudy(StudyKind::Stress, 4.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(parts[0].shape, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Force, 100.0, On("b", FlatAt(parts[1].shape, &Vec3::x, 100.0))), {0, 0, -1});
    const auto r = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(r) << r.error;
    const double bend = 100.0 * 1.0e6 / (3.0 * 200000.0 * 1.0e4 / 12.0) + 100.0 * 100.0 / (5.0 / 6.0 * 76923.0 * 100.0);
    EXPECT_NEAR(-Lowest(r.value, Quantity::DisplacementZ), bend, 0.02 * bend);
    ASSERT_EQ(r.value.parts.size(), 2U);
    ASSERT_EQ(r.value.reactions.size(), 1U);
    EXPECT_NEAR(r.value.reactions[0].force.z, 100.0, 0.1);
    ASSERT_EQ(r.value.contacts.size(), 1U);
    const auto& c = r.value.contacts[0];
    EXPECT_NEAR(std::abs(c.force.z), 100.0, 0.1);
    EXPECT_NEAR(c.force.x, 0.0, 0.1);
    EXPECT_EQ(c.force.z > 0.0, c.bodyIds[0] == "b"); // The held part pushes the loaded one up.
    EXPECT_NEAR(r.value.massKg, 0.08, 1.0e-6);
}

TEST_F(SolveTest, PartsThatSlideBendLikeLooseLeaves) {
    const std::vector<Part> parts{{"low", BoxAt(0, 0, 0, 100, 10, 5)}, {"top", BoxAt(0, 0, 5, 100, 10, 5)}};
    Study s = NewStudy(StudyKind::Stress, 3.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(parts[0].shape, &Vec3::x, 0.0));
    s.supports[0].faceIds.push_back(On("top", FlatAt(parts[1].shape, &Vec3::x, 0.0))[0]);
    Along(AddLoad(s, LoadKind::Force, 50.0, On("top", FlatAt(parts[1].shape, &Vec3::x, 100.0))), {0, 0, -1});
    s.others = {{"top", TestSteel()}};
    const double leaf = 10.0 * 125.0 / 12.0;
    for (const auto kind : {ContactKind::Sliding, ContactKind::Touching}) {
        s.contact = kind;
        const auto r = RunStudy(PartsRequest(s, parts));
        ASSERT_TRUE(r) << r.error;
        const double loose = 50.0 * 1.0e6 / (3.0 * 200000.0 * 2.0 * leaf);
        EXPECT_NEAR(-Lowest(r.value, Quantity::DisplacementZ), loose, 0.04 * loose) << TitleOf(kind);
        EXPECT_NEAR(r.value.reactions[0].force.z, 50.0, 0.1);
        ASSERT_EQ(r.value.contacts.size(), 1U);
        EXPECT_GT(std::abs(r.value.contacts[0].force.z), 15.0); // The lower leaf carries about half.
    }
    s.contact = ContactKind::Glued;
    const auto r = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(r) << r.error;
    const double solid = 50.0 * 1.0e6 / (3.0 * 200000.0 * 8.0 * leaf);
    EXPECT_NEAR(-Lowest(r.value, Quantity::DisplacementZ), solid, 0.05 * solid);
}

TEST_F(SolveTest, PartsThatTouchPressButDoNotPull) {
    // A beam rests on a block under its free end.
    const std::vector<Part> parts{{"beam", BoxAt(0, 0, 0, 100, 10, 10)}, {"block", BoxAt(90, 0, -10, 10, 10, 10)}};
    Study s = NewStudy(StudyKind::Stress, 3.0);
    s.contact = ContactKind::Touching;
    AddSupport(s, SupportKind::Fixed, FlatAt(parts[0].shape, &Vec3::x, 0.0));
    AddSupport(s, SupportKind::Fixed, On("block", FlatAt(parts[1].shape, &Vec3::z, -10.0)));
    Along(AddLoad(s, LoadKind::Force, 100.0, FlatAt(parts[0].shape, &Vec3::x, 100.0)), {0, 0, -1});
    const auto down = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(down) << down.error;
    EXPECT_GT(down.value.reactions[1].force.z, 80.0);
    EXPECT_NEAR(down.value.reactions[0].force.z + down.value.reactions[1].force.z, 100.0, 0.5);
    ASSERT_EQ(down.value.contacts.size(), 1U);
    EXPECT_NEAR(std::abs(down.value.contacts[0].force.z), down.value.reactions[1].force.z, 1.0);

    s.loads[0].direction = {0, 0, 1};
    const auto up = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(up) << up.error;
    EXPECT_NEAR(up.value.reactions[1].force.z, 0.0, 0.1);
    const double bend = 100.0 * 1.0e6 / (3.0 * 200000.0 * 1.0e4 / 12.0);
    EXPECT_NEAR(Highest(up.value, Quantity::DisplacementZ), bend, 0.03 * bend);
}

TEST_F(SolveTest, FrictionHoldsAPressedPart) {
    const std::vector<Part> parts{{"floor", BoxAt(-10, -10, -10, 40, 40, 10)}, {"block", BoxAt(0, 0, 0, 20, 20, 10)}};
    Study s = NewStudy(StudyKind::Stress, 5.0);
    s.contact = ContactKind::Touching;
    s.friction = 0.3;
    AddSupport(s, SupportKind::Fixed, FlatAt(parts[0].shape, &Vec3::z, -10.0));
    const auto top = On("block", FlatAt(parts[1].shape, &Vec3::z, 10.0));
    Along(AddLoad(s, LoadKind::Force, 4000.0, top), {0, 0, -1});
    Along(AddLoad(s, LoadKind::Force, 800.0, top), {1, 0, 0});
    const auto r = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(r) << r.error;
    EXPECT_NEAR(r.value.reactions[0].force.z, 4000.0, 5.0);
    EXPECT_NEAR(r.value.reactions[0].force.x, -800.0, 5.0);
    EXPECT_LT(Highest(r.value, Quantity::Displacement), 0.01);
}

TEST_F(SolveTest, HeatFlowsFromPartToPart) {
    const std::vector<Part> parts{{"a", BoxAt(0, 0, 0, 40, 10, 10)}, {"b", BoxAt(40, 0, 0, 60, 10, 10)}};
    Study s = NewStudy(StudyKind::Heat, 5.0);
    AddLoad(s, LoadKind::Temperature, 0.0, FlatAt(parts[0].shape, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::HeatFlow, 10.0, On("b", FlatAt(parts[1].shape, &Vec3::x, 100.0)));
    Material poor = TestSteel();
    poor.conductivityWmK = 25.0;
    s.others = {{"b", poor}};
    const auto r = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(r) << r.error;
    // Watts times length over conductivity and area
    EXPECT_NEAR(Highest(r.value, Quantity::Temperature), 10.0 * 0.04 / (50.0 * 1.0e-4) + 10.0 * 0.06 / (25.0 * 1.0e-4), 0.5);
}

TEST_F(SolveTest, EachPartHasItsOwnStrength) {
    const std::vector<Part> parts{{"a", BoxAt(0, 0, 0, 40, 10, 10)}, {"b", BoxAt(40, 0, 0, 60, 10, 10)}};
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Frictionless, FlatAt(parts[0].shape, &Vec3::x, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(parts[0].shape, &Vec3::y, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(parts[0].shape, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Force, -5000.0, On("b", FlatAt(parts[1].shape, &Vec3::x, 100.0))); // 50 MPa
    Material weak = TestSteel();
    weak.yieldMPa = 100.0;
    s.others = {{"b", weak}};
    const auto r = RunStudy(PartsRequest(s, parts));
    ASSERT_TRUE(r) << r.error;
    const auto safety = ValuesOf(r.value, 0, Quantity::Safety);
    EXPECT_NEAR(safety[r.value.parts[0].nodes.begin], 5.0, 0.05);
    EXPECT_NEAR(safety[r.value.parts[1].nodes.begin], 2.0, 0.02);
}

TEST_F(SolveTest, SaysWhichPartIsLoose) {
    const std::vector<Part> parts{{"a", BoxAt(0, 0, 0, 40, 10, 10)}, {"b", BoxAt(41, 0, 0, 60, 10, 10)}};
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(parts[0].shape, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Force, 100.0, On("b", FlatAt(parts[1].shape, &Vec3::x, 101.0)));
    const auto apart = RunStudy(PartsRequest(s, parts));
    ASSERT_FALSE(apart);
    EXPECT_NE(apart.error.find("b touches no other part"), std::string::npos) << apart.error;
    s.contactGap = 1.0;
    EXPECT_TRUE(RunStudy(PartsRequest(s, parts)));
    s.supports[0].kind = SupportKind::Frictionless;
    const auto slides = RunStudy(PartsRequest(s, parts));
    ASSERT_FALSE(slides);
    EXPECT_NE(slides.error.find("can still"), std::string::npos) << slides.error;
}

TEST_F(SolveTest, GluedPartsVibrateAndBuckleLikeOne) {
    const std::vector<Part> parts{{"a", BoxAt(0, 0, 0, 40, 10, 10)}, {"b", BoxAt(40, 0, 0, 60, 10, 10)}};
    const Shape whole = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    for (const auto kind : {StudyKind::Vibration, StudyKind::Buckling}) {
        Study s = NewStudy(kind, 5.0);
        s.modes = 2;
        AddSupport(s, SupportKind::Fixed, FlatAt(whole, &Vec3::x, 0.0));
        AddLoad(s, LoadKind::Force, 1000.0, FlatAt(whole, &Vec3::x, 100.0));
        SOLVE(one, whole, s);
        s.supports[0].faceIds = FlatAt(parts[0].shape, &Vec3::x, 0.0);
        s.loads[0].faceIds = On("b", FlatAt(parts[1].shape, &Vec3::x, 100.0));
        const auto two = RunStudy(PartsRequest(s, parts));
        ASSERT_TRUE(two) << two.error;
        EXPECT_NEAR(two.value.steps[0].value, one.value.steps[0].value, 0.01 * one.value.steps[0].value);
    }
}

TEST_F(SolveTest, ShrinkFreePinFillsItsHole) {
    // A pin that sits in a plate carries a force across it to the plate.
    const auto plate = KernelAdapter::Boolean(BoxAt(-20, -20, 0, 40, 40, 10), KernelAdapter::MakeCylinder(5.0, 10.0).value, BooleanOp::Cut);
    ASSERT_TRUE(plate) << plate.error;
    const std::vector<Part> parts{{"plate", plate.value}, {"pin", KernelAdapter::MakeCylinder(5.0, 30.0).value}};
    Study s = NewStudy(StudyKind::Stress, 3.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(parts[0].shape, &Vec3::x, -20.0));
    Along(AddLoad(s, LoadKind::Force, 200.0, On("pin", FlatAt(parts[1].shape, &Vec3::z, 30.0))), {1, 0, 0});
    double glued = 0.0;
    for (const auto kind : {ContactKind::Glued, ContactKind::Sliding, ContactKind::Touching}) {
        s.contact = kind;
        s.friction = 0.2;
        const auto r = RunStudy(PartsRequest(s, parts));
        ASSERT_TRUE(r) << TitleOf(kind) << ": " << r.error;
        EXPECT_NEAR(r.value.reactions[0].force.x, -200.0, 1.0) << TitleOf(kind);
        ASSERT_EQ(r.value.contacts.size(), 1U);
        EXPECT_NEAR(std::abs(r.value.contacts[0].force.x), 200.0, 1.0) << TitleOf(kind);
        const double moved = Highest(r.value, Quantity::DisplacementX);
        glued = kind == ContactKind::Glued ? moved : glued;
        EXPECT_GE(moved, 0.999 * glued) << TitleOf(kind);
        EXPECT_LT(moved, 4.0 * glued) << TitleOf(kind);
    }
}

// --- Large movements and yielding ---

TEST_F(SolveTest, AThinBeamBendsFarAsTheExactSolutionSays) {
    const Shape beam = KernelAdapter::MakeBox(100.0, 10.0, 2.0).value;
    Study s = NewStudy(StudyKind::Stress, 4.0);
    s.material.poisson = 0.0; // As a beam, not as a wide plate
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    const double stiffness = 200000.0 * 10.0 * 8.0 / 12.0;
    Along(AddLoad(s, LoadKind::Force, stiffness / 1.0e4, FlatAt(beam, &Vec3::x, 100.0)), {0, 0, 1});
    SOLVE(smallBending, beam, s);
    EXPECT_NEAR(Highest(smallBending.value, Quantity::DisplacementZ), 100.0 / 3.0, 0.7);
    s.largeMovement = true;
    SOLVE(large, beam, s);
    // The bending of a beam whose load times its length squared is as large as its stiffness
    EXPECT_NEAR(Highest(large.value, Quantity::DisplacementZ), 30.17, 0.5);
    // The middle of the end comes back by 5.64 mm, and its upper edge leans back by 1 mm times sin(26.4 degrees).
    EXPECT_NEAR(-Lowest(large.value, Quantity::DisplacementX), 5.64 + 0.445, 0.1);
    EXPECT_EQ(large.value.steps.size(), 1U);
}

TEST_F(SolveTest, ABarThatYieldsStaysLonger) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 6.0);
    s.yields = true;
    s.material.breakMPa = 400.0;
    s.material.breakStretch = 0.2;
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::x, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::y, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Force, -30000.0, FlatAt(bar, &Vec3::x, 100.0)); // 300 MPa
    SOLVE(r, bar, s);
    ASSERT_EQ(r.value.steps.size(), 2U);
    const double kept = std::log(1.1) * 50.0 / (400.0 * 1.1 - 250.0);
    EXPECT_NEAR(Highest(r.value, Quantity::Stretch), 100.0 * kept, 0.05);
    EXPECT_NEAR(Highest(r.value, Quantity::DisplacementX), 100.0 * kept + 0.15, 0.02);
    EXPECT_NEAR(Highest(r.value, Quantity::DisplacementX, 1), 100.0 * kept, 0.02);
    EXPECT_NEAR(Highest(r.value, Quantity::VonMises, 1), 0.0, 1.0);
    EXPECT_TRUE(r.value.warnings.empty());

    s.loads[0].magnitude = -20000.0; // Below the strength nothing stays.
    SOLVE(less, bar, s);
    EXPECT_NEAR(Highest(less.value, Quantity::Stretch), 0.0, 1.0e-9);
    EXPECT_NEAR(Highest(less.value, Quantity::DisplacementX, 1), 0.0, 1.0e-4);
}

} // namespace
