// Threads that the 3D view draws on smooth faces. These tests need OpenGL.
#include "body_groups.hpp"
#include "thread_look.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <gtest/gtest.h>

#include <vtkActor.h>
#include <vtkFloatArray.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkProperty.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkShaderProperty.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <regex>
#include <set>
#include <string>
#include <vector>

using namespace spark3d;
using viewport::BodyGeometry;
using viewport::DisplayMode;
using viewport::ModelScene;

namespace {

constexpr int kSize = 240;

/// A scene in a window that nobody sees, looking along Y.
struct Stage {
    Stage() {
        window->SetOffScreenRendering(1);
        window->SetMultiSamples(0);
        window->SetSize(kSize, kSize);
        window->AddRenderer(renderer);
        renderer->SetBackground(1.0, 1.0, 1.0);
        scene = std::make_unique<ModelScene>(renderer);
    }

    void Look(double height, double size) {
        viewport::CameraState camera;
        camera.focalPoint = {0.0, 0.0, height};
        camera.position = {0.0, -300.0, height};
        camera.viewUp = {0.0, 0.0, 1.0};
        camera.parallelProjection = true;
        camera.parallelScale = size;
        scene->SetCamera(camera);
    }

    std::vector<int> Draw() {
        window->Render();
        vtkNew<vtkUnsignedCharArray> pixels;
        window->GetPixelData(0, 0, kSize - 1, kSize - 1, 0, pixels);
        std::vector<int> values;
        for (vtkIdType i = 0; i < pixels->GetNumberOfValues(); ++i) {
            values.push_back(pixels->GetValue(i));
        }
        return values;
    }

    vtkNew<vtkRenderWindow> window;
    vtkNew<vtkRenderer> renderer;
    std::unique_ptr<ModelScene> scene;
};

int Differences(const std::vector<int>& a, const std::vector<int>& b) {
    int count = 0;
    for (std::size_t i = 0; i + 2 < std::min(a.size(), b.size()); i += 3) {
        count += std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]) > 30 ? 1 : 0;
    }
    return count;
}

/// How often it gets darker again on the way up a column of pixels.
int Stripes(const std::vector<int>& picture, int column) {
    std::vector<int> along;
    for (int y = 0; y < kSize; ++y) {
        along.push_back(picture[static_cast<std::size_t>(3 * (y * kSize + column) + 1)]);
    }
    const auto [low, high] = std::minmax_element(along.begin(), along.end());
    const int middle = (*low + *high) / 2;
    int count = 0;
    for (std::size_t i = 1; i < along.size(); ++i) {
        count += along[i - 1] >= middle && along[i] < middle ? 1 : 0;
    }
    return count;
}

BodyGeometry Standard(const std::string& key, const std::string& id = "body_1") {
    document::ComponentLibrary library;
    const auto part = library.Load(key);
    EXPECT_TRUE(part->error.empty()) << part->error;
    return {id, part->shape, {}, {}, {}, part->threads};
}

vtkFloatArray* Places(const ModelScene& scene, const std::string& id) {
    auto* mesh = vtkPolyData::SafeDownCast(scene.BodyActor(id)->GetMapper()->GetInputDataObject(0, 0));
    return vtkArrayDownCast<vtkFloatArray>(mesh->GetPointData()->GetArray(viewport::kThreadPlaces));
}

TEST(ThreadLookTest, AScrewShowsEveryTurn) {
    Stage stage;
    const auto screw = Standard("library:iso-4017?size=M8&length=30");
    stage.scene->SetDisplayMode(DisplayMode::Shaded);
    stage.scene->Sync({screw});
    stage.Look(-15.0, 6.25); // Ten turns fit in.
    const auto threaded = stage.Draw();
    EXPECT_NEAR(Stripes(threaded, kSize / 2), 20, 2) << "a line on each side of the crest";
    auto smooth = screw;
    smooth.threads.clear();
    stage.scene->Sync({smooth});
    const auto plain = stage.Draw();
    EXPECT_LE(Stripes(plain, kSize / 2), 1);
    EXPECT_GT(Differences(threaded, plain), 5000);
    EXPECT_EQ(Places(*stage.scene, "body_1"), nullptr);
}

