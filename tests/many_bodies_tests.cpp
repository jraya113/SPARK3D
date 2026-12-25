// Bodies are drawn together from BodyGroups::kFewest of them on. Nobody may see a difference. These tests need OpenGL.
#include "body_groups.hpp"
#include "face_actor.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <gtest/gtest.h>

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkDataArray.h>
#include <vtkMapper.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace spark3d;
using viewport::BodyGeometry;
using viewport::BodyLook;
using viewport::BodyShift;
using viewport::DisplayMode;
using viewport::ModelScene;

namespace {

constexpr int kSide = 5;
constexpr int kShown = kSide * kSide; // In the picture
constexpr int kMore = 60;             // Far beside it
static_assert(kShown < static_cast<int>(viewport::BodyGroups::kFewest) && kShown + kMore > static_cast<int>(viewport::BodyGroups::kFewest));

std::string IdOf(int i) {
    return "body_" + std::to_string(i + 1);
}

/// A plate with a pin.
BodyGeometry Part() {
    document::DocumentSession session;
    namespace param = document::param;
    document::FeatureNode box;
    box.type = document::FeatureType::Box;
    box.parameters = {{param::kDx, 12.0}, {param::kDy, 8.0}, {param::kDz, 4.0}};
    EXPECT_TRUE(session.AddFeature(box).ok);
    document::FeatureNode pin;
    pin.type = document::FeatureType::Cylinder;
    pin.origin = {4.0, 4.0, 4.0};
    pin.parameters = {{param::kRadius, 2.5}, {param::kHeight, 5.0}};
    const auto added = session.AddFeature(pin);
    EXPECT_TRUE(added.ok) << added.error;
    document::FeatureNode join;
    join.type = document::FeatureType::Boolean;
    join.booleanOp = kernel::BooleanOp::Fuse;
    join.targetBodyId = session.ListBodies().at(0).id;
    join.toolBodyId = added.affectedBodyIds.at(0);
    const auto joined = session.AddFeature(join);
    EXPECT_TRUE(joined.ok) << joined.error;
    return viewport::CaptureBodies(session).at(0);
}

/// A scene in a window of its own that nobody sees.
struct Stage {
    explicit Stage(int count) {
        window->SetOffScreenRendering(1);
        window->SetMultiSamples(0);
        window->SetSize(300, 300);
        window->AddRenderer(renderer);
        renderer->SetBackground(1.0, 1.0, 1.0);
        scene = std::make_unique<ModelScene>(renderer);
        const BodyGeometry part = Part();
        for (int i = 0; i < count; ++i) {
            BodyGeometry body = part;
            body.id = IdOf(i);
            const bool isShown = i < kShown;
            const kernel::Vec3 at = isShown ? kernel::Vec3{20.0 * (i % kSide), 20.0 * (i / kSide), 0.0} : kernel::Vec3{1000.0 + 20.0 * (i - kShown), 90.0, 0.0};
            const auto copy = kernel::PlaceCopy(part.shape, document::PlaceFromAngles(at, {0.0, 0.0, 25.0 * (i % 7)}));
            EXPECT_TRUE(copy) << copy.error;
            body.shape = copy.value;
            bodies.push_back(std::move(body));
        }
        scene->Sync(bodies);
        viewport::CameraState camera;
        camera.focalPoint = {45.0, 45.0, 0.0};
        camera.position = {45.0, -255.0, 400.0};
        camera.viewUp = {0.0, 0.0, 1.0};
        camera.parallelProjection = true;
        camera.parallelScale = 62.0;
        scene->SetCamera(camera);
    }

    std::vector<int> Draw() {
        window->Render();
        vtkNew<vtkUnsignedCharArray> pixels;
        window->GetPixelData(0, 0, 299, 299, 0, pixels);
        std::vector<int> values;
        for (vtkIdType i = 0; i < pixels->GetNumberOfValues(); ++i) {
            values.push_back(pixels->GetValue(i));
        }
        return values;
    }

    [[nodiscard]] int DrawnProps() const { return renderer->GetNumberOfPropsRendered(); }

