#include "sketch_model_fixture.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/saved_feature.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::tests {

using namespace spark3d::document;

namespace {

class SavedFeatureTest : public SketchModelTest {
protected:
    /// A 40 x 40 x 10 plate with a round boss of 5 mm radius on top at (12, 12), rounded at its upper edge.
    void MakeBoss() {
        ASSERT_TRUE(session.SetGlobalParameters({{"BossHeight", "8"}}).ok);
        plate = Box(40, 40, 10);
        const auto top = FaceWhere(plate, [](const auto& f) { return f.normal.z > 0.9; });
        FeatureNode sketch;
        sketch.type = FeatureType::Sketch;
        sketch.name = "Boss sketch";
        sketch.targetBodyId = plate;
        sketch.targetFaceId = top;
        sketch.sketch = std::make_shared<const SketchData>(Drawing().Circle({12, 12}, 5).Data());
        sketchId = Add(sketch);
        FeatureNode boss = Extrude(sketchId, ExtrudeExtent::Distance, plate);
        boss.parameters["distance"] = 8;
        boss.formulas["distance"] = "BossHeight";
        bossId = Add(boss);
        FeatureNode fillet;
        fillet.type = FeatureType::Fillet;
        fillet.targetBodyId = plate;
        fillet.parameters = {{"radius", 1.0}};
        for (const auto& edge : session.ListEdges(plate)) {
            if (edge.info.curveType == kernel::EdgeCurveType::Circle && edge.info.center.z > 17.0) {
                fillet.targetEdgeIds.push_back(edge.id);
            }
        }
        ASSERT_EQ(fillet.targetEdgeIds.size(), 1U);
        filletId = Add(fillet);
    }
    DocumentState File() {
        const auto file = SaveFeature(session, {"Boss", {bossId, filletId}, {"BossHeight"}}, {});
        EXPECT_TRUE(file) << file.error;
        return file.value;
    }
    OpenedFeature Saved() {
        const auto opened = OpenSavedFeature(File());
        EXPECT_TRUE(opened) << opened.error;
        return opened.value;
    }
    static std::string Face(ICommandSession& part, const std::string& body, const std::function<bool(const kernel::FaceInfo&)>& test) {
        for (const auto& f : part.ListFaces(body)) {
            if (test(f.info)) {
                return f.id;
            }
        }
        return {};
    }
    static std::string PlateIn(DocumentSession& part) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 20.0}};
        EXPECT_TRUE(part.AddFeature(f).ok);
        return part.ListFeatures().back().outputBodyId;
    }

    std::string plate, sketchId, bossId, filletId;
};

} // namespace

TEST_F(SavedFeatureTest, TheFileHasTheSketchesAndSizesButNotThePart) {
    MakeBoss();
    ASSERT_TRUE(session.SetRecord("properties", R"({"designer":"X"})").ok);
    const auto file = File();
    const auto saved = ReadSavedFeature(file);
    EXPECT_EQ(saved.name, "Boss");
    EXPECT_EQ(saved.featureIds, (std::vector<std::string>{sketchId, bossId, filletId}));
    EXPECT_EQ(saved.asked, std::vector<std::string>{"BossHeight"});
    EXPECT_FALSE(file.records.contains("properties"));
    EXPECT_TRUE(ReadSavedFeature(session.ExportState()).featureIds.empty()) << "the part itself stays an ordinary one";
}

TEST_F(SavedFeatureTest, AFeatureWithoutASketchIsRefused) {
    MakeBoss();
    EXPECT_FALSE(FeaturesToSave(session, {filletId}));
    EXPECT_FALSE(FeaturesToSave(session, {}));
}