TEST(ThreadLookTest, TheThreadEndsWhereItShould) {
    Stage stage;
    stage.scene->Sync({Standard("library:iso-4014?size=M8&length=80")}); // 22 mm of thread, up from the tip at -80
    stage.scene->SetDisplayMode(DisplayMode::Shaded);
    stage.Look(-70.0, 6.25);
    EXPECT_NEAR(Stripes(stage.Draw(), kSize / 2), 20, 2);
    stage.Look(-30.0, 6.25);
    EXPECT_LE(Stripes(stage.Draw(), kSize / 2), 1) << "The shank is smooth";
}

TEST(ThreadLookTest, ACutThreadIsNotDrawnTwice) {
    Stage stage;
    stage.scene->Sync({Standard("library:iso-4017?size=M8&length=16&thread=modeled")});
    EXPECT_EQ(Places(*stage.scene, "body_1"), nullptr);
}

/// Shadows are textures of the bodies. With textures, VTK reads texture coordinates of one or two values itself, under
/// the same name as the thread. That is why the thread needs its three values.
TEST(ThreadLookTest, ThreadsAndShadowsShowTogether) {
    Stage stage;
    stage.scene->SetDisplayMode(DisplayMode::Shaded);
    stage.scene->Sync({Standard("library:iso-4017?size=M8&length=30")});
    stage.Look(-15.0, 6.25);
    const auto without = stage.Draw();
    auto wanted = stage.scene->CurrentGroundAndShadows();
    wanted.objectShadows = true;
    wanted.ambientShadows = true;
    stage.scene->SetGroundAndShadows(wanted);
    const auto shadowed = stage.Draw();
    EXPECT_NEAR(Stripes(shadowed, kSize / 2), 20, 2);
    EXPECT_GT(Differences(without, shadowed), 200) << "the shadows show";
    EXPECT_FALSE(stage.scene->BodyActor("body_1")->GetProperty()->GetAllTextures().empty());
}

/// On Android, VTK hands on only these values of a mesh. The tests draw with VTK for computers, which knows more.
TEST(ThreadLookTest, TheShadersReadOnlyWhatAndroidHandsOn) {
    Stage stage;
    stage.scene->Sync({Standard("library:iso-4017?size=M8&length=30")});
    auto* actor = stage.scene->BodyActor("body_1");
    auto* mesh = vtkPolyData::SafeDownCast(actor->GetMapper()->GetInputDataObject(0, 0));
    ASSERT_NE(mesh->GetPointData()->GetTCoords(), nullptr);
    EXPECT_STREQ(mesh->GetPointData()->GetTCoords()->GetName(), viewport::kThreadPlaces);
    const std::set<std::string> handedOn{"vertexMC", "normalMC", "scalarColor", "tangentMC", "tcoord", "colorTCoord"};
    const std::regex input(R"((?:^|\n)\s*in\s+\w+\s+(\w+)\s*;)");
    int inputs = 0;
    auto* shaders = actor->GetShaderProperty();
    for (int i = 0; i < shaders->GetNumberOfShaderReplacements(); ++i) {
        if (shaders->GetNthShaderReplacementTypeAsString(i) != "Vertex") {
            continue;
        }
        std::string name;
        std::string code;
        bool isFirst = false;
        bool isAll = false;
        shaders->GetNthShaderReplacement(i, name, isFirst, code, isAll);
        for (std::sregex_iterator found(code.begin(), code.end(), input), end; found != end; ++found) {
            ++inputs;
            EXPECT_TRUE(handedOn.contains((*found)[1].str())) << (*found)[1].str() << " would be 0 on Android";
        }
    }
    EXPECT_EQ(inputs, 1);
}