    vtkNew<vtkRenderWindow> window;
    vtkNew<vtkRenderer> renderer;
    std::unique_ptr<ModelScene> scene;
    std::vector<BodyGeometry> bodies;
};

int Differences(const std::vector<int>& a, const std::vector<int>& b) {
    EXPECT_EQ(a.size(), b.size());
    int count = 0;
    for (std::size_t i = 0; i + 2 < std::min(a.size(), b.size()); i += 3) {
        count += std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]) > 60 ? 1 : 0;
    }
    return count;
}

class ManyBodiesTest : public ::testing::Test {
protected:
    /// Does the same in both scenes and compares the pictures, of which only the second one has groups.
    void ExpectSamePicture(const std::function<void(ModelScene&)>& change, const std::string& what, bool isChange = true, int most = 90) {
        change(*few_.scene);
        change(*many_.scene);
        const auto wanted = few_.Draw();
        const auto got = many_.Draw();
        EXPECT_LE(Differences(wanted, got), most) << what; // 90 are one in a thousand.
        if (isChange) {
            EXPECT_GT(Differences(wanted, before_), 20) << what << " must be visible, or this proves nothing.";
        }
        before_ = wanted;
    }

    Stage few_{kShown};
    Stage many_{kShown + kMore};
    std::vector<int> before_ = few_.Draw();
};

TEST_F(ManyBodiesTest, AFewDrawingStepsMakeTheSamePicture) {
    ExpectSamePicture([](ModelScene&) {}, "plain", false);
    EXPECT_GE(few_.DrawnProps(), 2 * kShown);
    EXPECT_LE(many_.DrawnProps(), 12);
    EXPECT_GT(Differences(before_, std::vector<int>(before_.size(), 255)), 9000); // The bodies are there.
}

TEST_F(ManyBodiesTest, ColorsOfBodiesAndFacesStay) {
    BodyLook red{IdOf(7), "", std::array{0.9, 0.1, 0.1}};
    BodyLook faces{IdOf(12), "", std::nullopt};
    for (int face = 0; face < 9; face += 2) {
        faces.faces[face] = {0.1, 0.8, 0.1};
    }
    BodyLook glass{IdOf(16), "", std::nullopt};
    glass.opacity = 0.4;
    ExpectSamePicture([&](ModelScene& scene) { scene.SetBodyLooks({red, faces, glass}); }, "colors");
    ExpectSamePicture([&](ModelScene& scene) { scene.SetBodyLooks({}); }, "no colors");
    EXPECT_LE(many_.DrawnProps(), 12);
}

TEST_F(ManyBodiesTest, HiddenBodiesDisappearAndComeBack) {
    ExpectSamePicture([](ModelScene& scene) { scene.SetHiddenBodies({IdOf(5), IdOf(12), IdOf(13)}); }, "hidden");
    ExpectSamePicture([](ModelScene& scene) { scene.SetHiddenBodies({}); }, "shown");
}

TEST_F(ManyBodiesTest, DraggedBodiesMoveInEveryPicture) {
    for (int step = 1; step <= 20; ++step) {
        BodyShift shift{IdOf(5), {}};
        shift.motion.origin = {3.0 * step, 1.0 * step, 15.0};
        ExpectSamePicture([&](ModelScene& scene) { scene.SetBodyShifts({shift}); }, "step " + std::to_string(step));
    }
    EXPECT_LE(many_.DrawnProps(), 14); // It draws itself while it moves.
    for (int picture = 0; picture < 20; ++picture) {
        ExpectSamePicture([](ModelScene&) {}, "at rest", false);
    }
    EXPECT_LE(many_.DrawnProps(), 12); // Then it is with the others again.
    ExpectSamePicture([](ModelScene& scene) { scene.SetBodyShifts({}); }, "back");
}

TEST_F(ManyBodiesTest, EveryStyleLooksTheSame) {
    for (const auto mode : {DisplayMode::Shaded, DisplayMode::Wireframe, DisplayMode::ShadedWithHiddenEdges, DisplayMode::WireframeVisibleEdges,
                            DisplayMode::Monochrome, DisplayMode::TechnicalIllustration, DisplayMode::ShadedWithEdges}) {
        ExpectSamePicture([&](ModelScene& scene) { scene.SetDisplayMode(mode); }, "style " + std::to_string(static_cast<int>(mode)));
    }
}

