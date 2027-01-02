#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "handle_layer.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/prepared_shapes.hpp"
#include "spark3d/viewport/section_cut.hpp"
#include "spark3d/viewport/study_scene.hpp"

#include <gtest/gtest.h>

#include <BRepMesh_DiscretAlgoFactory.hxx>

#include <vtkActor.h>
#include <vtkActorCollection.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkProp.h>
#include <vtkPropCollection.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace spark3d;
using viewport::BodyShift;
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

TEST_F(ModelSceneTest, AxesTakeTheInksExceptOnPaper) {
    using viewport::SceneInks;
    scene_.SetDatums(document::ListDatums(session_));
    const auto isDrawnIn = [this](const SceneInks::Ink& ink) {
        auto* actors = renderer_->GetActors();
        actors->InitTraversal();
        while (auto* actor = actors->GetNextActor()) {
            const double* color = actor->GetProperty()->GetColor();
            if (color[0] == ink[0] && color[1] == ink[1] && color[2] == ink[2]) {
                return true;
            }
        }
        return false;
    };
    SceneInks inks;
    inks.axisZ = {0.5, 0.75, 1.0};
    EXPECT_TRUE(isDrawnIn(SceneInks{}.axisZ));
    scene_.SetInks(inks);
    EXPECT_TRUE(isDrawnIn(inks.axisZ));
    EXPECT_FALSE(isDrawnIn(SceneInks{}.axisZ));
    scene_.SetStyle(viewport::SceneStyle::Paper);
    EXPECT_TRUE(isDrawnIn(SceneInks{}.axisZ));
    EXPECT_FALSE(isDrawnIn(inks.axisZ));
}

TEST_F(ModelSceneTest, OriginPlanesAndAxesAreDrawnAndPicked) {
    scene_.Sync(CaptureBodies(session_)); // From 0 to 100, 60 and 40
    const auto framed = scene_.Camera();
    scene_.SetDatums(document::ListDatums(session_));
    EXPECT_TRUE(scene_.IsDatumDrawn("origin/x"));
    EXPECT_FALSE(scene_.IsDatumDrawn("origin/xy"));
    scene_.FitAll();
    EXPECT_NEAR(scene_.Camera().focalPoint[0], framed.focalPoint[0], 1.0e-6); // They do not count.

    scene_.SetStandardView(StandardView::Top);
    auto flat = scene_.Camera();
    flat.parallelProjection = true;
    scene_.SetCamera(flat);
    const auto pick = [this](double x, double y) {
        renderer_->SetWorldPoint(x, y, 0.0, 1.0);
        renderer_->WorldToDisplay();
        const double* at = renderer_->GetDisplayPoint();
        return scene_.PickDatum(at[0], at[1], scene_.Pick(at[0], at[1]));
    };
    EXPECT_EQ(pick(-20, 0), "origin/x");
    EXPECT_EQ(pick(0, -20), "origin/y");
    EXPECT_EQ(pick(-20, -20), "");

    // While a plane is asked for, all planes are there and the axes are not in the way.
    scene_.SetChoosingPlane(true);
    EXPECT_TRUE(scene_.IsDatumDrawn("origin/xy"));
    EXPECT_EQ(pick(-20, -20), "origin/xy");
    EXPECT_EQ(pick(50, 30), ""); // The box is in front.
    scene_.SetChoosingPlane(false);
    EXPECT_EQ(pick(-20, -20), "");

    ASSERT_TRUE(document::ShowDatums(session_, {"origin/x"}, false).ok);
    scene_.SetDatums(document::ListDatums(session_));
    EXPECT_FALSE(scene_.IsDatumDrawn("origin/x"));
    EXPECT_EQ(pick(-20, 0), "");
    scene_.SetDatumsVisible(false); // While a sketch draws its own axes
    EXPECT_FALSE(scene_.IsDatumDrawn("origin/y"));
    scene_.SetDatumsVisible(true);
    EXPECT_TRUE(scene_.IsDatumDrawn("origin/y"));
    scene_.SelectDatum("origin/x"); // Selecting it in the tree shows where it is.
    EXPECT_TRUE(scene_.IsDatumDrawn("origin/x"));
}

TEST_F(ModelSceneTest, AllThreeOriginAxesAreEquallyLong) {
    scene_.Sync(CaptureBodies(session_)); // From 0 to 100, 60 and 40
    scene_.SetDatums(document::ListDatums(session_));
    std::array<double, 3> longest{};
    auto* props = renderer_->GetActors();
    props->InitTraversal();
    while (auto* actor = props->GetNextActor()) {
        const double* bounds = actor->GetBounds();
        const std::array<double, 3> size{bounds[1] - bounds[0], bounds[3] - bounds[2], bounds[5] - bounds[4]};
        for (std::size_t i = 0; i < 3; ++i) {
            if (size[i] > 1.0 && size[(i + 1) % 3] < 1.0e-6 && size[(i + 2) % 3] < 1.0e-6) {
                longest[i] = std::max(longest[i], size[i]);
            }
        }
    }
    EXPECT_GT(longest[0], 100.0);
    EXPECT_NEAR(longest[1], longest[0], 1.0e-6);
    EXPECT_NEAR(longest[2], longest[0], 1.0e-6);
}

TEST_F(ModelSceneTest, HomeKeepsTheGridOfAnEmptyPartInSight) {
    const document::DocumentSession empty;
    scene_.SetStyle(viewport::SceneStyle::Paper);
    scene_.Sync({});
    scene_.SetDatums(document::ListDatums(empty));
    auto lost = scene_.Camera();
    for (int i = 0; i < 3; ++i) { // Far away from the origin
        lost.position[i] += 100000.0;
        lost.focalPoint[i] += 100000.0;
    }
    scene_.SetCamera(lost);
    scene_.SetStandardView(StandardView::Isometric);
    scene_.FitAll();
    for (int i = 0; i < 3; ++i) {
        EXPECT_NEAR(scene_.Camera().focalPoint[i], 0.0, 1.0);
    }
}

TEST_F(ModelSceneTest, WorkPlanesAreDrawnAndPickedOnPaper) {
    document::FeatureNode plane;
    plane.id = "plane";
    plane.type = document::FeatureType::WorkPlane;
    plane.plane.origin = {50.0, 30.0, 0.0};
    ASSERT_TRUE(session_.AddFeature(plane).ok);
    scene_.SetStyle(viewport::SceneStyle::Paper);
    scene_.Sync(CaptureBodies(session_));
    scene_.SetDatums(document::ListDatums(session_));
    EXPECT_TRUE(scene_.IsDatumDrawn("plane"));
    EXPECT_FALSE(scene_.IsDatumDrawn("origin/x")) << "the grid stands for the origin";
    scene_.SetStandardView(StandardView::Top);
    scene_.FitAll();
    renderer_->SetWorldPoint(-10.0, -10.0, 0.0, 1.0); // Beside the box
    renderer_->WorldToDisplay();
    const std::array<double, 2> at{renderer_->GetDisplayPoint()[0], renderer_->GetDisplayPoint()[1]};
    EXPECT_EQ(scene_.PickDatum(at[0], at[1], scene_.Pick(at[0], at[1])), "plane");
}

