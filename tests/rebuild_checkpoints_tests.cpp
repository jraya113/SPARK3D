#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;

/// Rebuilds start at the first feature that changed. Every test compares that with a rebuild from the beginning.
class RebuildCheckpointsTest : public ::testing::Test {
protected:
    static FeatureNode Box(const std::string& id, double dx, double dy, double dz) {
        FeatureNode f;
        f.id = f.name = id;
        f.type = FeatureType::Box;
        f.outputBodyId = id + "_body";
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        return f;
    }

    static FeatureNode Pin(const std::string& id, double x) {
        FeatureNode f;
        f.id = f.name = id;
        f.type = FeatureType::Cylinder;
        f.outputBodyId = id + "_body";
        f.parameters = {{"radius", 2.0}, {"height", 30.0}};
        f.origin = {x, 10.0, -5.0};
        return f;
    }

    static FeatureNode Cut(const std::string& id, const std::string& tool) {
        FeatureNode f;
        f.id = f.name = id;
        f.type = FeatureType::Boolean;
        f.targetBodyId = "plate_body";
        f.toolBodyId = tool + "_body";
        f.booleanOp = BooleanOp::Cut;
        return f;
    }

    /// A plate with holes, and a block beside it that was there first.
    void SetUp() override {
        std::vector<FeatureNode> all{Box("block", 5.0, 5.0, 5.0), Box("plate", 200.0, 20.0, 10.0)};
        for (int i = 0; i < kHoles; ++i) {
            const std::string n = std::to_string(i);
            all.push_back(Pin("pin" + n, 10.0 + 10.0 * i));
            all.push_back(Cut("cut" + n, "pin" + n));
        }
        const auto added = session.AddFeatures(all);
        ASSERT_TRUE(added.ok) << added.error;
        Same("after the features were added");
    }

    static std::string TextOf(const DocumentSession& s) {
        std::string text;
        for (const auto& f : s.ListFeatures()) {
            text += f.id + (f.suppressed ? " suppressed " : " ") + f.error + "\n";
        }
        for (const auto& body : s.ListBodies()) {
            text += body.id + " " + body.name + "\n";
            for (const auto& face : s.ListFaces(body.id)) {
                text += face.id + "|" + face.parentId + "|" + face.sourceFeatureId + "\n";
            }
            for (const auto& edge : s.ListEdges(body.id)) {
                text += edge.id + "|" + edge.parentId + "|" + edge.sourceFeatureId + "\n";
            }
            const auto shape = s.GetBodyShape(body.id);
            text += shape ? KernelAdapter::SerializeBrep(shape.value).value : "no shape";
        }
        return text;
    }

    /// Checks that a rebuild from the beginning gives the same faces, IDs and errors.
    void Same(const std::string& when) {
        const auto copy = session.Copy();
        auto* whole = dynamic_cast<DocumentSession*>(copy.get());
        ASSERT_NE(whole, nullptr);
        ASSERT_TRUE(whole->Rebuild().ok);
        EXPECT_EQ(TextOf(session), TextOf(*whole)) << when;
    }

    void Set(const std::string& id, const std::string& name, double value) {
        const auto result = session.SetParameter(id, name, value);
        ASSERT_TRUE(result.ok) << result.error;
        Same(id + "." + name);
    }

    const void* ShapeOf(const std::string& body) const {
        const auto shape = session.GetBodyShape(body);
        return shape ? shape.value.Impl().get() : nullptr;
    }

    static constexpr int kHoles = 18;
    DocumentSession session;
};

TEST_F(RebuildCheckpointsTest, EveryEditGivesTheSameAsAWholeRebuild) {
    for (const int i : {17, 17, 9, 3, 3, 0, 12}) {
        Set("pin" + std::to_string(i), "radius", 1.5 + 0.1 * i);
    }
    Set("block", "dx", 7.0);
    Set("plate", "dz", 12.0);
    Set("pin17", "radius", 2.5);
}

