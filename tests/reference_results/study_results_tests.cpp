#include "reference_results.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::simulation;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::tests::ReferenceResults;

/// A bar of 120 x 30 x 8 mm with a hole in the middle
Shape Bar() {
    const auto hole = KernelAdapter::MakeCylinder(5.0, 20.0, {{60.0, 15.0, -5.0}, {0.0, 0.0, 1.0}});
    return KernelAdapter::Boolean(KernelAdapter::MakeBox(120.0, 30.0, 8.0).value, hole.value, BooleanOp::Cut).value;
}

/// The ID of the flat face at this place along X. In these tests an ID is the index as text.
std::vector<std::string> End(const Shape& shape, double x) {
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (std::abs(face.centroid.x - x) < 1.0e-6 && std::abs(face.normal.x) > 0.99) {
            return {std::to_string(face.index)};
        }
    }
    ADD_FAILURE() << "no face at " << x;
    return {};
}

class StudyResultsTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!SolverIsInstalled()) {
            GTEST_SKIP() << "CalculiX is not installed";
        }
        study.id = 1;
        study.name = "Study";
        study.bodyId = "body";
        study.material = {"Steel", 205000.0, 0.29, 7850.0, 250.0, 50.0, 12.0e-6};
        study.elementSize = 4.0;
        Support fixed;
        fixed.id = 2;
        fixed.name = "Fixed";
        fixed.faceIds = End(shape, 0.0);
        study.supports = {fixed};
    }

    Load& AddLoad(LoadKind kind, double magnitude, std::vector<std::string> faces) {
        Load load;
        load.id = 10 + static_cast<int>(study.loads.size());
        load.name = "Load " + std::to_string(load.id);
        load.kind = kind;
        load.magnitude = magnitude;
        load.faceIds = std::move(faces);
        study.loads.push_back(load);
        return study.loads.back();
    }

    void AddForce(double newton, spark3d::kernel::Vec3 way) {
        Load& force = AddLoad(LoadKind::Force, newton, End(shape, 120.0));
        force.along = LoadDirection::Vector;
        force.direction = way;
    }

    [[nodiscard]] StudyResult Run() const {
        RunRequest request;
        request.study = study;
        request.shape = shape;
        for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
            request.faceIndices[std::to_string(face.index)] = face.index;
        }
        auto result = RunStudy(request);
        EXPECT_TRUE(result) << result.error;
        return std::move(result.value);
    }

    static double Most(const StudyResult& result, Quantity quantity) { return RangeOf(ValuesOf(result, 0, quantity)).high.value; }

    Shape shape = Bar();
    Study study;
};

TEST_F(StudyResultsTest, StressUnderAForce) {
    ReferenceResults saved("study_stress", ReferenceResults::kMeshed);
    AddForce(200.0, {0.0, 0.0, -1.0});
    const auto result = Run();
    ASSERT_EQ(result.steps.size(), 1U);
    saved.Check("mass", result.massKg);
    saved.Check("movement", Most(result, Quantity::Displacement));
    // One node of the mesh decides the highest stress, so only large changes show on another computer.
    saved.Check("stress", Most(result, Quantity::VonMises), 5.0);
    ASSERT_EQ(result.reactions.size(), 1U);
    saved.Check("force of the support", result.reactions[0].force.z);
}

TEST_F(StudyResultsTest, Vibration) {
    ReferenceResults saved("study_vibration", ReferenceResults::kMeshed);
    study.kind = StudyKind::Vibration;
    study.modes = 4;
    const auto result = Run();
    ASSERT_EQ(result.steps.size(), 4U);
    for (std::size_t i = 0; i < result.steps.size(); ++i) {
        saved.Check("frequency " + std::to_string(i + 1), result.steps[i].value);
    }
}

TEST_F(StudyResultsTest, Buckling) {
    ReferenceResults saved("study_buckling", ReferenceResults::kMeshed);
    study.kind = StudyKind::Buckling;
    study.modes = 1;
    AddForce(1000.0, {-1.0, 0.0, 0.0});
    const auto result = Run();
    ASSERT_EQ(result.steps.size(), 1U);
    saved.Check("factor of the loads", result.steps[0].value);
}

TEST_F(StudyResultsTest, HeatAndTheStressOfIt) {
    ReferenceResults saved("study_heat", ReferenceResults::kMeshed);
    study.kind = StudyKind::HeatStress;
    AddLoad(LoadKind::HeatFlow, 15.0, End(shape, 120.0));
    AddLoad(LoadKind::Temperature, 30.0, End(shape, 0.0));
    const auto result = Run();
    ASSERT_FALSE(result.steps.empty());
    saved.Check("temperature", Most(result, Quantity::Temperature));
    saved.Check("movement", Most(result, Quantity::Displacement));
}

} // namespace