TEST_F(ManyBodiesTest, SurroundingsLightGroupsToo) {
    ExpectSamePicture([](ModelScene& scene) {
        scene.SetSurroundings(viewport::LightingPreset::StudioNeutral);
        scene.ApplyAppearance("copper_brushed");
    }, "copper");
    EXPECT_LE(many_.DrawnProps(), 12);
    ExpectSamePicture([](ModelScene& scene) { scene.SetSurroundings(viewport::LightingPreset::HighContrastLab); }, "another light");
}

TEST_F(ManyBodiesTest, SectionsCutGroupsToo) {
    viewport::SectionView cut;
    cut.first.origin = {45.0, 45.0, 2.0};
    cut.first.normal = {0.0, 0.0, 1.0};
    cut.first.xDir = {1.0, 0.0, 0.0};
    ExpectSamePicture([&](ModelScene& scene) { scene.SetSectionView(cut); }, "cut");
    cut.first.origin.z = 6.0;
    ExpectSamePicture([&](ModelScene& scene) { scene.SetSectionView(cut); }, "cut higher");
    ExpectSamePicture([&](ModelScene& scene) { scene.SetSectionView(std::nullopt); }, "whole");
}

TEST_F(ManyBodiesTest, ShadowsFallFromGroupsToo) {
    viewport::GroundAndShadows shadows;
    shadows.objectShadows = true;
    // The map of the shadows covers the bodies beside the picture as well, so it is coarser.
    ExpectSamePicture([&](ModelScene& scene) { scene.SetGroundAndShadows(shadows); }, "shadows", true, 2500);
}

TEST_F(ManyBodiesTest, NewAndRemovedBodiesAreFollowed) {
    ExpectSamePicture([](ModelScene&) {}, "plain", false);
    const auto without = [](Stage& stage) {
        auto bodies = stage.bodies;
        bodies.erase(bodies.begin() + 10, bodies.begin() + 15);
        stage.scene->Sync(bodies);
        return stage.Draw();
    };
    EXPECT_LE(Differences(without(few_), without(many_)), 90);
    few_.scene->Sync(few_.bodies);
    many_.scene->Sync(many_.bodies);
    ExpectSamePicture([](ModelScene&) {}, "back", false);
    // Fewer than it takes for groups
    many_.scene->Sync(few_.bodies);
    EXPECT_LE(Differences(few_.Draw(), many_.Draw()), 90);
    EXPECT_GE(many_.DrawnProps(), 2 * kShown);
}

TEST_F(ManyBodiesTest, BodiesInGroupsArePicked) {
    (void)few_.Draw();
    (void)many_.Draw();
    int hits = 0;
    for (int x = 30; x < 280; x += 25) {
        for (int y = 30; y < 280; y += 25) {
            const auto wanted = few_.scene->Pick(x, y);
            const auto got = many_.scene->Pick(x, y);
            EXPECT_EQ(wanted.bodyId, got.bodyId);
            EXPECT_EQ(wanted.subId, got.subId);
            hits += got.bodyId.empty() ? 0 : 1;
        }
    }
    EXPECT_GT(hits, 10);
}

