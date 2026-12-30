// Parts with a color of their own that are not bodies, such as the walls of a building. These tests need OpenGL.
#include "spark3d/viewport/model_scene.hpp"

#include <gtest/gtest.h>

#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace spark3d;
using viewport::ColoredPart;

namespace {

/// A square that lies flat at a height
ColoredPart Square(const char* id, float height, float from, float to, std::array<std::uint8_t, 3> color, double opacity) {
    ColoredPart part;
    part.id = id;
    part.points = {{from, from, height}, {to, from, height}, {to, to, height}, {from, to, height}};
    part.triangles = {{0, 1, 2}, {0, 2, 3}};
    part.color = color;
    part.opacity = opacity;
    return part;
}

class ColoredPartsTest : public ::testing::Test {
protected:
    ColoredPartsTest() {
        window_->SetOffScreenRendering(1);
        window_->SetMultiSamples(0);
        window_->SetSize(200, 200);
        window_->AddRenderer(renderer_);
        renderer_->SetBackground(1.0, 1.0, 1.0);
        scene_ = std::make_unique<viewport::ModelScene>(renderer_);
    }
    void Show(std::vector<ColoredPart> parts, std::vector<std::string> selected = {}) {
        scene_->SetColoredParts({std::make_shared<const std::vector<ColoredPart>>(std::move(parts)), std::move(selected)});
        scene_->SetStandardView(viewport::StandardView::Top);
        scene_->FitAll();
    }
    std::array<int, 3> ColorAt(int x, int y) {
        window_->Render();
        vtkNew<vtkUnsignedCharArray> pixel;
        window_->GetPixelData(x, y, x, y, 0, pixel);
        return {pixel->GetValue(0), pixel->GetValue(1), pixel->GetValue(2)};
    }

    vtkNew<vtkRenderWindow> window_;
    vtkNew<vtkRenderer> renderer_;
    std::unique_ptr<viewport::ModelScene> scene_;
};

} // namespace

TEST_F(ColoredPartsTest, TheyAreDrawnAndPicked) {
    Show({Square("floor", 0, 0, 100, {40, 90, 200}, 1.0)});
    const auto [red, green, blue] = ColorAt(100, 100);
    EXPECT_GT(blue, red + 60);
    EXPECT_EQ(scene_->ColoredPartAt(100, 100), "floor");
    EXPECT_EQ(scene_->ColoredPartAt(1, 1), "");
    Show({});
    EXPECT_EQ(ColorAt(100, 100), (std::array<int, 3>{255, 255, 255}));
    EXPECT_EQ(scene_->ColoredPartAt(100, 100), "");
}

TEST_F(ColoredPartsTest, TheNearestOneIsPickedAndTheSelectedOneChangesItsColor) {
    const std::vector<ColoredPart> parts{Square("low", 0, 0, 100, {40, 90, 200}, 1.0), Square("high", 50, 25, 75, {40, 90, 200}, 1.0)};
    Show(parts);
    EXPECT_EQ(scene_->ColoredPartAt(100, 100), "high");
    const auto plain = ColorAt(100, 100);
    Show(parts, {"high"});
    const auto selected = ColorAt(100, 100);
    EXPECT_GT(selected[0], plain[0] + 60) << "orange";
}

TEST_F(ColoredPartsTest, GlassShowsWhatIsBehindIt) {
    Show({Square("low", 0, 0, 100, {200, 40, 40}, 1.0), Square("glass", 50, 25, 75, {60, 120, 220}, 0.3)});
    const auto through = ColorAt(100, 100);
    EXPECT_GT(through[0], through[2]) << "still red";
}
