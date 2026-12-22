#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <gtest/gtest.h>

#include <vtkActor.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

#include <string>
#include <vector>

using namespace spark3d;
using viewport::CaptureBodies;
using viewport::ModelScene;
using viewport::SelectionInfo;
using viewport::SelectionKind;
using viewport::StandardView;

namespace {

/// A scene in a window that never draws, so these tests need no graphics driver.
class ModelSceneTest : public ::testing::Test {
protected:
    ModelSceneTest() {
        window_->SetSize(800, 600);
        window_->AddRenderer(renderer_);
        AddBox("body_1", 0.0, 100.0);
    }

    void AddBox(const std::string& id, double x, double dx) {
        document::FeatureNode box;
        box.id = "feature_" + id;
        box.type = document::FeatureType::Box;
        box.outputBodyId = id;
        box.origin = {x, 0.0, 0.0};
        box.parameters = {{"dx", dx}, {"dy", 60.0}, {"dz", 40.0}};
        const auto res = session_.AddFeature(box);
        ASSERT_TRUE(res.ok) << res.error;
    }

    std::string TopFaceId(const std::string& bodyId) const {
        for (const auto& face : session_.ListFaces(bodyId)) {
            if (face.info.normal.z > 0.9) {
                return face.id;
            }
        }
        return {};
    }

    vtkNew<vtkGenericOpenGLRenderWindow> window_;
    vtkNew<vtkRenderer> renderer_;
    document::DocumentSession session_;
    ModelScene scene_{renderer_};
};

TEST_F(ModelSceneTest, ShowsDocumentBodiesAndFramesThem) {
    EXPECT_FALSE(scene_.HasCamera());
    const auto res = scene_.Sync(CaptureBodies(session_));

    EXPECT_EQ(res.rebuilt, 1);
    EXPECT_TRUE(scene_.HasCamera());
    vtkActor* actor = scene_.BodyActor("body_1");
    ASSERT_NE(actor, nullptr);
    EXPECT_TRUE(renderer_->HasViewProp(actor));
    const double* bounds = actor->GetBounds();
    EXPECT_NEAR(bounds[1] - bounds[0], 100.0, 1.0e-6);
    EXPECT_NEAR(bounds[3] - bounds[2], 60.0, 1.0e-6);
    EXPECT_NEAR(bounds[5] - bounds[4], 40.0, 1.0e-6);
    EXPECT_NEAR(scene_.Camera().focalPoint[0], 50.0, 1.0e-6);
}

TEST_F(ModelSceneTest, EditRebuildsOnlyTheChangedBody) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    vtkActor* first = scene_.BodyActor("body_1");
    const vtkSmartPointer<vtkActor> second = scene_.BodyActor("body_2");

    auto res = scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(res.rebuilt, 0);
    EXPECT_EQ(res.unchanged, 2);

    ASSERT_TRUE(session_.PushPullFace("body_2", TopFaceId("body_2"), 10.0).ok);
    res = scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(res.rebuilt, 1);
    EXPECT_EQ(res.unchanged, 1);
    EXPECT_EQ(scene_.BodyActor("body_1"), first);
    EXPECT_NE(scene_.BodyActor("body_2"), second);
    EXPECT_FALSE(renderer_->HasViewProp(second));
    EXPECT_NEAR(scene_.BodyActor("body_2")->GetBounds()[5], 50.0, 1.0e-6);
}

TEST_F(ModelSceneTest, RemovesBodiesThatLeftTheDocument) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    ASSERT_TRUE(session_.Undo().ok);

    const auto res = scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(res.removed, 1);
    EXPECT_EQ(scene_.BodyActor("body_2"), nullptr);
}

TEST_F(ModelSceneTest, MaterialSurvivesEditsAndCoversNewBodies) {
    scene_.Sync(CaptureBodies(session_));
    ASSERT_TRUE(scene_.ApplyAppearance("glass"));
    EXPECT_FALSE(scene_.ApplyAppearance("no_such_material"));

    ASSERT_TRUE(session_.PushPullFace("body_1", TopFaceId("body_1"), 5.0).ok);
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));

    for (const char* id : {"body_1", "body_2"}) {
        EXPECT_NEAR(scene_.BodyActor(id)->GetProperty()->GetOpacity(), 0.28, 1.0e-6) << id;
        EXPECT_EQ(scene_.BodyActor(id)->GetProperty()->GetInterpolation(), VTK_PBR) << id;
    }
    ASSERT_TRUE(scene_.ApplyAppearance("default"));
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetProperty()->GetOpacity(), 1.0, 1.0e-6);
}

TEST_F(ModelSceneTest, PicksTheFaceTheDocumentKnows) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);

    const SelectionInfo hit = scene_.Pick(400.0, 300.0);
    EXPECT_EQ(hit.kind, SelectionKind::Face);
    EXPECT_EQ(hit.bodyId, "body_1");
    EXPECT_EQ(hit.subId, TopFaceId("body_1"));

    EXPECT_EQ(scene_.Pick(2.0, 2.0).kind, SelectionKind::None);
}

TEST_F(ModelSceneTest, EdgesBehindAFaceAreNotPicked) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Isometric);
    // Three edges meet in the corner that is farthest from the eye.
    renderer_->SetWorldPoint(0.0, 60.0, 0.0, 1.0);
    renderer_->WorldToDisplay();
    const double* corner = renderer_->GetDisplayPoint();
    const double x = corner[0];
    const double y = corner[1];

    EXPECT_EQ(scene_.Pick(x, y).kind, SelectionKind::Face);
    scene_.SetDisplayMode(viewport::DisplayMode::Wireframe);
    EXPECT_EQ(scene_.Pick(x, y).kind, SelectionKind::Edge);
}

