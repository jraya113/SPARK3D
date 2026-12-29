// Studies whose exact answers are known, from the CAD body to the result. Prints a table of how far
// off each one is. Nothing here is skipped: without CalculiX, the tests fail.
#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "study_fixture.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace spark3d::tests;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::Axis3;
using spark3d::kernel::BooleanOp;

struct Row {
    std::string name;
    double found = 0.0;
    double exact = 0.0;
    std::string unit;
    double allowed = 0.0; // Percent
};

std::vector<Row>& Table() {
    static std::vector<Row> rows;
    return rows;
}

double ErrorOf(const Row& row) {
    return 100.0 * (row.found - row.exact) / row.exact;
}

/// Adds a line to the table and checks it.
void Compare(std::string name, double found, double exact, std::string unit, double allowedPercent) {
    Table().push_back({std::move(name), found, exact, std::move(unit), allowedPercent});
    EXPECT_LE(std::abs(ErrorOf(Table().back())), allowedPercent) << Table().back().name << ": " << found << " instead of " << exact;
}

class PrintTable : public ::testing::Environment {
public:
    void TearDown() override {
        if (Table().empty()) {
            return;
        }
        std::printf("\n%-52s %12s %12s %-5s %9s %9s\n", "Benchmark", "SPARK3D", "Exact", "Unit", "Error", "Allowed");
        for (const auto& row : Table()) {
            std::printf("%-52s %12.5g %12.5g %-5s %+8.2f%% %8.1f%%\n", row.name.c_str(), row.found, row.exact, row.unit.c_str(), ErrorOf(row), row.allowed);
        }
        std::printf("\n");
        std::fflush(stdout);
    }
};

class Benchmark : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_TRUE(SolverIsInstalled()) << "CalculiX is not installed. scripts/setup_tools installs it"; }
};

#define SOLVE(name, shape, study)                      \
    const auto name = RunStudy(Request(shape, study)); \
    ASSERT_TRUE(name) << name.error

constexpr double kYoung = 200000.0;  // MPa, of TestSteel
constexpr double kDensity = 8.0e-9;  // t/mm3

/// Bending of a slender beam, without shear.
double EndLoad(double force, double length, double inertia) {
    return force * length * length * length / (3.0 * kYoung * inertia);
}

TEST_F(Benchmark, CantileverWithALoadAtItsEnd) {
    constexpr double kLength = 200.0;
    constexpr double kSide = 10.0;
    constexpr double kForce = 100.0;
    const double inertia = std::pow(kSide, 4) / 12.0;
    const Shape beam = KernelAdapter::MakeBox(kLength, kSide, kSide).value;
    Study s = NewStudy(StudyKind::Stress, 4.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Force, kForce, FlatAt(beam, &Vec3::x, kLength)), {0, 0, -1});
    SOLVE(r, beam, s);
    Compare("Cantilever, end load: deflection F L^3 / 3 E I", -RangeOf(ValuesOf(r.value, 0, Quantity::DisplacementZ)).low.value,
            EndLoad(kForce, kLength, inertia), "mm", 1.0);
    // Near the clamped end, where the corner of the support no longer disturbs it.
    const double x = 2.0 * kSide;
    const double stress = MeanNear(r.value, Quantity::MaxPrincipal, [x](const Vec3& p) { return std::abs(p.x - x) < 2.5 && p.z > kSide - 0.01; });
    Compare("Cantilever, end load: bending stress M c / I", stress, kForce * (kLength - x) * 0.5 * kSide / inertia, "MPa", 2.0);
}