TEST_F(ModelSceneTest, AnEmptyDocumentShowsItsOrigin) {
    const document::DocumentSession empty;
    scene_.Sync({});
    scene_.SetDatums(document::ListDatums(empty));
    EXPECT_FALSE(scene_.HasCamera()); // The first body still gets framed.
    renderer_->SetWorldPoint(50.0, 0.0, 0.0, 1.0);
    renderer_->WorldToDisplay();
    const double* end = renderer_->GetDisplayPoint();
    EXPECT_GT(end[0], 0.0);
    EXPECT_LT(end[0], 800.0);
    EXPECT_GT(std::abs(end[0] - 400.0), 50.0);
}

TEST_F(ModelSceneTest, ShowsBodiesWhenNoMesherRegisteredItself) {
    // A static build, such as the iPad app, starts like this.
    BRepMesh_DiscretAlgoFactory::UnregisterFactory("FastDiscret");
    ASSERT_TRUE(BRepMesh_DiscretAlgoFactory::DefaultFactory().IsNull());

    ModelScene scene(renderer_);
    scene.Sync(CaptureBodies(session_));
    vtkActor* actor = scene.BodyActor("body_1");
    ASSERT_NE(actor, nullptr);
    EXPECT_NEAR(actor->GetBounds()[1] - actor->GetBounds()[0], 100.0, 1.0e-6);
}

TEST_F(ModelSceneTest, SurroundingsAreDrawnButNotPicked) {
    scene_.Sync(CaptureBodies(session_));
    const auto count = [this]() { return renderer_->GetViewProps()->GetNumberOfItems(); };
    const int before = count();
    document::DocumentSession around;
    document::FeatureNode box;
    box.type = document::FeatureType::Box;
    box.origin = {0.0, 0.0, 200.0};
    box.parameters = {{"dx", 100.0}, {"dy", 60.0}, {"dz", 40.0}};
    ASSERT_TRUE(around.AddFeature(box).ok);
    scene_.SetSurroundings({around.GetBodyShape("body_1").value});
    EXPECT_EQ(count(), before + 2);
    auto* props = renderer_->GetViewProps();
    for (int i = before; i < count(); ++i) {
        EXPECT_FALSE(vtkProp::SafeDownCast(props->GetItemAsObject(i))->GetPickable());
    }
    scene_.SetStandardView(StandardView::Top); // The surroundings lie over the body.
    EXPECT_EQ(scene_.Pick(400.0, 300.0).bodyId, "body_1");
    scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(count(), before + 2) << "they stay when the part changes";
    scene_.SetSection(kernel::Plane3{{0, 0, 220}, {0, 0, 1}, {1, 0, 0}});
    EXPECT_EQ(count(), before + 4) << "a section cuts them too, and has a border";
    scene_.SetSurroundings({});
    EXPECT_EQ(count(), before);
}

TEST_F(ModelSceneTest, FramesAreDrawnAsThreeAxes) {
    scene_.Sync(CaptureBodies(session_));
    const int before = renderer_->GetViewProps()->GetNumberOfItems();
    scene_.SetFrames({kernel::Plane3{{1, 2, 3}, {0, 0, 1}, {1, 0, 0}}, kernel::Plane3{}});
    EXPECT_EQ(renderer_->GetViewProps()->GetNumberOfItems(), before + 1);
    auto* axes = vtkActor::SafeDownCast(renderer_->GetViewProps()->GetItemAsObject(before));
    ASSERT_NE(axes, nullptr);
    EXPECT_FALSE(axes->GetPickable());
    EXPECT_NEAR(axes->GetBounds()[0], 0.0, 1e-6);
    EXPECT_GT(axes->GetBounds()[5], 3.0 + 1.0);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(renderer_->GetViewProps()->GetNumberOfItems(), before + 1);
    scene_.SetFrames({});
    EXPECT_EQ(renderer_->GetViewProps()->GetNumberOfItems(), before);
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
        EXPECT_EQ(scene_.BodyActor(id)->GetProperty()->GetDiffuse(), 1.0) << id << " would be darker after a plain look.";
    }
    ASSERT_TRUE(scene_.ApplyAppearance("default"));
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetProperty()->GetOpacity(), 1.0, 1.0e-6);
}

TEST_F(ModelSceneTest, OneBodyHasALookOfItsOwn) {
    AddBox("body_2", 200.0, 50.0);
    scene_.SetBodyLooks({{"body_2", "glass"}});
    scene_.Sync(CaptureBodies(session_));
    auto* first = scene_.BodyActor("body_1");
    auto* second = scene_.BodyActor("body_2");
    EXPECT_NEAR(first->GetProperty()->GetOpacity(), 1.0, 1.0e-6);
    EXPECT_NEAR(second->GetProperty()->GetOpacity(), 0.28, 1.0e-6);
    ASSERT_TRUE(scene_.ApplyAppearance("aluminum_brushed"));
    EXPECT_NEAR(second->GetProperty()->GetOpacity(), 0.28, 1.0e-6);

    scene_.SetBodyLooks({{"body_2", {}, std::array{1.0, 0.5, 0.0}}});
    EXPECT_EQ(first->GetProperty()->GetInterpolation(), VTK_PBR);
    std::array<double, 3> color{};
    second->GetProperty()->GetDiffuseColor(color.data());
    EXPECT_EQ(color, (std::array{1.0, 0.5, 0.0}));
    EXPECT_NEAR(second->GetProperty()->GetOpacity(), 1.0, 1.0e-6);
    scene_.SetDisplayMode(spark3d::viewport::DisplayMode::Realistic); // Keeps the colors of the bodies
    EXPECT_EQ(second->GetProperty()->GetInterpolation(), VTK_PBR);
    second->GetProperty()->GetDiffuseColor(color.data());
    EXPECT_EQ(color, (std::array{1.0, 0.5, 0.0}));
    scene_.SetDisplayMode(spark3d::viewport::DisplayMode::ShadedWithEdges);
    scene_.SetBodyLooks({});
    EXPECT_EQ(second->GetProperty()->GetInterpolation(), VTK_PBR);
}

TEST_F(ModelSceneTest, FacesHaveColorsOfTheirOwn) {
    scene_.Sync(CaptureBodies(session_));
    const int top = *session_.ResolveFaceIndex("body_1", TopFaceId("body_1"));
    viewport::BodyLook look{"body_1", {}};
    look.faces[top] = {1.0, 0.0, 0.0};
    scene_.SetBodyLooks({look});
    vtkMapper* mapper = scene_.BodyActor("body_1")->GetMapper();
    EXPECT_TRUE(mapper->GetScalarVisibility());
    auto* mesh = vtkPolyData::SafeDownCast(mapper->GetInput());
    auto* colors = mesh->GetPointData()->GetArray("FaceColors");
    ASSERT_NE(colors, nullptr);
    int red = 0;
    for (vtkIdType i = 0; i < mesh->GetNumberOfPoints(); ++i) {
        const bool isRed = colors->GetComponent(i, 0) == 255.0 && colors->GetComponent(i, 1) == 0.0;
        red += isRed ? 1 : 0;
        EXPECT_TRUE(!isRed || std::abs(mesh->GetPoint(i)[2] - 40.0) < 1.0e-6) << "only on the top";
    }
    EXPECT_GE(red, 4);

    // Results of a study take their place for a while.
    ASSERT_NE(scene_.ShowOverlay("body_1", std::vector<double>(static_cast<std::size_t>(mesh->GetNumberOfPoints()), 3.0)), nullptr);
    EXPECT_NE(mapper->GetScalarMode(), VTK_SCALAR_MODE_USE_POINT_FIELD_DATA);
    scene_.ClearOverlay();
    EXPECT_TRUE(mapper->GetScalarVisibility());
    EXPECT_EQ(mapper->GetScalarMode(), VTK_SCALAR_MODE_USE_POINT_FIELD_DATA);
    scene_.SetBodyLooks({});
    EXPECT_FALSE(mapper->GetScalarVisibility());
}

