#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/presentation/presentation_engine.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

using spark3d::assembly::AssemblyEngine;
using spark3d::assembly::FastenerSpec;
using spark3d::assembly::FastenerStandard;
using spark3d::assembly::FastenerType;
using spark3d::assembly::JointType;
using spark3d::assembly::MateType;
using spark3d::assembly::Transform3D;
using spark3d::kernel::KernelAdapter;
using spark3d::presentation::BuildStep;
using spark3d::presentation::PresentationDocument;
using spark3d::presentation::PresentationEngine;
using spark3d::presentation::StepPartState;

namespace {

TEST(V040AssemblyTest, XcafInstancingReusesPrototypeAndExtractsBom) {
    FastenerSpec spec;
    spec.standard = FastenerStandard::ISO;
    spec.type = FastenerType::HexBolt;
    spec.nominalDiameterMm = 8.0;
    spec.lengthMm = 25.0;

    auto boltRes = AssemblyEngine::GenerateFastener(spec);
    ASSERT_TRUE(boltRes.ok) << boltRes.error;
    ASSERT_TRUE(KernelAdapter::Validate(boltRes.value).isValid);

    AssemblyEngine asmEngine;
    auto reg = asmEngine.RegisterPrototype("ISO-M8x25", "M8 Hex Bolt", boltRes.value, "Steel", 7850.0);
    ASSERT_TRUE(reg.ok) << reg.error;

    constexpr int kCount = 50;
    for (int i = 0; i < kCount; ++i) {
        Transform3D tf;
        tf.translation = {static_cast<double>(i) * 20.0, 0.0, 0.0};
        auto place = asmEngine.PlaceInstance("bolt_" + std::to_string(i), "ISO-M8x25", tf, (i == 0), "Fasteners");
        ASSERT_TRUE(place.ok) << place.error;
    }

    EXPECT_EQ(asmEngine.PrototypeCount(), 1U);
    EXPECT_EQ(asmEngine.InstanceCount(), static_cast<std::size_t>(kCount));
    EXPECT_TRUE(asmEngine.VerifySharedXcafPrototype("ISO-M8x25"));

    // Check transform accuracy on instance #49 (translated +980 mm in X).
    auto baseBox = KernelAdapter::ComputeBoundingBox(boltRes.value);
    auto lastShapeRes = asmEngine.GetTransformedInstanceShape("bolt_49");
    ASSERT_TRUE(lastShapeRes.ok) << lastShapeRes.error;
    auto lastBox = KernelAdapter::ComputeBoundingBox(lastShapeRes.value);
    ASSERT_TRUE(baseBox.ok && lastBox.ok);
    EXPECT_NEAR(lastBox.value.min.x - baseBox.value.min.x, 980.0, 1.0e-3);
    EXPECT_NEAR(lastBox.value.max.x - baseBox.value.max.x, 980.0, 1.0e-3);
    EXPECT_NEAR(lastBox.value.min.y - baseBox.value.min.y, 0.0, 1.0e-3);
    EXPECT_NEAR(lastBox.value.min.z - baseBox.value.min.z, 0.0, 1.0e-3);

    // Structured BOM extraction.
    const auto bom = asmEngine.ExtractBom();
    ASSERT_EQ(bom.size(), 1U);
    EXPECT_EQ(bom[0].partNumber, "ISO-M8x25");
    EXPECT_EQ(bom[0].material, "Steel");
    EXPECT_EQ(bom[0].quantity, kCount);
    EXPECT_GT(bom[0].unitMassKg, 0.0);
    EXPECT_NEAR(bom[0].totalMassKg, bom[0].unitMassKg * kCount, 1.0e-9);
}

TEST(V040AssemblyTest, JointsMatesDofSolverAndAlign) {
    auto box = KernelAdapter::MakeBox(20.0, 20.0, 20.0);
    ASSERT_TRUE(box.ok);

    // Rigid joint: 0 remaining DOF.
    {
        AssemblyEngine eng;
        ASSERT_TRUE(eng.RegisterPrototype("P1", "Base", box.value).ok);
        ASSERT_TRUE(eng.RegisterPrototype("P2", "Bracket", box.value).ok);
        ASSERT_TRUE(eng.PlaceInstance("base", "P1", {}, true).ok);
        Transform3D offset;
        offset.translation = {50.0, 25.0, 10.0};
        ASSERT_TRUE(eng.PlaceInstance("bracket", "P2", offset, false).ok);

        eng.AddJoint("j_rigid", JointType::Rigid, "base", "bracket",
                     {{10.0, 10.0, 20.0}, {0.0, 0.0, 1.0}},
                     {{10.0, 10.0, 0.0}, {0.0, 0.0, 1.0}});
        EXPECT_EQ(eng.ComputeRemainingDof(), 0);
        auto res = eng.SolveConstraints();
        EXPECT_TRUE(res.ok) << res.message;
        EXPECT_EQ(res.totalRemainingDof, 0);
        EXPECT_EQ(res.constrainedPairs, 1);

        auto tf = eng.GetInstanceTransform("bracket");
        ASSERT_TRUE(tf.has_value());
        EXPECT_NEAR(tf->translation.x, 0.0, 1.0e-3);
        EXPECT_NEAR(tf->translation.y, 0.0, 1.0e-3);
        EXPECT_NEAR(tf->translation.z, 20.0, 1.0e-3);
    }

    // Rotational (revolute) joint: 1 remaining DOF.
    {
        AssemblyEngine eng;
        ASSERT_TRUE(eng.RegisterPrototype("P1", "Base", box.value).ok);
        ASSERT_TRUE(eng.RegisterPrototype("P2", "Arm", box.value).ok);
        ASSERT_TRUE(eng.PlaceInstance("base", "P1", {}, true).ok);
        ASSERT_TRUE(eng.PlaceInstance("arm", "P2", {{30.0, 0.0, 0.0}, {}}, false).ok);
        eng.AddJoint("j_rev", JointType::Rotational, "base", "arm",
                     {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}},
                     {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}});
        EXPECT_EQ(eng.ComputeRemainingDof(), 1);
        auto res = eng.SolveConstraints();
        EXPECT_TRUE(res.ok);
        EXPECT_EQ(res.totalRemainingDof, 1);
    }

    // Slider (1 DOF) and Cylindrical (2 DOF) joints.
    {
        AssemblyEngine eng;
        ASSERT_TRUE(eng.RegisterPrototype("P1", "Rail", box.value).ok);
        ASSERT_TRUE(eng.PlaceInstance("rail", "P1", {}, true).ok);
        ASSERT_TRUE(eng.PlaceInstance("car1", "P1", {}, false).ok);
        ASSERT_TRUE(eng.PlaceInstance("pin2", "P1", {}, false).ok);
        eng.AddJoint("j_slider", JointType::Slider, "rail", "car1");
        eng.AddJoint("j_cyl", JointType::Cylindrical, "rail", "pin2");
        EXPECT_EQ(eng.ComputeRemainingDof(), 3); // 1 + 2
    }

    // Mates & Shapr3D-style Align.
    {
        AssemblyEngine eng;
        ASSERT_TRUE(eng.RegisterPrototype("P1", "Block", box.value).ok);
        ASSERT_TRUE(eng.PlaceInstance("a", "P1", {}, true).ok);
        ASSERT_TRUE(eng.PlaceInstance("b", "P1", {{40.0, 0.0, 0.0}, {}}, false).ok);
        eng.AddMate("m_flush", MateType::Flush, "a", "b",
                    {{0.0, 0.0, 20.0}, {0.0, 0.0, 1.0}},
                    {{0.0, 0.0, 20.0}, {0.0, 0.0, 1.0}}, 0.0);
        eng.AddMate("m_angle", MateType::Angle, "a", "b",
                    {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}},
                    {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}, 15.0);
        EXPECT_LT(eng.ComputeRemainingDof(), 6);

        auto alignRes = eng.AlignFaceToFace("b",
                                            {10.0, 10.0, 0.0}, {0.0, 0.0, -1.0},
                                            {10.0, 10.0, 20.0}, {0.0, 0.0, 1.0}, true);
        EXPECT_TRUE(alignRes.ok) << alignRes.error;
    }
}