TEST_F(ModelSceneTest, FilterDecidesWhatAClickSelects) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    scene_.SetSelectionFilter(viewport::SelectionFilter::Bodies);
    EXPECT_EQ(scene_.Pick(400.0, 300.0).kind, SelectionKind::Body);
    scene_.SetSelectionFilter(viewport::SelectionFilter::Edges);
    EXPECT_EQ(scene_.Pick(400.0, 300.0).kind, SelectionKind::None);
    scene_.SetSelectionFilter(viewport::SelectionFilter::Faces);
    EXPECT_EQ(scene_.Pick(400.0, 300.0).kind, SelectionKind::Face);
}

TEST_F(ModelSceneTest, SecondToggleTakesAnItemOut) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    const SelectionInfo face = scene_.Pick(400.0, 300.0);
    SelectionInfo other = face;
    other.occtIndex = face.occtIndex == 0 ? 1 : 0;
    other.subId = "another face";
    EXPECT_TRUE(scene_.SetHover(face));
    EXPECT_FALSE(scene_.SetHover(face));
    scene_.ToggleSelection(face);
    scene_.ToggleSelection(other);
    ASSERT_EQ(scene_.SelectedItems().size(), 2u);
    EXPECT_EQ(scene_.Selection(), other);
    scene_.ToggleSelection(other);
    ASSERT_EQ(scene_.SelectedItems().size(), 1u);
    EXPECT_EQ(scene_.Selection(), face);
}

TEST_F(ModelSceneTest, PanKeepsTheModelUnderTheFinger) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    ASSERT_EQ(scene_.Pick(400.0, 300.0).kind, SelectionKind::Face);

    scene_.PanByPixels(390.0, 0.0);
    EXPECT_EQ(scene_.Pick(400.0 - 390.0, 300.0).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(400.0 + 390.0, 300.0).kind, SelectionKind::Face);
}

TEST_F(ModelSceneTest, ZoomKeepsThePointUnderTheFingers) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    // Find the right edge of the box along the middle row, then zoom in around it.
    double edge = 400.0;
    while (edge < 799.0 && scene_.Pick(edge, 300.0).kind != SelectionKind::None) {
        edge += 1.0;
    }
    ASSERT_LT(edge, 799.0);

    scene_.ZoomAt(edge, 300.0, 1.5);
    EXPECT_NE(scene_.Pick(edge - 25.0, 300.0).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(edge + 25.0, 300.0).kind, SelectionKind::None);
}

TEST_F(ModelSceneTest, SelectionFollowsAFaceAndIsDroppedWithItsBody) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    SelectionInfo sel;
    sel.kind = SelectionKind::Face;
    sel.bodyId = "body_2";
    sel.subId = TopFaceId("body_2");
    sel.occtIndex = session_.ResolveFaceIndex("body_2", sel.subId).value();
    scene_.SetSelection(sel);

    ASSERT_TRUE(session_.PushPullFace("body_2", sel.subId, 10.0).ok);
    scene_.Sync(CaptureBodies(session_));
    ASSERT_EQ(scene_.Selection().kind, SelectionKind::Face);
    EXPECT_EQ(scene_.Selection().occtIndex, session_.ResolveFaceIndex("body_2", sel.subId).value());

    ASSERT_TRUE(session_.Undo().ok);
    ASSERT_TRUE(session_.Undo().ok);
    const auto res = scene_.Sync(CaptureBodies(session_));
    EXPECT_TRUE(res.selectionChanged);
    EXPECT_EQ(scene_.Selection().kind, SelectionKind::None);
}

TEST_F(ModelSceneTest, OverlayStaysOnUnchangedBodiesOnly) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    vtkMapper* mapper = scene_.BodyActor("body_1")->GetMapper();
    mapper->Update();
    const auto points = static_cast<std::size_t>(
        vtkPolyData::SafeDownCast(mapper->GetInput())->GetNumberOfPoints());

    EXPECT_EQ(scene_.ShowOverlay("body_1", {1.0, 2.0}), nullptr);
    EXPECT_NE(scene_.ShowOverlay("body_1", std::vector<double>(points, 3.0)), nullptr);

    ASSERT_TRUE(session_.PushPullFace("body_2", TopFaceId("body_2"), 5.0).ok);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_TRUE(scene_.HasOverlay());

    ASSERT_TRUE(session_.PushPullFace("body_1", TopFaceId("body_1"), 5.0).ok);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_FALSE(scene_.HasOverlay());
}

TEST_F(ModelSceneTest, DrawingLeavesNoTrianglesOnTheDocumentShape) {
    document::FeatureNode cylinder;
    cylinder.id = "cyl";
    cylinder.type = document::FeatureType::Cylinder;
    cylinder.outputBodyId = "body_c";
    cylinder.parameters = {{"radius", 10.0}, {"height", 20.0}};
    ASSERT_TRUE(session_.AddFeature(cylinder).ok);

    const auto shape = session_.GetBodyShape("body_c");
    ASSERT_TRUE(shape);
    const auto before = kernel::KernelAdapter::SerializeBrep(shape.value);
    scene_.Sync(CaptureBodies(session_));
    const auto after = kernel::KernelAdapter::SerializeBrep(shape.value);
    ASSERT_TRUE(before);
    ASSERT_TRUE(after);
    EXPECT_EQ(before.value, after.value);
}

} // namespace