TEST_F(ModelSceneTest, PicturesLieOnTheirFaces) {
    scene_.Sync(CaptureBodies(session_));
    const auto actors = [this]() { return renderer_->GetActors()->GetNumberOfItems(); };
    const auto textured = [this]() {
        std::vector<vtkActor*> found;
        auto* all = renderer_->GetActors();
        all->InitTraversal();
        while (auto* actor = all->GetNextActor()) {
            if (actor->GetTexture() && actor->GetMapper()->GetInputDataObject(0, 0) && actor->GetProperty()->GetAmbient() == 0.35) {
                found.push_back(actor);
            }
        }
        return found;
    };
    const int before = actors();
    auto image = std::make_shared<viewport::DecalImage>();
    *image = {1, 2, {255, 0, 0, 255, 0, 0, 255, 128}};
    viewport::DecalLook decal;
    decal.image = image;
    decal.faces = {*session_.ResolveFaceIndex("body_1", TopFaceId("body_1"))};
    decal.place.middle = {20.0, 20.0, 40.0};
    decal.place.width = 10.0;
    decal.place.height = 20.0;
    viewport::BodyLook look{"body_1", {}};
    look.decals = {decal};
    scene_.SetBodyLooks({look});
    ASSERT_EQ(textured().size(), 1U);
    auto* actor = textured()[0];
    const auto* box = actor->GetMapper()->GetBounds();
    EXPECT_NEAR(box[0], 15.0, 1.0e-4);
    EXPECT_NEAR(box[1], 25.0, 1.0e-4);
    EXPECT_NEAR(box[2], 10.0, 1.0e-4);
    EXPECT_NEAR(box[3], 30.0, 1.0e-4);
    EXPECT_NEAR(box[4], 40.0, 1.0e-4);
    EXPECT_NEAR(box[5], 40.0, 1.0e-4);
    EXPECT_TRUE(actor->GetVisibility());
    EXPECT_FALSE(actor->GetPickable());

    scene_.SetDisplayMode(viewport::DisplayMode::Wireframe);
    EXPECT_FALSE(actor->GetVisibility());
    scene_.SetDisplayMode(viewport::DisplayMode::Realistic);
    EXPECT_TRUE(actor->GetVisibility());
    scene_.SetHiddenBodies({"body_1"});
    EXPECT_FALSE(actor->GetVisibility());
    scene_.SetHiddenBodies({});
    scene_.SetBodyShifts({{"body_1", {{0.0, 0.0, 50.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}});
    EXPECT_NEAR(actor->GetBounds()[4], 90.0, 1.0e-4) << "It moves with its body";
    scene_.SetBodyShifts({});
    EXPECT_NEAR(actor->GetBounds()[4], 40.0, 1.0e-4);

    look.opacity = 0.5;
    scene_.SetBodyLooks({look});
    EXPECT_NEAR(textured()[0]->GetProperty()->GetOpacity(), 0.5, 1.0e-6) << "It fades with its body";
    look.opacity = 1.0;
    scene_.SetBodyLooks({look});
    EXPECT_NEAR(textured()[0]->GetProperty()->GetOpacity(), 1.0, 1.0e-6);

    look.decals[0].faces = {*session_.ResolveFaceIndex("body_1", TopFaceId("body_1")) == 0 ? 1 : 0};
    scene_.SetBodyLooks({look});
    EXPECT_TRUE(textured().empty()) << "The picture does not reach that face";
    scene_.SetBodyLooks({});
    EXPECT_EQ(actors(), before);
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

TEST_F(ModelSceneTest, APreviewGhostsTheBodyAndLeavesItPickable) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    const int before = renderer_->GetActors()->GetNumberOfItems();
    const auto higher = kernel::KernelAdapter::MakeBox(100.0, 60.0, 80.0);
    ASSERT_TRUE(higher) << higher.error;

    document::FeaturePreview preview;
    preview.bodies.push_back({"body_1", higher.value});
    preview.bodies.push_back({"body_new", higher.value});
    scene_.ShowPreview(preview);
    EXPECT_LT(scene_.BodyActor("body_1")->GetProperty()->GetOpacity(), 0.5);
    EXPECT_GT(renderer_->GetActors()->GetNumberOfItems(), before);
    const SelectionInfo hit = scene_.Pick(400.0, 300.0);
    EXPECT_EQ(hit.bodyId, "body_1");
    EXPECT_EQ(hit.subId, TopFaceId("body_1"));

    scene_.ClearPreview();
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetProperty()->GetOpacity(), 1.0, 1.0e-6);
    EXPECT_EQ(renderer_->GetActors()->GetNumberOfItems(), before);
}

TEST_F(ModelSceneTest, CopiesInAPreviewStandInTheirPlaces) {
    const auto part = kernel::KernelAdapter::MakeBox(10.0, 20.0, 30.0);
    ASSERT_TRUE(part) << part.error;
    viewport::PrepareParts({part.value});
    const auto xOfPreview = [this]() {
        double low = 1.0e9;
        auto* actors = renderer_->GetActors();
        actors->InitTraversal();
        while (auto* actor = actors->GetNextActor()) {
            if (actor->GetVisibility() != 0) {
                low = std::min(low, actor->GetBounds()[0]);
            }
        }
        return low;
    };
    for (const double x : {-200.0, -500.0, -300.0}) { // The next preview uses the triangles of the last one.
        document::FeaturePreview preview;
        const auto copy = kernel::PlaceCopy(part.value, {{x, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}});
        ASSERT_TRUE(copy);
        preview.bodies.push_back({"body_new", copy.value});
        scene_.ShowPreview(preview);
        EXPECT_NEAR(xOfPreview(), x, 0.01);
    }
    scene_.ClearPreview();
    auto bodies = CaptureBodies(session_);
    const auto placed = kernel::PlaceCopy(part.value, {{-400.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}});
    bodies.push_back({"body_new", placed.value, {}, {}, {}});
    scene_.Sync(bodies);
    EXPECT_NEAR(scene_.BodyActor("body_new")->GetBounds()[0], -400.0, 0.01);
    EXPECT_NEAR(scene_.BodyActor("body_new")->GetBounds()[1], -390.0, 0.01);
}

TEST_F(ModelSceneTest, AWorkPlaneShowsBeforeItIsMade) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetDatums(document::ListDatums(session_));
    const int before = renderer_->GetActors()->GetNumberOfItems();
    document::FeatureNode plane;
    plane.type = document::FeatureType::WorkPlane;
    const auto preview = session_.PreviewFeature(plane);
    ASSERT_TRUE(preview) << preview.error;
    scene_.ShowPreview(preview.value);
    EXPECT_TRUE(scene_.IsDatumDrawn("preview"));
    scene_.ClearPreview();
    EXPECT_FALSE(scene_.IsDatumDrawn("preview"));
    EXPECT_EQ(renderer_->GetActors()->GetNumberOfItems(), before);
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

TEST_F(ModelSceneTest, AWindowAroundAPartNearTheEyeShowsIt) {
    AddBox("far", 3000.0, 2000.0); // So the middle of the model is far behind the first box.
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Left);
    auto camera = scene_.Camera();
    camera.parallelProjection = false;
    camera.position = {-400.0, 30.0, 20.0};
    camera.focalPoint = {2500.0, 30.0, 20.0};
    scene_.SetCamera(camera);
    ASSERT_EQ(scene_.Pick(400.0, 300.0).bodyId, "body_1");

    scene_.ZoomToWindow(380.0, 285.0, 420.0, 315.0); // 20 times as large
    EXPECT_EQ(scene_.Pick(400.0, 300.0).bodyId, "body_1");
    EXPECT_NEAR(scene_.Camera().position[0], -20.0, 0.5);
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

TEST_F(ModelSceneTest, HiddenBodiesAreNotDrawnUntilShownAgain) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    scene_.SetHiddenBodies({"body_1"});
    EXPECT_FALSE(scene_.BodyActor("body_1")->GetVisibility());
    EXPECT_TRUE(scene_.BodyActor("body_2")->GetVisibility());
    ASSERT_TRUE(session_.PushPullFace("body_1", TopFaceId("body_1"), 5.0).ok);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_FALSE(scene_.BodyActor("body_1")->GetVisibility()) << "after a rebuild";
    scene_.SetHiddenBodies({});
    EXPECT_TRUE(scene_.BodyActor("body_1")->GetVisibility());
}

