#include "sketch_model_fixture.hpp"

#include <algorithm>

namespace spark3d::tests {
namespace {

using kernel::FaceSurfaceType;

/// A block of 40 x 40 x 10 with a hole of radius 5.
class DeleteFacesTest : public SketchModelTest {
protected:
    void SetUp() override {
        auto f = Extrude(Sketch(Drawing().Rect({0, 0}, {40, 40}).Circle({20, 20}, 5.0)), ExtrudeExtent::Distance);
        f.parameters["distance"] = 10.0;
        block = session.GetFeature(Add(f))->outputBodyId;
    }

    std::string FaceId(FaceSurfaceType type) const {
        const auto faces = session.ListFaces(block);
        const auto it = std::find_if(faces.begin(), faces.end(), [&](const auto& f) {
            return f.info.surfaceType == type && (type != FaceSurfaceType::Plane || std::abs(f.info.normal.x) > 0.9);
        });
        return it == faces.end() ? std::string() : it->id;
    }

    double Volume() const { return kernel::KernelAdapter::ComputeVolume(session.GetBodyShape(block).value).value; }

    std::string block;
};

TEST_F(DeleteFacesTest, TheSideOfABlockIsRefusedWithAReason) {
    const auto steps = session.ExportState().features.size();
    const double volume = Volume();
    const auto result = session.DeleteFacesAndHeal(block, {FaceId(FaceSurfaceType::Plane)});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("cannot close"), std::string::npos) << result.error;
    EXPECT_EQ(session.ExportState().features.size(), steps);
    EXPECT_NEAR(Volume(), volume, 1.0e-6);
}

TEST_F(DeleteFacesTest, NothingIsDeletedWhenOneOfTheFacesHasToStay) {
    const std::string wall = FaceId(FaceSurfaceType::Cylinder);
    EXPECT_FALSE(session.DeleteFacesAndHeal(block, {wall, FaceId(FaceSurfaceType::Plane)}).ok);
    EXPECT_EQ(FaceId(FaceSurfaceType::Cylinder), wall);
    EXPECT_TRUE(session.DeleteFacesAndHeal(block, {wall}).ok);
    EXPECT_NEAR(Volume(), 16000.0, 1.0e-6);
}

TEST_F(DeleteFacesTest, ThePreviewSaysItToo) {
    FeatureNode step;
    step.type = FeatureType::DeleteFaces;
    step.targetBodyId = block;
    step.targetFaceIds = {FaceId(FaceSurfaceType::Plane)};
    EXPECT_FALSE(session.PreviewFeature(step));
    step.targetFaceIds = {FaceId(FaceSurfaceType::Cylinder)};
    EXPECT_TRUE(session.PreviewFeature(step));
}

TEST_F(DeleteFacesTest, AChangedStepIsCheckedAgain) {
    const std::string side = FaceId(FaceSurfaceType::Plane);
    ASSERT_TRUE(session.DeleteFacesAndHeal(block, {FaceId(FaceSurfaceType::Cylinder)}).ok);
    auto step = session.ExportState().features.back();
    step.targetFaceIds = {side};
    EXPECT_FALSE(session.UpdateFeature(step).ok);
    EXPECT_NEAR(Volume(), 16000.0, 1.0e-6);
}

TEST_F(DeleteFacesTest, AnOlderDocumentWithAUselessStepStillOpens) {
    const double volume = Volume();
    auto state = session.ExportState();
    FeatureNode step;
    step.id = "useless";
    step.name = "Delete Face";
    step.type = FeatureType::DeleteFaces;
    step.targetBodyId = block;
    step.targetFaceIds = {FaceId(FaceSurfaceType::Plane)};
    state.features.push_back(step);
    state.finished.reset(); // Every step is worked out again.
    const auto opened = session.LoadState(state);
    ASSERT_TRUE(opened.ok) << opened.error;
    EXPECT_NEAR(Volume(), volume, 1.0e-6);
    step.name = "Old step";
    const auto renamed = session.UpdateFeature(step);
    EXPECT_TRUE(renamed.ok) << renamed.error;
    EXPECT_TRUE(session.Rebuild().ok);
}

} // namespace
} // namespace spark3d::tests