TEST_F(SavedFeatureTest, ABossGoesOntoTheSideOfAnotherPart) {
    MakeBoss();
    const double boss = Volume(plate) - 16000.0;
    const auto file = Saved();
    DocumentSession part;
    const auto body = PlateIn(part);
    const double before = part.GetBodyVolume(body).value;
    const auto side = Face(part, body, [](const auto& f) { return f.normal.x > 0.9; });
    const auto steps = part.ListFeatures().size();
    EXPECT_TRUE(file.changesABody);
    const auto preview = PreviewSavedFeature(part, file, {body, side, {}, {100, 30, 10}, 30.0}, {});
    ASSERT_TRUE(preview) << preview.error;
    EXPECT_EQ(preview.value.bodies.size(), 1U);
    EXPECT_EQ(part.ListFeatures().size(), steps) << "nothing changes yet";
    const auto placed = PlaceSavedFeature(part, file, {body, side, {}, {100, 30, 10}, 30.0}, {});
    ASSERT_TRUE(placed.ok) << placed.error;
    EXPECT_NEAR(part.GetBodyVolume(body).value - before, boss, 1e-3);
    const auto round = Face(part, body, [](const auto& f) { return f.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    ASSERT_FALSE(round.empty());
    for (const auto& f : part.ListFaces(body)) {
        if (f.id == round) {
            EXPECT_NEAR(f.info.centroid.y, 30.0, 1e-6);
            EXPECT_NEAR(f.info.centroid.z, 10.0, 1e-6);
        }
    }
    ASSERT_EQ(ReadBrowserNotes(part).folders.size(), 1U);
    EXPECT_EQ(ReadBrowserNotes(part).folders.front().name, "Boss");
    ASSERT_TRUE(part.Undo().ok);
    EXPECT_EQ(part.ListFeatures().size(), steps) << "one step takes it all back";
}

TEST_F(SavedFeatureTest, ItTakesNewSizesAndFollowsItsPart) {
    MakeBoss();
    const auto file = Saved();
    DocumentSession part;
    ASSERT_TRUE(part.SetGlobalParameters({{"BossHeight", "3"}}).ok);
    const auto body = PlateIn(part);
    const auto top = Face(part, body, [](const auto& f) { return f.normal.z > 0.9; });
    ASSERT_TRUE(PlaceSavedFeature(part, file, {body, top, {}, {50, 30, 20}, 0.0}, {{"BossHeight", "12"}}).ok);
    const auto highest = [&] {
        double z = 0.0;
        for (const auto& f : part.ListFaces(body)) {
            z = std::max(z, f.info.centroid.z);
        }
        return z;
    };
    EXPECT_NEAR(highest(), 32.0, 1e-6);
    const auto parameters = part.ListGlobalParameters();
    ASSERT_EQ(parameters.size(), 2U);
    EXPECT_EQ(parameters[1].name, "BossHeight_2") << "the name was taken";
    EXPECT_NEAR(parameters[0].value, 3.0, 1e-9);
    // Twice is fine too.
    const auto topNow = Face(part, body, [](const auto& f) { return f.normal.z > 0.9 && std::abs(f.centroid.z - 20.0) < 1e-6; });
    const auto again = PlaceSavedFeature(part, file, {body, topNow, {}, {20, 20, 20}, 0.0}, {});
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_EQ(part.ListGlobalParameters().size(), 3U);
    // The plate gets thicker, and the boss goes along.
    auto thicker = part.ListFeatures().front();
    thicker.parameters["dz"] = 25.0;
    ASSERT_TRUE(part.UpdateFeature(thicker).ok);
    EXPECT_NEAR(highest(), 37.0, 1e-6);
}

TEST_F(SavedFeatureTest, WhatThePartDoesNotHaveIsSaid) {
    MakeBoss();
    const auto file = Saved();
    DocumentSession part;
    const auto body = PlateIn(part);
    const auto before = part.ListFeatures().size();
    EXPECT_FALSE(PlaceSavedFeature(part, file, {body, {}, {}, {}, 0.0}, {}).ok) << "no place";
    EXPECT_FALSE(OpenSavedFeature(session.ExportState())) << "no saved feature";
    const auto top = Face(part, body, [](const auto& f) { return f.normal.z > 0.9; });
    EXPECT_FALSE(PlaceSavedFeature(part, file, {body, top, {}, {50, 30, 20}, 0.0}, {{"Nothing", "1"}}).ok);
    EXPECT_EQ(part.ListFeatures().size(), before);
}

} // namespace spark3d::tests