TEST_F(ModelSceneTest, CapturesOnlySketchesThatNoSolidUses) {
    document::FeatureNode sketch;
    sketch.type = document::FeatureType::Sketch;
    sketch.parameters = {{"plane", static_cast<double>(document::StandardPlane::XY)}};
    document::SketchData data;
    data.nextId = 20;
    data.points = {{1, {0.0, 0.0}}, {2, {10.0, 0.0}}, {3, {10.0, 10.0}}};
    for (int i = 0; i < 3; ++i) {
        document::SketchCurve line;
        line.id = 10 + i;
        line.kind = kernel::SketchCurveKind::Line;
        line.points = {1 + i, 1 + (i + 1) % 3};
        data.curves.push_back(line);
    }
    sketch.sketch = std::make_shared<const document::SketchData>(data);
    const auto added = session_.AddFeature(sketch);
    ASSERT_TRUE(added.ok) << added.error;
    const auto drawn = viewport::CaptureSketches(session_);
    ASSERT_EQ(drawn.size(), 1u);
    EXPECT_EQ(drawn.front().lines.size(), 3u);
    scene_.SetSketches(drawn);

    document::FeatureNode solid;
    solid.type = document::FeatureType::ExtrudeSketch;
    solid.referenceFeatureId = drawn.front().id;
    solid.parameters = {{"distance", 5.0}};
    const auto extruded = session_.AddFeature(solid);
    ASSERT_TRUE(extruded.ok) << extruded.error;
    EXPECT_TRUE(viewport::CaptureSketches(session_).empty());

    // A frame names its sketches in a list.
    sketch.parameters["offset"] = 50.0;
    const auto second = session_.AddFeature(sketch);
    ASSERT_TRUE(second.ok) << second.error;
    ASSERT_EQ(viewport::CaptureSketches(session_).size(), 1u);
    document::FeatureNode tube;
    tube.type = document::FeatureType::Pipe;
    tube.referenceFeatureIds = {viewport::CaptureSketches(session_).front().id};
    tube.parameters = {{"outerDiameter", 1.0}, {"thickness", 0.2}, {"radius", 1.5}};
    const auto bent = session_.AddFeature(tube);
    ASSERT_TRUE(bent.ok) << bent.error;
    EXPECT_TRUE(viewport::CaptureSketches(session_).empty());
}

TEST_F(ModelSceneTest, PaintingIsReplacedAndRemoved) {
    viewport::Painting painting;
    painting.points = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
    painting.triangles = {{0, 1, 2}};
    painting.colors = {{255, 0, 0}};
    const int before = renderer_->GetActors()->GetNumberOfItems();
    scene_.SetPainting(painting);
    scene_.SetPainting(painting);
    EXPECT_TRUE(scene_.HasPainting());
    EXPECT_EQ(renderer_->GetActors()->GetNumberOfItems(), before + 1);
    scene_.SetPainting(std::nullopt);
    EXPECT_FALSE(scene_.HasPainting());
    EXPECT_EQ(renderer_->GetActors()->GetNumberOfItems(), before);
    painting.colors.clear(); // Not a color for every triangle
    scene_.SetPainting(painting);
    EXPECT_FALSE(scene_.HasPainting());
    painting.stripes = 10; // Stripes need normals.
    scene_.SetPainting(painting);
    EXPECT_FALSE(scene_.HasPainting());
    painting.normals.assign(3, {0, 0, 1});
    scene_.SetPainting(painting);
    EXPECT_TRUE(scene_.HasPainting());
    painting.stripes = 0;
    painting.mirrors = viewport::Surroundings::Studio;
    scene_.SetPainting(painting);
    EXPECT_TRUE(scene_.HasPainting());
    painting.mirrors = viewport::Surroundings::None;
    painting.pointColors = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    scene_.SetPainting(painting);
    EXPECT_TRUE(scene_.HasPainting());
}

TEST_F(ModelSceneTest, AStandInTakesThePlaceOfTheBodies) {
    scene_.Sync(CaptureBodies(session_));
    viewport::StandIn standIn;
    standIn.bodyId = "body_1";
    standIn.points = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
    standIn.normals.assign(3, {0, 0, 1});
    standIn.triangles = {{0, 1, 2}};
    standIn.edges = {{0, 1, 2, 0}};
    standIn.marks = {{0, 1, {255, 0, 0}, true}};
    const int before = renderer_->GetActors()->GetNumberOfItems();
    scene_.SetStandIn(standIn);
    EXPECT_TRUE(scene_.HasStandIn());
    EXPECT_EQ(renderer_->GetActors()->GetNumberOfItems(), before + 1);
    EXPECT_EQ(scene_.BodyActor("body_1")->GetVisibility(), 0);

    auto moved = standIn.points;
    moved[1] = {90, 0, 0};
    scene_.MoveStandIn(moved, standIn.normals);
    std::array<double, 6> bounds{};
    renderer_->ComputeVisiblePropBounds(bounds.data());
    EXPECT_NEAR(bounds[1], 90.0, 1.0e-6);
    scene_.MoveStandIn({}, {}); // Another number of points is not the same thing.
    scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(scene_.BodyActor("body_1")->GetVisibility(), 0);

    scene_.SetStandIn(std::nullopt);
    EXPECT_FALSE(scene_.HasStandIn());
    EXPECT_EQ(renderer_->GetActors()->GetNumberOfItems(), before);
    EXPECT_EQ(scene_.BodyActor("body_1")->GetVisibility(), 1);
    standIn.normals.clear();
    scene_.SetStandIn(standIn);
    EXPECT_FALSE(scene_.HasStandIn());
}