/// Along a helix the turns from the start and the way around stay together.
TEST(ThreadLookTest, PointsKnowTheirPlaceInTheThread) {
    for (const bool leftHanded : {false, true}) {
        Stage stage;
        auto screw = Standard("library:iso-4017?size=M8&length=30");
        ASSERT_EQ(screw.threads.size(), 1U);
        screw.threads[0].leftHanded = leftHanded;
        stage.scene->Sync({screw});
        auto* places = Places(*stage.scene, "body_1");
        ASSERT_NE(places, nullptr);
        auto* mesh = vtkPolyData::SafeDownCast(stage.scene->BodyActor("body_1")->GetMapper()->GetInputDataObject(0, 0));
        int onThread = 0;
        double first = -1.0;
        double all = -1.0;
        for (vtkIdType i = 0; i < places->GetNumberOfTuples(); ++i) {
            std::array<double, 3> at{};
            std::array<double, 3> p{};
            places->GetTuple(i, at.data());
            mesh->GetPoint(i, p.data());
            if (std::hypot(at[0], at[1]) < 0.5) {
                continue;
            }
            ++onThread;
            EXPECT_NEAR(std::hypot(p[0], p[1]), 4.0, 1.0e-3);
            const double turns = at[2] + (p[2] + 30.0) / 1.25;
            all = all < 0.0 ? turns : all;
            EXPECT_NEAR(turns, all, 1.0e-3) << "One turn less for each pitch up from the tip";
            // The same line of the groove in the model: up by one pitch for one turn, to the right or to the left
            const double way = p[2] / 1.25 - (leftHanded ? -1.0 : 1.0) * std::atan2(p[1], p[0]) / (2.0 * std::numbers::pi);
            const double drawn = -at[2] - std::atan2(at[1], at[0]) / (2.0 * std::numbers::pi);
            const double shift = way - drawn - std::floor(way - drawn);
            first = first < 0.0 ? shift : first;
            const double off = std::abs(shift - first);
            EXPECT_LT(std::min(off, 1.0 - off), 1.0e-3);
        }
        EXPECT_GT(onThread, 20);
    }
}

TEST(ThreadLookTest, ANoteOnAShaftShowsAndGoesAgain) {
    document::DocumentSession session;
    document::FeatureNode shaft;
    shaft.type = document::FeatureType::Cylinder;
    shaft.parameters = {{"radius", 5.0}, {"height", 30.0}};
    ASSERT_TRUE(session.AddFeature(shaft).ok);
    Stage stage;
    const auto sync = [&] { return stage.scene->Sync(viewport::CaptureBodies(session)); };
    (void)sync();
    const auto body = session.ListBodies().front().id;
    EXPECT_EQ(Places(*stage.scene, body), nullptr);
    document::FeatureNode thread;
    thread.type = document::FeatureType::Thread;
    thread.targetBodyId = body;
    for (const auto& face : session.ListFaces(body)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder) {
            thread.targetFaceId = face.id;
        }
    }
    thread.parameters = {{document::param::kPitch, 1.5}, {document::param::kLength, 15.0}};
    const auto added = session.AddFeature(thread);
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_EQ(sync().rebuilt, 1) << "The solid is the same, but it looks different";
    EXPECT_NE(Places(*stage.scene, body), nullptr);
    EXPECT_EQ(sync().rebuilt, 0);
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    EXPECT_EQ(sync().rebuilt, 1);
    EXPECT_EQ(Places(*stage.scene, body), nullptr);
}

TEST(ThreadLookTest, ManyScrewsLookLikeAFew) {
    Stage few;
    Stage many;
    const auto screw = Standard("library:iso-4017?size=M8&length=30");
    std::vector<BodyGeometry> bodies;
    for (int i = 0; i < static_cast<int>(viewport::BodyGroups::kFewest) + 10; ++i) {
        auto body = screw;
        body.id = "screw_" + std::to_string(i);
        const double beside = i < 4 ? 16.0 * i - 24.0 : 1000.0 + 16.0 * i;
        body.shape = kernel::PlaceCopy(screw.shape, document::PlaceFromAngles({beside, 0.0, 0.0}, {0.0, 0.0, 70.0 * i})).value;
        bodies.push_back(body);
    }
    many.scene->Sync(bodies);
    bodies.resize(4);
    few.scene->Sync(bodies);
    for (const auto mode : {DisplayMode::ShadedWithEdges, DisplayMode::Realistic, DisplayMode::Monochrome, DisplayMode::Watercolor,
                            DisplayMode::TechnicalIllustration, DisplayMode::SketchIllustration}) {
        for (Stage* stage : {&few, &many}) {
            stage->scene->SetDisplayMode(mode);
            stage->Look(-12.0, 32.0);
        }
        EXPECT_LE(Differences(few.Draw(), many.Draw()), 60) << static_cast<int>(mode);
    }
}

} // namespace