TEST(V040AssemblyTest, BRepExtremaFlagsCollisionAndPassesOneMmClearance) {
    auto box = KernelAdapter::MakeBox(20.0, 20.0, 20.0);
    ASSERT_TRUE(box.ok);

    // Case 1: intentional overlap (5 mm penetration in X).
    {
        AssemblyEngine eng;
        ASSERT_TRUE(eng.RegisterPrototype("BLK", "Block", box.value).ok);
        ASSERT_TRUE(eng.PlaceInstance("a", "BLK", {{0.0, 0.0, 0.0}, {}}, true).ok);
        ASSERT_TRUE(eng.PlaceInstance("b", "BLK", {{15.0, 0.0, 0.0}, {}}, false).ok);

        auto rep = eng.CheckClearance("a", "b", 0.5);
        ASSERT_TRUE(rep.ok) << rep.error;
        EXPECT_TRUE(rep.value.hasCollision);
        EXPECT_NEAR(rep.value.minDistanceMm, 0.0, 1.0e-4);
    }

    // Case 2: exact 1.0 mm clearance gap (X: [0,20] vs [21,41]).
    {
        AssemblyEngine eng;
        ASSERT_TRUE(eng.RegisterPrototype("BLK", "Block", box.value).ok);
        ASSERT_TRUE(eng.PlaceInstance("a", "BLK", {{0.0, 0.0, 0.0}, {}}, true).ok);
        ASSERT_TRUE(eng.PlaceInstance("b", "BLK", {{21.0, 0.0, 0.0}, {}}, false).ok);

        auto rep = eng.CheckClearance("a", "b", 0.5);
        ASSERT_TRUE(rep.ok) << rep.error;
        EXPECT_FALSE(rep.value.hasCollision);
        EXPECT_NEAR(rep.value.minDistanceMm, 1.0, 1.0e-3);

        // Dynamic sweep moving -5 mm in X must flag collision.
        auto sweepHits = eng.CheckDynamicSweep("b", {-5.0, 0.0, 0.0}, 10, 0.1);
        EXPECT_FALSE(sweepHits.empty());
    }
}