TEST_F(ModelSceneTest, FollowsEverySelectedItemThroughAnEdit) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    std::vector<SelectionInfo> bodies;
    for (const char* id : {"body_1", "body_2"}) {
        bodies.push_back({SelectionKind::Body, id, {}, -1, id});
    }
    scene_.SetSelectedItems(bodies);
    ASSERT_TRUE(session_.SetParameter("feature_body_1", "dz", 50.0).ok);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_EQ(scene_.SelectedItems(), bodies);
    ASSERT_TRUE(session_.RemoveFeature("feature_body_2").ok);
    EXPECT_TRUE(scene_.Sync(CaptureBodies(session_)).selectionChanged);
    ASSERT_EQ(scene_.SelectedItems().size(), 1u);
    EXPECT_EQ(scene_.Selection().bodyId, "body_1");
}

TEST_F(ModelSceneTest, SectionFillsTheCutAndPicksWhatIsLeft) {
    // A shaft runs through the block from the front to the back.
    document::FeatureNode shaft;
    shaft.type = document::FeatureType::Cylinder;
    shaft.outputBodyId = "tool";
    shaft.origin = {50.0, 30.0, -10.0};
    shaft.parameters = {{"radius", 10.0}, {"height", 60.0}};
    ASSERT_TRUE(session_.AddFeature(shaft).ok);
    document::FeatureNode cut;
    cut.type = document::FeatureType::CombineBodies;
    cut.booleanOp = kernel::BooleanOp::Cut;
    cut.targetBodyId = "body_1";
    cut.toolBodyIds = {"tool"};
    const auto made = session_.AddFeature(cut);
    ASSERT_TRUE(made.ok) << made.error;
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Front);
    EXPECT_EQ(scene_.CutArea("body_1"), 0.0);
    const SelectionInfo front = scene_.Pick(400.0, 300.0);
    ASSERT_EQ(front.kind, SelectionKind::Face);

    // The front half goes, so the hole lies open in the middle, between two cut surfaces.
    scene_.SetSection(kernel::Plane3{{0.0, 30.0, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}});
    EXPECT_NEAR(scene_.CutArea("body_1"), (100.0 - 20.0) * 40.0, 1.0);
    const SelectionInfo hole = scene_.Pick(400.0, 300.0);
    ASSERT_EQ(hole.kind, SelectionKind::Face);
    EXPECT_NE(hole.subId, front.subId);
    for (const auto& face : session_.ListFaces("body_1")) {
        if (face.id == hole.subId) {
            EXPECT_EQ(face.info.surfaceType, kernel::FaceSurfaceType::Cylinder);
        }
    }
    EXPECT_EQ(scene_.Pick(300.0, 300.0).kind, SelectionKind::None) << "a cut surface is no face";

    // The cut follows the model, and hidden bodies have none.
    ASSERT_TRUE(session_.SetParameter("feature_body_1", "dx", 120.0).ok);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_NEAR(scene_.CutArea("body_1"), (120.0 - 20.0) * 40.0, 1.0);
    scene_.SetSection(std::nullopt);
    EXPECT_EQ(scene_.CutArea("body_1"), 0.0);
    EXPECT_EQ(scene_.Pick(400.0, 300.0).subId, front.subId);
}