/// Shows that density and gravity have matching units: only tonnes, millimeters and seconds give this.
TEST_F(Benchmark, CantileverThatHangsUnderItsWeight) {
    constexpr double kLength = 400.0;
    const Shape beam = KernelAdapter::MakeBox(kLength, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    Along(AddLoad(s, LoadKind::Gravity, 9.81), {0, 0, -1});
    SOLVE(r, beam, s);
    const double weight = kDensity * 100.0 * 9810.0; // N/mm
    Compare("Cantilever, own weight: deflection w L^4 / 8 E I", -RangeOf(ValuesOf(r.value, 0, Quantity::DisplacementZ)).low.value,
            weight * std::pow(kLength, 4) / (8.0 * kYoung * 1.0e4 / 12.0), "mm", 1.0);
    ASSERT_EQ(r.value.reactions.size(), 1U);
    Compare("Cantilever, own weight: reaction m g", r.value.reactions[0].force.z, weight * kLength, "N", 0.1);
}

/// A quarter of a plate of 200 x 400 x 4 mm with a hole of 20 mm, pulled along Y.
double StressConcentration(double sizeAtHole, double thickness) {
    const Shape plate = KernelAdapter::MakeBox(100.0, 200.0, thickness).value;
    const Shape hole = KernelAdapter::MakeCylinder(10.0, 3.0 * thickness, Axis3{{0, 0, -thickness}, {0, 0, 1}}).value;
    const auto quarter = KernelAdapter::Boolean(plate, hole, BooleanOp::Cut);
    EXPECT_TRUE(quarter) << quarter.error;
    Study s = NewStudy(StudyKind::Stress, 12.0);
    const auto& shape = quarter.value;
    AddSupport(s, SupportKind::Frictionless, FlatAt(shape, &Vec3::x, 0.0)); // The planes of symmetry
    AddSupport(s, SupportKind::Frictionless, FlatAt(shape, &Vec3::y, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(shape, &Vec3::z, 0.0));
    Along(AddLoad(s, LoadKind::Force, 100.0 * 100.0 * thickness, FlatAt(shape, &Vec3::y, 200.0)), {0, 1, 0});
    s.localSizes.push_back({90, Round(shape), sizeAtHole});
    const auto r = RunStudy(Request(shape, s));
    EXPECT_TRUE(r) << r.error;
    return r ? MeanNear(r.value, Quantity::MaxPrincipal, [](const Vec3& p) { return std::abs(p.x - 10.0) < 1.0e-6 && std::abs(p.y) < 1.0e-6; }) / 100.0
             : 0.0;
}

TEST_F(Benchmark, PlateWithAHole) {
    // Kirsch gives 3 for a plate without end. For one of 200 mm with a hole of 20 mm, the fit to
    // Howland's results in Peterson's Stress Concentration Factors is, with the stress far away:
    constexpr double kShare = 1.0 - 20.0 / 200.0;
    const double exact = (2.0 + 0.284 * kShare - 0.6 * kShare * kShare + 1.32 * kShare * kShare * kShare) / kShare;
    const double coarse = StressConcentration(5.0, 4.0);
    const double fine = StressConcentration(1.0, 4.0);
    Compare("Plate with a hole: Kt, elements of 5 mm at the hole", coarse, exact, "", 10.0);
    Compare("Plate with a hole: Kt, elements of 1 mm at the hole", fine, exact, "", 2.0);
    EXPECT_LT(std::abs(fine - exact), std::abs(coarse - exact)) << "smaller elements must come closer";
}

TEST_F(Benchmark, FrequenciesOfACantilever) {
    constexpr double kLength = 400.0;
    constexpr double kThickness = 8.0;
    const Shape beam = KernelAdapter::MakeBox(kLength, 20.0, kThickness).value;
    Study s = NewStudy(StudyKind::Vibration, 6.0);
    s.modes = 8;
    AddSupport(s, SupportKind::Fixed, FlatAt(beam, &Vec3::x, 0.0));
    SOLVE(r, beam, s);
    std::vector<double> bending; // Up and down, not sideways and not twisting
    for (std::size_t i = 0; i < r.value.steps.size(); ++i) {
        double up = 0.0;
        double sideways = 0.0;
        double middle = 0.0;
        int count = 0;
        for (std::size_t n = 0; n < r.value.mesh.nodes.size(); ++n) {
            const auto& u = r.value.steps[i].displacement[n];
            up += u.z * u.z;
            sideways += u.y * u.y + u.x * u.x;
            if (r.value.mesh.nodes[n].x > kLength - 0.01) {
                middle += u.z;
                ++count;
            }
        }
        ASSERT_GT(count, 0);
        const double tip = std::abs(middle / count);
        const double usual = std::sqrt(up / static_cast<double>(r.value.mesh.nodes.size()));
        if (up > 4.0 * sideways && tip > 0.5 * usual) {
            bending.push_back(r.value.steps[i].value);
        }
    }
    ASSERT_GE(bending.size(), 3U);
    constexpr std::array kRoots{1.875104, 4.694091, 7.854757}; // Of cos(x) cosh(x) = -1
    for (std::size_t i = 0; i < kRoots.size(); ++i) {
        // sqrt(E I / (rho A)) of a flat bar is t sqrt(E / 12 rho)
        const double exact = kRoots[i] * kRoots[i] / (2.0 * kPi * kLength * kLength) * kThickness * std::sqrt(kYoung / (12.0 * kDensity));
        Compare("Cantilever: bending frequency " + std::to_string(i + 1), bending[i], exact, "Hz", 1.5);
    }
}

TEST_F(Benchmark, HeatThroughABar) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Heat, 5.0);
    AddLoad(s, LoadKind::Temperature, 120.0, FlatAt(bar, &Vec3::x, 0.0));
    AddLoad(s, LoadKind::Temperature, 20.0, FlatAt(bar, &Vec3::x, 100.0));
    SOLVE(r, bar, s);
    const auto at = [&r](double x) { return MeanNear(r.value, Quantity::Temperature, [x](const Vec3& p) { return std::abs(p.x - x) < 3.0; }); };
    const auto placeOf = [&r](double x) {
        double sum = 0.0;
        int count = 0;
        for (const auto& p : r.value.mesh.nodes) {
            if (std::abs(p.x - x) < 3.0) {
                sum += p.x;
                ++count;
            }
        }
        return sum / count;
    };
    Compare("Bar between 120 and 20 C: temperature at a quarter", at(25.0), 120.0 - placeOf(25.0), "C", 0.1);
    Compare("Bar between 120 and 20 C: heat flux k dT / L", Highest(r.value, Quantity::HeatFlux), 50.0 * 100.0 / 0.1, "W/m2", 0.5);
}