TEST(V040AssemblyTest, FastenerFamilyAndPresentationSync) {
    const std::vector<std::pair<FastenerStandard, FastenerType>> variants = {
        {FastenerStandard::ISO, FastenerType::HexBolt},
        {FastenerStandard::ANSI, FastenerType::HexBolt},
        {FastenerStandard::ISO, FastenerType::SocketHeadCapScrew},
        {FastenerStandard::ISO, FastenerType::HexNut},
        {FastenerStandard::ISO, FastenerType::FlatWasher},
    };

    AssemblyEngine eng;
    int idx = 0;
    for (const auto& [stdType, fType] : variants) {
        FastenerSpec spec{stdType, fType, 10.0, 30.0};
        auto shapeRes = AssemblyEngine::GenerateFastener(spec);
        ASSERT_TRUE(shapeRes.ok) << shapeRes.error;
        EXPECT_TRUE(KernelAdapter::Validate(shapeRes.value).isValid);

        const std::string pn = "FAST-" + std::to_string(idx);
        ASSERT_TRUE(eng.RegisterPrototype(pn, pn, shapeRes.value, "Stainless", 8000.0).ok);
        ASSERT_TRUE(eng.PlaceInstance("inst_" + std::to_string(idx), pn,
                                      {{static_cast<double>(idx) * 25.0, 0.0, 0.0}, {}}, false).ok);
        ++idx;
    }

    // Wire XCAF assembly instances into /core/presentation.
    PresentationDocument doc;
    BuildStep step;
    step.id = "step_1";
    step.orderIndex = 1;
    step.title = "Install fasteners";
    StepPartState validRef;
    validRef.partId = "inst_2";
    StepPartState staleRef;
    staleRef.partId = "inst_deleted";
    step.partStates.push_back(validRef);
    step.partStates.push_back(staleRef);
    PresentationEngine::AddOrUpdateStep(doc, step);

    const auto stale = PresentationEngine::SyncFromAssemblyInstances(
        doc, eng.ListInstances(), eng.ExtractBom());
    EXPECT_EQ(doc.partCatalog.size(), variants.size());
    ASSERT_EQ(stale.size(), 1U);
    EXPECT_EQ(stale[0], "step_1");
    ASSERT_EQ(doc.steps[0].partStates[0].transformPath.size(), 1U);
    EXPECT_NEAR(doc.steps[0].partStates[0].transformPath[0].translation.x, 50.0, 1.0e-3);
}

} // namespace