TEST(FaceActorTest, ItsBoxFollowsAnotherOrAChangedMesh) {
    const auto mesh = [](double size) {
        vtkNew<vtkPoints> points;
        points->InsertNextPoint(0.0, 0.0, 0.0);
        points->InsertNextPoint(size, 0.0, 0.0);
        points->InsertNextPoint(0.0, size, 0.0);
        vtkNew<vtkCellArray> triangles;
        triangles->InsertNextCell({0, 1, 2});
        auto made = vtkSmartPointer<vtkPolyData>::New();
        made->SetPoints(points);
        made->SetPolys(triangles);
        return made;
    };
    vtkNew<viewport::FaceActor> actor;
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(mesh(10.0));
    actor->SetMapper(mapper);
    actor->SetGrouped(true);
    EXPECT_DOUBLE_EQ(actor->GetBounds()[1], 10.0);
    const auto larger = mesh(20.0);
    mapper->SetInputData(larger);
    EXPECT_DOUBLE_EQ(actor->GetBounds()[1], 20.0);
    larger->GetPoints()->SetPoint(1, 30.0, 0.0, 0.0);
    larger->GetPoints()->Modified();
    EXPECT_DOUBLE_EQ(actor->GetBounds()[1], 30.0);
    vtkNew<vtkMatrix4x4> place;
    place->SetElement(0, 3, 5.0);
    actor->SetUserMatrix(place);
    EXPECT_DOUBLE_EQ(actor->GetBounds()[1], 35.0);
    vtkNew<vtkPolyDataMapper> other;
    other->SetInputData(mesh(1.0));
    actor->SetMapper(other);
    EXPECT_DOUBLE_EQ(actor->GetBounds()[1], 6.0);
}

TEST(SharedTrianglesTest, CopiesHaveTheSizeOfAPartThatIsMeshedAlone) {
    const BodyGeometry part = Part();
    vtkNew<vtkRenderer> renderer;
    vtkNew<vtkRenderWindow> window;
    window->SetOffScreenRendering(1);
    window->AddRenderer(renderer);
    ModelScene scene(renderer);
    std::vector<BodyGeometry> bodies;
    for (int i = 0; i < 3; ++i) {
        const auto place = document::PlaceFromAngles({30.0 * i, 5.0, 0.0}, {10.0, 40.0 * i, 0.0});
        BodyGeometry copy = part;
        copy.id = "copy_" + std::to_string(i);
        copy.shape = kernel::PlaceCopy(part.shape, place).value;
        bodies.push_back(copy);
        BodyGeometry alone = part;
        alone.id = "alone_" + std::to_string(i);
        alone.shape = kernel::PlaceOnFrame(part.shape, place).value;
        bodies.push_back(alone);
    }
    std::vector<BodyGeometry> prepared = bodies;
    viewport::PrepareForDisplay(prepared);
    for (const auto& body : prepared) {
        EXPECT_TRUE(body.display) << body.id;
    }
    for (const auto& given : {bodies, prepared}) {
        scene.Sync({});
        scene.Sync(given);
        vtkCellArray* triangles = nullptr;
        for (int i = 0; i < 3; ++i) {
            vtkActor* copy = scene.BodyActor("copy_" + std::to_string(i));
            vtkActor* alone = scene.BodyActor("alone_" + std::to_string(i));
            ASSERT_NE(copy, nullptr);
            ASSERT_NE(alone, nullptr);
            std::array<double, 6> a{};
            std::array<double, 6> b{};
            copy->GetBounds(a.data());
            alone->GetBounds(b.data());
            for (std::size_t n = 0; n < a.size(); ++n) {
                EXPECT_NEAR(a[n], b[n], 0.05);
            }
            copy->GetMapper()->Update();
            alone->GetMapper()->Update();
            auto* mesh = vtkPolyData::SafeDownCast(copy->GetMapper()->GetInput());
            auto* meshAlone = vtkPolyData::SafeDownCast(alone->GetMapper()->GetInput());
            ASSERT_NE(mesh, nullptr);
            ASSERT_NE(meshAlone, nullptr);
            EXPECT_EQ(mesh->GetNumberOfPolys(), meshAlone->GetNumberOfPolys());
            ASSERT_NE(mesh->GetPointData()->GetNormals(), nullptr);
            for (vtkIdType p = 0; p < mesh->GetNumberOfPoints(); p += 7) {
                std::array<double, 3> normal{};
                mesh->GetPointData()->GetNormals()->GetTuple(p, normal.data());
                EXPECT_NEAR(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2], 1.0, 1.0e-4);
            }
            triangles = triangles ? triangles : mesh->GetPolys();
            EXPECT_EQ(triangles, mesh->GetPolys()) << "The copies must not each keep their own.";
        }
    }
}

} // namespace
