// The ripples that the 3D view draws on welds. These tests need OpenGL.
#include "bead_look.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "weld_document_fixture.hpp"

#include <gtest/gtest.h>

#include <vtkActor.h>
#include <vtkFloatArray.h>
#include <vtkIdList.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPNGWriter.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>
#include <vtkWindowToImageFilter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace spark3d;
using namespace spark3d::document;
using viewport::ModelScene;

namespace {

class BeadLookTest : public tests::WeldDocumentTest {
protected:
    void SetUp() override {
        window->SetOffScreenRendering(1);
        window->SetMultiSamples(0);
        window->SetSize(400, 300);
        window->AddRenderer(renderer);
        renderer->SetBackground(1.0, 1.0, 1.0);
        scene = std::make_unique<ModelScene>(renderer);
        scene->SetDisplayMode(viewport::DisplayMode::Shaded);
    }
    vtkPolyData* Mesh(const std::string& id) { return vtkPolyData::SafeDownCast(scene->BodyActor(id)->GetMapper()->GetInputDataObject(0, 0)); }
    vtkFloatArray* Places(const std::string& id) { return vtkArrayDownCast<vtkFloatArray>(Mesh(id)->GetPointData()->GetArray(viewport::kBeadPlaces)); }
    std::vector<int> Draw() {
        window->Render();
        vtkNew<vtkUnsignedCharArray> pixels;
        window->GetPixelData(0, 0, 399, 299, 0, pixels);
        std::vector<int> values;
        for (vtkIdType i = 0; i < pixels->GetNumberOfValues(); ++i) {
            values.push_back(pixels->GetValue(i));
        }
        if (const char* path = std::getenv("SPARK3D_TEST_PICTURE")) {
            vtkNew<vtkWindowToImageFilter> grab;
            grab->SetInput(window);
            vtkNew<vtkPNGWriter> writer;
            writer->SetFileName(path);
            writer->SetInputConnection(grab->GetOutputPort());
            writer->Write();
        }
        return values;
    }

    vtkNew<vtkRenderWindow> window;
    vtkNew<vtkRenderer> renderer;
    std::unique_ptr<ModelScene> scene;
};

TEST_F(BeadLookTest, ABeadAroundAPostHasRipplesOnItsOutside) {
    const auto plate = Box({-50, -50, -10}, {100, 100, 10});
    const auto post = Box({-20, -20, 0}, {40, 40, 50});
    const auto weld = Add(Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 8.0}, {param::kAllAround, 1.0}}));
    scene->Sync(viewport::CaptureBodies(session));
    EXPECT_EQ(Places(plate), nullptr);
    auto* places = Places(weld);
    ASSERT_NE(places, nullptr);
    auto* mesh = Mesh(weld);
    ASSERT_EQ(places->GetNumberOfTuples(), mesh->GetNumberOfPoints());
    int outside = 0;
    int inside = 0;
    for (vtkIdType i = 0; i < places->GetNumberOfTuples(); ++i) {
        std::array<double, 3> at{};
        places->GetTuple(i, at.data());
        (at[2] > 0.5 ? outside : inside) += 1;
    }
    EXPECT_GT(outside, 0);
    EXPECT_GT(inside, 0) << "the sides on the parts stay smooth";
    // No triangle runs back through all ripples, not even where the bead closes.
    for (vtkIdType cell = 0; cell < mesh->GetNumberOfCells(); ++cell) {
        vtkNew<vtkIdList> corners;
        mesh->GetCellPoints(cell, corners);
        double low = 1.0e9;
        double high = -1.0e9;
        for (vtkIdType i = 0; i < corners->GetNumberOfIds(); ++i) {
            low = std::min(low, places->GetComponent(corners->GetId(i), 0));
            high = std::max(high, places->GetComponent(corners->GetId(i), 0));
        }
        EXPECT_LT(high - low, 30.0); // One side has about 22.
    }
}

TEST_F(BeadLookTest, RipplesFollowTheirWeldWhenItsShapeStays) {
    const auto plate = Box({-50, -50, -10}, {100, 100, 10});
    const auto post = Box({-20, -20, 0}, {40, 40, 50});
    const auto weld = Add(Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 8.0}}));
    auto bodies = viewport::CaptureBodies(session);
    scene->Sync(bodies);
    ASSERT_NE(Places(weld), nullptr);
    EXPECT_EQ(scene->Sync(bodies).rebuilt, 0);
    for (auto& body : bodies) {
        body.bead.clear();
    }
    EXPECT_EQ(scene->Sync(bodies).rebuilt, 1);
    EXPECT_EQ(Places(weld), nullptr);
}

TEST_F(BeadLookTest, RipplesShowInThePicture) {
    const auto plate = Box({-50, -50, -10}, {100, 100, 10});
    const auto wall = Box({-40, 0, 0}, {80, 8, 40});
    const auto weld = Add(Weld(WeldKind::Fillet, wall, {0, -1, 0}, plate, {0, 0, 1}, {{param::kLeg, 8.0}}));
    const auto bodies = viewport::CaptureBodies(session);
    auto smooth = bodies;
    for (auto& body : smooth) {
        body.bead.clear();
    }
    scene->Sync(smooth);
    viewport::CameraState camera;
    camera.focalPoint = {0.0, -4.0, 4.0};
    camera.position = {-60.0, -150.0, 120.0};
    camera.viewUp = {0.0, 0.0, 1.0};
    camera.parallelProjection = true;
    camera.parallelScale = 30.0;
    scene->SetCamera(camera);
    EXPECT_EQ(Places(weld), nullptr);
    const auto plain = Draw();
    scene->Sync({}); // So that the scene makes the bead again
    scene->Sync(bodies);
    EXPECT_NE(Places(weld), nullptr);
    scene->SetCamera(camera);
    const auto rippled = Draw();
    int changed = 0;
    for (std::size_t i = 0; i < std::min(rippled.size(), plain.size()); i += 3) {
        changed += std::abs(rippled[i] - plain[i]) > 10 ? 1 : 0;
    }
    EXPECT_GT(changed, 1500);
}

} // namespace