TEST_F(Benchmark, AWarmBarBetweenWalls) {
    const Shape bar = KernelAdapter::MakeBox(100.0, 10.0, 10.0).value;
    Study s = NewStudy(StudyKind::Stress, 5.0);
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::x, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::x, 100.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::y, 0.0));
    AddSupport(s, SupportKind::Frictionless, FlatAt(bar, &Vec3::z, 0.0));
    AddLoad(s, LoadKind::Warming, 50.0);
    SOLVE(r, bar, s);
    Compare("Warm bar between walls: stress E a dT", Highest(r.value, Quantity::VonMises), kYoung * 1.2e-5 * 50.0, "MPa", 0.1);
}

/// The study of a document finds its faces again after the part gets longer.
TEST_F(Benchmark, AStudyFollowsItsPart) {
    DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dx", 150.0}, {"dy", 10.0}, {"dz", 10.0}};
    const auto made = session.AddFeature(box);
    ASSERT_TRUE(made.ok) << made.error;
    const std::string feature = session.ListFeatures().front().id;
    const std::string body = session.GetFeature(feature)->outputBodyId;
    const auto faceAt = [&](double x) {
        for (const auto& face : session.ListFaces(body)) {
            if (std::abs(face.info.centroid.x - x) < 1.0e-6 && std::abs(face.info.normal.x) > 0.99) {
                return face.id;
            }
        }
        return std::string();
    };
    Study s = NewStudy(StudyKind::Stress, 4.0);
    s.bodyId = body;
    AddSupport(s, SupportKind::Fixed, {faceAt(0.0)});
    Along(AddLoad(s, LoadKind::Force, 100.0, {faceAt(150.0)}), {0, 0, -1});

    for (const double length : {150.0, 250.0}) {
        ASSERT_TRUE(session.SetParameter(feature, "dx", length).ok);
        RunRequest request;
        request.study = s; // As it was made for the first length
        request.shape = session.GetBodyShape(body).value;
        for (const auto& key : {s.supports[0].faceIds[0], s.loads[0].faceIds[0]}) {
            const auto index = session.ResolveFaceIndex(body, key);
            ASSERT_TRUE(index) << key << " is gone";
            request.faceIndices[key] = *index;
        }
        EXPECT_EQ(s.supports[0].faceIds[0], faceAt(0.0));
        EXPECT_EQ(s.loads[0].faceIds[0], faceAt(length)) << "the load is still at the end";
        const auto r = RunStudy(request);
        ASSERT_TRUE(r) << r.error;
        Compare("Part changed to " + std::to_string(static_cast<int>(length)) + " mm: deflection",
                -RangeOf(ValuesOf(r.value, 0, Quantity::DisplacementZ)).low.value, EndLoad(100.0, length, 1.0e4 / 12.0), "mm", 1.5);
    }
}

} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    ::testing::AddGlobalTestEnvironment(new PrintTable); // GoogleTest deletes it.
    return RUN_ALL_TESTS();
}