TEST_F(ModelSceneTest, QuarterSectionsArePickedWhereTheyAreOpen) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Front);
    viewport::SectionView view;
    view.kind = viewport::SectionView::Kind::ThreeQuarter;
    view.first = {{50.0, 30.0, 20.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    view.second = kernel::Plane3{{50.0, 30.0, 20.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    scene_.SetSectionView(view); // Without the upper right quarter
    EXPECT_NEAR(scene_.CutArea("body_1"), 60.0 * 20.0 + 60.0 * 50.0, 1.0);
    EXPECT_EQ(scene_.Pick(450.0, 320.0).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(350.0, 320.0).kind, SelectionKind::Face);
    EXPECT_EQ(scene_.Pick(450.0, 280.0).kind, SelectionKind::Face);
    view.kind = viewport::SectionView::Kind::Quarter;
    scene_.SetSectionView(view); // Only the lower left one
    EXPECT_NEAR(scene_.CutArea("body_1"), 60.0 * 20.0 + 60.0 * 50.0, 1.0);
    EXPECT_EQ(scene_.Pick(350.0, 320.0).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(450.0, 280.0).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(350.0, 280.0).kind, SelectionKind::Face);
}

TEST_F(ModelSceneTest, SectionPlanesMoveAndTurn) {
    const kernel::Plane3 plane{{50.0, 30.0, 20.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    EXPECT_NEAR(viewport::MovedAlong(plane, 7.0).origin.z, 27.0, 1e-9);
    const auto along = viewport::TurnedAbout(plane, viewport::SectionGrip::TurnAlong, 90.0);
    EXPECT_NEAR(std::abs(along.normal.y), 1.0, 1e-9);
    EXPECT_NEAR(along.xDir.x, 1.0, 1e-9);
    const auto across = viewport::TurnedAbout(plane, viewport::SectionGrip::TurnAcross, 90.0);
    EXPECT_NEAR(across.normal.x, 1.0, 1e-9);
    EXPECT_NEAR(across.xDir.z, -1.0, 1e-9);
    const auto centered = viewport::CenteredAt(plane, {1.0, 2.0, 3.0});
    EXPECT_NEAR(centered.origin.x, 1.0, 1e-9);
    EXPECT_NEAR(centered.origin.y, 2.0, 1e-9);
    EXPECT_NEAR(centered.origin.z, 20.0, 1e-9);

    // The upright arrow follows the mouse.
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Front);
    scene_.SetSectionHandle(plane, false);
    viewport::SectionGrip grip = viewport::SectionGrip::None;
    int y = 300;
    for (; y < 600 && grip == viewport::SectionGrip::None; ++y) {
        grip = scene_.PickSectionHandle(400.0, y);
    }
    EXPECT_EQ(grip, viewport::SectionGrip::Move);
    const auto up = scene_.SectionDrag(plane, grip, {400.0, static_cast<double>(y)}, {400.0, y + 40.0});
    ASSERT_TRUE(up);
    EXPECT_GT(*up, 1.0);
    EXPECT_NEAR(*scene_.SectionDrag(plane, grip, {400.0, static_cast<double>(y)}, {400.0, y - 40.0}), -*up, 0.05 * *up);
    scene_.SetSectionHandle(std::nullopt, false);
    EXPECT_EQ(scene_.PickSectionHandle(400.0, y), viewport::SectionGrip::None);
}

TEST_F(ModelSceneTest, MeshBodyIsPickedAndCutOpen) {
    kernel::Triangles mesh;
    for (int i = 0; i < 8; ++i) {
        mesh.points.push_back({(i & 1) != 0 ? 100.0 : 0.0, (i & 2) != 0 ? 60.0 : 0.0, (i & 4) != 0 ? 40.0 : 0.0});
    }
    mesh.corners = {{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4},
                    {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}};
    const auto shape = kernel::MakeMeshShape(mesh);
    ASSERT_TRUE(shape.ok) << shape.error;
    document::FeatureNode scan;
    scan.type = document::FeatureType::ImportedBody;
    scan.outputBodyId = "scan";
    scan.importedBrep = std::make_shared<const std::string>(kernel::KernelAdapter::SerializeBrep(shape.value).value);
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(scan).ok);
    scene_.Sync(CaptureBodies(session));
    scene_.SetStandardView(StandardView::Front);
    EXPECT_EQ(scene_.Pick(400.0, 300.0).bodyId, "scan");
    EXPECT_EQ(scene_.Pick(400.0, 300.0).subId, session.ListFaces("scan").front().id);
    EXPECT_EQ(scene_.Pick(2.0, 2.0).kind, SelectionKind::None);

    // The triangles share their corners, but the sides of the box still look flat.
    auto* mapper = scene_.BodyActor("scan")->GetMapper();
    mapper->Update();
    auto* normals = vtkPolyData::SafeDownCast(mapper->GetInput())->GetPointData()->GetNormals();
    ASSERT_NE(normals, nullptr);
    for (vtkIdType i = 0; i < normals->GetNumberOfTuples(); ++i) {
        const auto* n = normals->GetTuple3(i);
        EXPECT_NEAR(std::max({std::abs(n[0]), std::abs(n[1]), std::abs(n[2])}), 1.0, 1.0e-6);
    }

    scene_.SetSection(kernel::Plane3{{0.0, 30.0, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}});
    EXPECT_NEAR(scene_.CutArea("scan"), 4000.0, 1.0);
    EXPECT_EQ(scene_.Pick(400.0, 300.0).kind, SelectionKind::None) << "a cut surface is no face";
    scene_.SetStandardView(StandardView::Top);
    EXPECT_EQ(scene_.Pick(410.0, 350.0).bodyId, "scan");
}

TEST_F(ModelSceneTest, WiderToleranceFindsAnEdgeBesideTheFinger) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Front);
    // Walk down from the middle until the pick leaves the face: that is where its lower edge is.
    int edge = 300;
    while (edge > 0 && scene_.Pick(400.0, edge).kind == SelectionKind::Face) {
        --edge;
    }
    ASSERT_GT(edge, 0);
    EXPECT_EQ(scene_.Pick(400.0, edge + 8.0).kind, SelectionKind::Face);
    scene_.SetPickRadius(14.0);
    EXPECT_EQ(scene_.Pick(400.0, edge + 8.0).kind, SelectionKind::Edge);
    EXPECT_EQ(scene_.Pick(400.0, edge + 8.0, viewport::SelectionFilter::Bodies).kind, SelectionKind::Body);
}

TEST_F(ModelSceneTest, AnnotationsTakeTheInkExceptOnPaper) {
    drawing::ModelAnnotation note;
    note.id = 7;
    note.frame = {{1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}};
    note.at = {50.0, 0.0, 70.0};
    note.content = std::string("Weld here");
    const auto isDrawnIn = [this](const viewport::SceneInks::Ink& ink) {
        auto* actors = renderer_->GetActors();
        actors->InitTraversal();
        while (auto* actor = actors->GetNextActor()) {
            if (std::equal(ink.begin(), ink.end(), actor->GetProperty()->GetColor())) {
                return true;
            }
        }
        return false;
    };
    viewport::SceneInks inks;
    inks.annotation = {0.31, 0.57, 0.93};
    scene_.SetAnnotations({note});
    EXPECT_FALSE(isDrawnIn(inks.annotation));
    scene_.SetInks(inks);
    EXPECT_TRUE(isDrawnIn(inks.annotation));
    scene_.SetAnnotations({note});
    EXPECT_TRUE(isDrawnIn(inks.annotation)) << "Also one that comes later";
    scene_.SetStyle(viewport::SceneStyle::Paper);
    EXPECT_FALSE(isDrawnIn(inks.annotation));
}

TEST_F(ModelSceneTest, AnnotationsArePickedAndMovedInTheirPlane) {
    drawing::ModelAnnotation note;
    note.id = 7;
    note.frame = {{1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}};
    note.tip = {20.0, 0.0, 30.0};
    note.at = {50.0, 0.0, 70.0};
    note.content = std::string("Weld here");
    scene_.Sync(CaptureBodies(session_));
    scene_.SetAnnotations({note});
    scene_.SetStandardView(StandardView::Front);
    const auto camera = scene_.Camera();
    const auto on = [&](const kernel::Vec3& p) {
        const auto at = viewport::ProjectToScreen(camera, 800.0, 600.0, p);
        return kernel::Vec2{at->x, 600.0 - at->y}; // VTK counts from the bottom
    };
    const auto text = on({52.0, 0.0, 71.0});
    EXPECT_EQ(scene_.PickAnnotation(text.u, text.v), 7);
    const auto leader = on({23.0, 0.0, 34.0});
    EXPECT_EQ(scene_.PickAnnotation(leader.u, leader.v), 7);
    const auto away = on({90.0, 0.0, 20.0});
    EXPECT_EQ(scene_.PickAnnotation(away.u, away.v), 0);
    const auto place = scene_.OnAnnotationPlane(7, away.u, away.v);
    ASSERT_TRUE(place);
    EXPECT_NEAR(place->x, 90.0, 1.0e-6);
    EXPECT_NEAR(place->y, 0.0, 1.0e-6);
    EXPECT_NEAR(place->z, 20.0, 1.0e-6);
    scene_.SetStandardView(StandardView::Top);
    EXPECT_FALSE(scene_.OnAnnotationPlane(7, 400.0, 300.0)) << "The plane is seen from its edge";
    scene_.SetAnnotations({});
    EXPECT_EQ(scene_.PickAnnotation(text.u, text.v), 0);
}

TEST(CameraMathTest, ProjectsPointsToTheScreen) {
    viewport::CameraState camera;
    camera.position = {0.0, -100.0, 0.0};
    camera.focalPoint = {0.0, 0.0, 0.0};
    camera.viewUp = {0.0, 0.0, 1.0};
    const auto middle = viewport::ProjectToScreen(camera, 800.0, 600.0, {0.0, 0.0, 0.0});
    ASSERT_TRUE(middle);
    EXPECT_NEAR(middle->x, 400.0, 1.0e-9);
    EXPECT_NEAR(middle->y, 300.0, 1.0e-9);
    const double scale = viewport::ModelPerPixel(camera, 600.0, {});
    const auto upRight = viewport::ProjectToScreen(camera, 800.0, 600.0, {50.0 * scale, 0.0, 20.0 * scale});
    ASSERT_TRUE(upRight);
    EXPECT_NEAR(upRight->x, 450.0, 1.0e-6);
    EXPECT_NEAR(upRight->y, 280.0, 1.0e-6);
    EXPECT_FALSE(viewport::ProjectToScreen(camera, 800.0, 600.0, {0.0, -200.0, 0.0})) << "behind the camera";
}

TEST(CameraMathTest, LooksStraightAtAPlane) {
    const kernel::Plane3 plane{{5.0, 6.0, 7.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    const auto camera = viewport::LookAt({}, plane, 80.0);
    const auto axes = viewport::AxesOf(camera);
    EXPECT_NEAR(axes.forward.x, -1.0, 1.0e-9);
    EXPECT_NEAR(axes.right.y, 1.0, 1.0e-9);
    EXPECT_NEAR(axes.up.z, 1.0, 1.0e-9);
    EXPECT_NEAR(viewport::ModelPerPixel(camera, 400.0, plane.origin), 0.2, 1.0e-9);
}

/// A triangle with a value at each corner.
viewport::ResultSurface Triangle() {
    viewport::ResultSurface surface;
    surface.bodyId = "body_1";
    surface.points = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
    surface.triangles = {{0, 1, 2}};
    surface.values = {1.0, 2.0, 3.0};
    surface.low = 1.0;
    surface.high = 3.0;
    surface.title = "Stress\n(MPa)";
    surface.markers = {{{0, 10, 0}, "Max: 3 MPa", 2}};
    return surface;
}

TEST_F(ModelSceneTest, ResultsAreShownAndTakenAway) {
    viewport::StudyScene study(renderer_);
    const int before = renderer_->GetViewProps()->GetNumberOfItems();
    ASSERT_TRUE(study.ShowResult(Triangle()));
    EXPECT_TRUE(study.HasResult());
    study.MoveResult({{0, 0, 5}, {10, 0, 5}, {0, 10, 5}});
    double bounds[6];
    renderer_->ComputeVisiblePropBounds(bounds);
    EXPECT_NEAR(bounds[4], 5.0, 1.0);
    study.MoveResult({{0, 0, 90}}); // Not as many points as before
    renderer_->ComputeVisiblePropBounds(bounds);
    EXPECT_LT(bounds[5], 50.0);
    study.ClearResult();
    EXPECT_FALSE(study.HasResult());
    EXPECT_EQ(renderer_->VisibleActorCount(), 0);
    EXPECT_GE(renderer_->GetViewProps()->GetNumberOfItems(), before);
}

TEST_F(ModelSceneTest, ResultsThatDoNotFitTogetherAreNotShown) {
    viewport::StudyScene study(renderer_);
    auto surface = Triangle();
    surface.values.pop_back();
    EXPECT_FALSE(study.ShowResult(surface));
    EXPECT_FALSE(study.HasResult());
    surface = Triangle();
    surface.triangles.push_back({0, 1, 3});
    EXPECT_FALSE(study.ShowResult(surface));
}

TEST_F(ModelSceneTest, FlowLinesNeedNoSurface) {
    viewport::StudyScene study(renderer_);
    viewport::ResultSurface surface;
    surface.lines = {{{{0, 0, 0}, {0, 0, 40}, {0, 30, 70}}, {1.0, 2.0, 3.0}}};
    surface.high = 3.0;
    ASSERT_TRUE(study.ShowResult(surface));
    EXPECT_TRUE(study.HasResult());
    double bounds[6];
    renderer_->ComputeVisiblePropBounds(bounds);
    EXPECT_NEAR(bounds[5], 70.0, 1.0);
    surface.lines.front().values.pop_back();
    EXPECT_FALSE(study.ShowResult(surface));
    EXPECT_FALSE(study.HasResult());
}

TEST_F(ModelSceneTest, SymbolsCannotBePickedAndAreReplaced) {
    viewport::StudyScene study(renderer_);
    using Shape = viewport::StudySymbol::Shape;
    std::vector<viewport::StudySymbol> symbols;
    for (const auto shape : {Shape::Arrow, Shape::Turn, Shape::Hold, Shape::Roll, Shape::Dot}) {
        symbols.push_back({shape, {0, 0, 40}, {0, 0, -1}, false, {200, 100, 0}, 1.0});
    }
    study.ShowSymbols(symbols, 10.0);
    EXPECT_GT(renderer_->VisibleActorCount(), 0);
    auto* props = renderer_->GetViewProps();
    props->InitTraversal();
    while (auto* prop = props->GetNextProp()) {
        EXPECT_FALSE(prop->GetVisibility() && prop->GetPickable());
    }
    study.ShowSymbols({}, 10.0);
    EXPECT_EQ(renderer_->VisibleActorCount(), 0);
}

TEST_F(ModelSceneTest, BodiesAreDrawnAwayFromTheirPlaceUntilTheNextSync) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    std::optional<std::pair<std::string, kernel::Vec3>> under;
    double x = 0.0;
    for (x = 100.0; x < 700.0 && !under; x += 20.0) {
        under = scene_.BodyPointAt(x, 300.0);
    }
    ASSERT_TRUE(under);
    x -= 20.0;
    const auto same = scene_.PointAtDepthOf(x, 300.0, under->second);
    EXPECT_NEAR(same.x, under->second.x, 1.0e-3);
    EXPECT_NEAR(same.y, under->second.y, 1.0e-3);
    EXPECT_NEAR(under->second.z, 40.0, 1.0e-3); // The top of the first box

    scene_.SetBodyShifts({{"body_2", {{0.0, 0.0, 500.0}, {0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}}}});
    const double* bounds = scene_.BodyActor("body_2")->GetBounds();
    EXPECT_NEAR(bounds[4], 500.0, 1.0e-6);
    EXPECT_NEAR(bounds[2], 200.0, 1.0e-6); // Turned a quarter: X went to Y
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetBounds()[4], 0.0, 1.0e-6);
    scene_.Sync(CaptureBodies(session_));
    EXPECT_NEAR(scene_.BodyActor("body_2")->GetBounds()[4], 0.0, 1.0e-6);
}

TEST_F(ModelSceneTest, AnExplodedViewStaysThroughSyncAndCanBePicked) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top);
    const kernel::Plane3 up{{0.0, 0.0, 300.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    scene_.SetExplodedView({{"body_1", up}});
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Top); // From above the moved body
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetBounds()[4], 300.0, 1.0e-6);
    std::optional<std::pair<std::string, kernel::Vec3>> under;
    double x = 100.0;
    for (; x < 700.0 && (!under || under->first != "body_1"); x += 10.0) {
        under = scene_.BodyPointAt(x, 300.0);
    }
    ASSERT_TRUE(under && under->first == "body_1");
    EXPECT_NEAR(under->second.z, 340.0, 1.0e-3);
    const auto face = scene_.Pick(x - 10.0, 300.0);
    EXPECT_EQ(face.bodyId, "body_1");
    EXPECT_EQ(face.kind, SelectionKind::Face);

    scene_.SetBodyShifts({{"body_1", {{0.0, 0.0, 700.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}});
    scene_.SetBodyShifts({});
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetBounds()[4], 300.0, 1.0e-6);
    scene_.SetExplodedView({});
    EXPECT_NEAR(scene_.BodyActor("body_1")->GetBounds()[4], 0.0, 1.0e-6);
}