TEST_F(RebuildCheckpointsTest, WhatLiesBeforeTheChangeIsNotMadeAgain) {
    Set("pin17", "radius", 2.5);
    const void* block = ShapeOf("block_body");
    const void* pin = ShapeOf("pin3_body");
    const void* plate = ShapeOf("plate_body");
    Set("pin16", "radius", 2.2);
    EXPECT_EQ(ShapeOf("block_body"), block);
    EXPECT_EQ(ShapeOf("pin3_body"), pin);
    EXPECT_NE(ShapeOf("plate_body"), plate);

    ASSERT_TRUE(session.Rebuild().ok);
    EXPECT_NE(ShapeOf("block_body"), block) << "a rebuild on request makes everything anew";
}

TEST_F(RebuildCheckpointsTest, ReportsEveryFeatureAndBody) {
    Set("pin17", "radius", 2.5);
    const auto result = session.SetParameter("pin17", "radius", 2.6);
    EXPECT_EQ(result.affectedFeatureIds.size(), session.ListFeatures().size());
    EXPECT_EQ(result.affectedBodyIds.size(), session.ListBodies().size());
}

TEST_F(RebuildCheckpointsTest, UndoAndCommandsThatFailLeaveNothingBehind) {
    Set("pin8", "radius", 3.0);
    ASSERT_TRUE(session.Undo());
    Same("undo");
    Set("pin12", "radius", 2.4);
    EXPECT_FALSE(session.SetParameter("pin5", "radius", -1.0).ok);
    Same("a command that failed");
    Set("pin5", "radius", 2.8);
    ASSERT_TRUE(session.Undo());
    ASSERT_TRUE(session.Undo());
    ASSERT_TRUE(session.Redo());
    Same("redo");
    Set("pin14", "radius", 1.2);
}

TEST_F(RebuildCheckpointsTest, SuppressingMovingAndRemovingFeatures) {
    Set("pin10", "radius", 2.1);
    ASSERT_TRUE(session.SetSuppressed("cut4", true).ok);
    Same("suppressed");
    ASSERT_TRUE(session.SetSuppressed("cut4", false).ok);
    Same("back again");
    ASSERT_TRUE(session.RemoveFeature("cut7").ok);
    Same("removed");
    ASSERT_TRUE(session.SetSuppressed("pin11", true).ok); // Its cut goes along with it.
    Same("a tool suppressed");
    Set("pin15", "radius", 1.1);
}

TEST_F(RebuildCheckpointsTest, APatternFindsWhatItRepeats) {
    FeatureNode slot = Box("slot", 2.0, 2.0, 30.0);
    slot.origin = {3.0, 2.0, -5.0};
    ASSERT_TRUE(session.AddFeature(slot).ok);
    ASSERT_TRUE(session.AddFeature(Cut("cutSlot", "slot")).ok);
    FeatureNode pattern;
    pattern.id = pattern.name = "pattern";
    pattern.type = FeatureType::PatternRectangular;
    pattern.targetBodyId = "plate_body";
    pattern.referenceFeatureIds = {"cutSlot"};
    pattern.parameters = {{param::kCountX, 3.0}, {param::kSpacingX, 10.0}};
    const auto added = session.AddFeature(pattern);
    ASSERT_TRUE(added.ok) << added.error;
    Same("pattern added");
    Set("pattern", param::kCountX, 5.0);
    Set("pattern", param::kCountX, 4.0);
    Set("slot", "dx", 3.0);
    Set("pin2", "radius", 1.0);
}

TEST_F(RebuildCheckpointsTest, EditingAFeatureInPlace) {
    Set("pin9", "radius", 2.3);
    ASSERT_TRUE(session.BeginFeatureEdit("pin6").ok);
    session.EndFeatureEdit();
    Same("edit given up");
    ASSERT_TRUE(session.BeginFeatureEdit("cut6").ok);
    session.EndFeatureEdit();
    Set("pin6", "radius", 2.9);
}

TEST_F(RebuildCheckpointsTest, ACopyGoesItsOwnWay) {
    Set("pin9", "radius", 2.3);
    const std::string before = TextOf(session);
    const auto copy = session.Copy();
    ASSERT_TRUE(copy->SetParameter("pin12", "radius", 3.3).ok);
    EXPECT_EQ(TextOf(session), before);
    Set("pin13", "radius", 1.7);
}

} // namespace
