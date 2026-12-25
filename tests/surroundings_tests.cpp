// The light that a finish gets from its surroundings, where VTK can't prepare them itself. These tests need OpenGL.
#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <gtest/gtest.h>

#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <array>
#include <memory>

using namespace spark3d;
using viewport::LightingPreset;

namespace {

constexpr std::array kLights{LightingPreset::StudioNeutral, LightingPreset::WarmShowroom, LightingPreset::HighContrastLab, LightingPreset::OutdoorHdri};

double Gray(double red, double green, double blue) {
    return 0.30 * red + 0.59 * green + 0.11 * blue;
}

class SurroundingsTest : public ::testing::Test {
protected:
    SurroundingsTest() {
        document::FeatureNode box;
        box.type = document::FeatureType::Box;
        box.parameters = {{"dx", 100.0}, {"dy", 100.0}, {"dz", 100.0}};
        EXPECT_TRUE(session_.AddFeature(box).ok);
        window_->SetOffScreenRendering(1);
        window_->SetMultiSamples(0);
        window_->SetSize(200, 200);
        window_->AddRenderer(renderer_);
        renderer_->SetBackground(1.0, 1.0, 1.0);
        scene_ = std::make_unique<viewport::ModelScene>(renderer_);
        scene_->Sync(viewport::CaptureBodies(session_));
        scene_->SetStandardView(viewport::StandardView::Isometric);
        scene_->FitAll();
    }

    /// The mean color of a small square in the picture, each part from 0 to 1.
    std::array<double, 3> ColorAt(int x, int y) {
        window_->Render();
        vtkNew<vtkUnsignedCharArray> pixels;
        window_->GetPixelData(x - 3, y - 3, x + 3, y + 3, 0, pixels);
        std::array<double, 3> sum{};
        for (vtkIdType i = 0; i < pixels->GetNumberOfValues(); ++i) {
            sum[static_cast<std::size_t>(i % 3)] += pixels->GetValue(i) / (255.0 * 49.0);
        }
        return sum;
    }

    /// The faces to the left, to the right and on top
    std::array<std::array<double, 3>, 3> Faces() { return {ColorAt(70, 80), ColorAt(130, 80), ColorAt(100, 135)}; }

    document::DocumentSession session_;
    vtkNew<vtkRenderWindow> window_;
    vtkNew<vtkRenderer> renderer_;
    std::unique_ptr<viewport::ModelScene> scene_;
};

} // namespace

TEST_F(SurroundingsTest, NoFinishIsBlackInAnyLight) {
    for (const auto light : kLights) {
        scene_->SetFinishLight(light);
        for (const auto& finish : viewport::GetMaterialPresets()) {
            ASSERT_TRUE(scene_->ApplyAppearance(finish.id));
            const double own = Gray(finish.baseColorRgb[0], finish.baseColorRgb[1], finish.baseColorRgb[2]);
            for (const auto& [red, green, blue] : Faces()) {
                EXPECT_GT(Gray(red, green, blue), 0.4 * own) << finish.id << " in light " << static_cast<int>(light);
            }
        }
    }
}

TEST_F(SurroundingsTest, AFinishKeepsItsColor) {
    scene_->SetFinishLight(LightingPreset::StudioNeutral);
    ASSERT_TRUE(scene_->ApplyAppearance("anodized_red"));
    for (const auto& [red, green, blue] : Faces()) {
        EXPECT_GT(red, 1.5 * green);
        EXPECT_GT(red, 1.5 * blue);
    }
    ASSERT_TRUE(scene_->ApplyAppearance("anodized_blue"));
    for (const auto& [red, green, blue] : Faces()) {
        EXPECT_GT(blue, 1.3 * red);
    }
}

TEST_F(SurroundingsTest, TheLightChangesAFinishAndPlainPartsStay) {
    scene_->SetFinishLight(LightingPreset::StudioNeutral);
    const auto plain = Faces();
    ASSERT_TRUE(scene_->ApplyAppearance("steel_machined"));
    const auto studio = Faces();
    scene_->SetFinishLight(LightingPreset::WarmShowroom);
    const auto warm = Faces();
    EXPECT_GT(warm[2][0] - warm[2][2], studio[2][0] - studio[2][2] + 0.05);
    scene_->SetFinishLight(LightingPreset::HighContrastLab);
    const auto contrast = [](const auto& faces) { return Gray(faces[2][0], faces[2][1], faces[2][2]) - Gray(faces[0][0], faces[0][1], faces[0][2]); };
    EXPECT_GT(contrast(Faces()), contrast(studio) + 0.02);
    ASSERT_TRUE(scene_->ApplyAppearance("default"));
    EXPECT_EQ(Faces(), plain);
}