TEST_F(ModelSceneTest, AnArrowIsDraggedAlongItsLine) {
    scene_.Sync(CaptureBodies(session_)); // From 0 to 100, 60 and 40
    scene_.SetStandardView(StandardView::Front);
    auto flat = scene_.Camera();
    flat.parallelProjection = true;
    scene_.SetCamera(flat);
    const auto pixel = [this](double x, double y, double z) {
        renderer_->SetWorldPoint(x, y, z, 1.0);
        renderer_->WorldToDisplay();
        const double* at = renderer_->GetDisplayPoint();
        return std::array{at[0], at[1]};
    };
    viewport::Handle height;
    height.id = "height";
    height.origin = {50.0, 30.0, 40.0};
    height.value = 10.0;
    auto& layer = scene_.Handles();
    layer.Set({height});
    layer.Place(1.0);
    const auto middle = layer.MiddleOf("height");
    ASSERT_TRUE(middle);
    EXPECT_GT((*middle)[1], pixel(50, 30, 50)[1]); // It starts at the end of the 10 mm.
    EXPECT_EQ(layer.Pick((*middle)[0], (*middle)[1]), "height");
    EXPECT_EQ(layer.Pick((*middle)[0] + 60.0, (*middle)[1]), "");
    EXPECT_FALSE(layer.Grab((*middle)[0] + 60.0, (*middle)[1]));

    const double step = pixel(50, 30, 57)[1] - pixel(50, 30, 50)[1];
    ASSERT_TRUE(layer.Grab((*middle)[0], (*middle)[1]));
    EXPECT_NEAR(layer.DragTo((*middle)[0], (*middle)[1] + step), 17.0, 1.0e-6);
    height.value = 17.0; // The command moves the arrow while it is dragged.
    layer.Set({height});
    EXPECT_NEAR(layer.DragTo((*middle)[0] + 25.0, (*middle)[1] - 3.0 * step), -11.0, 1.0e-6);
    layer.Release();
    EXPECT_TRUE(layer.Grabbed().empty());
    EXPECT_NEAR(layer.PixelSize("height"), 7.0 / step, 1.0e-6);
}

TEST(DragStepTest, IsARoundNumberAboveTheSizeOfAPixel) {
    EXPECT_DOUBLE_EQ(viewport::DragStep(0.13), 0.2);
    EXPECT_DOUBLE_EQ(viewport::DragStep(0.3), 0.5);
    EXPECT_DOUBLE_EQ(viewport::DragStep(6.0), 10.0);
}

TEST_F(ModelSceneTest, APreviewShowsWhatIsAddedAndTakenAway) {
    scene_.Sync(CaptureBodies(session_));
    document::FeatureNode hole;
    hole.type = document::FeatureType::Hole;
    hole.targetBodyId = "body_1";
    hole.targetFaceId = TopFaceId("body_1");
    hole.parameters = {{"diameter", 8.0}, {"depth", 12.0}};
    const auto preview = session_.PreviewFeature(hole);
    ASSERT_TRUE(preview) << preview.error;
    ASSERT_EQ(preview.value.changes.size(), 1u);
    EXPECT_EQ(preview.value.changes[0].op, kernel::BooleanOp::Cut);
    const int before = renderer_->GetViewProps()->GetNumberOfItems();
    scene_.ShowPreview(preview.value);
    const auto redOnes = [this]() {
        int red = 0;
        auto* props = renderer_->GetViewProps();
        props->InitTraversal();
        while (auto* prop = props->GetNextProp()) {
            if (auto* actor = vtkActor::SafeDownCast(prop); actor && actor->GetProperty()->GetOpacity() < 0.6) {
                const double* color = actor->GetProperty()->GetColor();
                red += color[0] > 0.8 && color[1] < 0.3 ? 1 : 0;
            }
        }
        return red;
    };
    EXPECT_EQ(redOnes(), 1);
    for (const auto mode : {viewport::DisplayMode::Monochrome, viewport::DisplayMode::Wireframe, viewport::DisplayMode::ShadedWithEdges}) {
        scene_.SetDisplayMode(mode);
        EXPECT_EQ(redOnes(), 1) << "in every visual style";
    }
    scene_.ClearPreview();
    EXPECT_EQ(renderer_->GetViewProps()->GetNumberOfItems(), before);
}

TEST_F(ModelSceneTest, PointCloudsCountButCannotBePicked) {
    scene_.Sync(CaptureBodies(session_)); // From 0 to 100, 60 and 40
    viewport::PointCloudGeometry cloud;
    cloud.points = std::make_shared<const std::vector<std::array<float, 3>>>(std::vector<std::array<float, 3>>{{0, 0, 0}, {1, 0, 0}, {1, 0, 0.5F}});
    cloud.scale = 1000.0;
    cloud.place = {{0.0, -5.0, 0.0}, {0.0, 0.0, 1.0}, {0.0, 1.0, 0.0}}; // X of the cloud runs along Y
    scene_.SetPointClouds({cloud});
    auto box = scene_.VisibleBox();
    ASSERT_TRUE(box);
    EXPECT_NEAR(box->max.y, 995.0, 1.0e-3);
    EXPECT_NEAR(box->max.z, 500.0, 1.0e-3);
    scene_.SetSection(kernel::Plane3{{50, 0, 0}, {1, 0, 0}, {0, 1, 0}});
    scene_.SetSection(std::nullopt);
    scene_.SetPointClouds({});
    box = scene_.VisibleBox();
    ASSERT_TRUE(box);
    EXPECT_NEAR(box->max.y, 60.0, 1.0e-3);
}

} // namespace

TEST_F(ModelSceneTest, TheLinesOfAnExplodedViewCanBeLeftOut) {
    scene_.Sync(CaptureBodies(session_));
    const auto actors = [this]() {
        int count = 0;
        auto* all = renderer_->GetActors();
        all->InitTraversal();
        while (auto* actor = all->GetNextActor()) {
            count += actor->GetVisibility();
        }
        return count;
    };
    const std::vector<BodyShift> up{{"body_1", {{0.0, 0.0, 300.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}};
    scene_.SetExplodedView(up, false);
    const int without = actors();
    scene_.SetExplodedView(up);
    EXPECT_EQ(actors(), without + 1);
}

TEST_F(ModelSceneTest, LeavesOutTheSketchThatIsOpen) {
    const auto lines = [this]() {
        vtkIdType count = 0;
        auto* actors = renderer_->GetActors();
        actors->InitTraversal();
        while (auto* actor = actors->GetNextActor()) {
            auto* data = actor->GetMapper() ? vtkPolyData::SafeDownCast(actor->GetMapper()->GetInput()) : nullptr;
            count += actor->GetVisibility() && data ? data->GetNumberOfLines() : 0;
        }
        return count;
    };
    const auto none = lines();
    scene_.SetSketches({{"one", {{{0, 0, 0}, {5, 0, 0}}}}, {"two", {{{0, 5, 0}, {5, 5, 0}}}}});
    ASSERT_EQ(lines(), none + 2);
    scene_.SetOpenSketch("one");
    EXPECT_EQ(lines(), none + 1);
    scene_.SetOpenSketch({});
    EXPECT_EQ(lines(), none + 2);
}
