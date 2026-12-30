// Parts with a color of their own that are not bodies, such as the walls of a building. These tests need OpenGL.
#include "part_window.hpp"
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
        viewport::ColoredPartList list;
        for (auto& part : parts) {
            list.push_back(std::make_shared<const ColoredPart>(std::move(part)));
        }
        Show(std::move(list), std::move(selected));
    }
    void Show(viewport::ColoredPartList list, std::vector<std::string> selected) {
        scene_->SetColoredParts({std::make_shared<const viewport::ColoredPartList>(std::move(list)), std::move(selected)});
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

TEST_F(ColoredPartsTest, AListWithMostlyTheSamePartsShowsTheNewOnes) {
    const auto low = std::make_shared<const ColoredPart>(Square("low", 0, 0, 100, {40, 90, 200}, 1.0));
    const auto high = std::make_shared<const ColoredPart>(Square("high", 50, 25, 75, {40, 90, 200}, 1.0));
    Show({low, high}, {});
    EXPECT_EQ(scene_->ColoredPartAt(100, 100), "high");
    Show({low, std::make_shared<const ColoredPart>(Square("moved", 50, 80, 95, {200, 90, 40}, 1.0))}, {});
    EXPECT_EQ(scene_->ColoredPartAt(100, 100), "low");
    Show({high, low}, {});
    EXPECT_EQ(scene_->ColoredPartAt(100, 100), "high");
}

TEST_F(ColoredPartsTest, GlassShowsWhatIsBehindIt) {
    Show({Square("low", 0, 0, 100, {200, 40, 40}, 1.0), Square("glass", 50, 25, 75, {60, 120, 220}, 0.3)});
    const auto through = ColorAt(100, 100);
    EXPECT_GT(through[0], through[2]) << "still red";
}

TEST_F(ColoredPartsTest, AWindowTakesThePartsInsideOrThoseItTouches) {
    viewport::ColoredPartList parts;
    for (const auto& part : {Square("left", 0, 0, 40, {}, 1.0), Square("right", 0, 60, 100, {}, 1.0), Square("above", 50, 0, 100, {}, 1.0)}) {
        parts.push_back(std::make_shared<const ColoredPart>(part));
    }
    // Seen from above, with one pixel for 1 mm and the origin at the bottom left
    viewport::CameraState camera;
    camera.position = {100, 100, 500};
    camera.focalPoint = {100, 100, 0};
    camera.viewUp = {0, 1, 0};
    camera.parallelProjection = true;
    camera.parallelScale = 100;
    const auto in = [&](viewport::PartWindow window, std::optional<kernel::Plane3> section = std::nullopt) { return viewport::PartsInWindow(parts, camera, 200, 200, window, section); };
    using Ids = std::vector<std::string>;
    EXPECT_EQ(in({{-5, 205}, {45, 155}, false}), Ids{"left"});
    EXPECT_EQ(in({{-5, 205}, {105, 95}, false}), (Ids{"left", "right", "above"}));
    EXPECT_EQ(in({{45, 155}, {30, 165}, true}), (Ids{"left", "above"}));
    EXPECT_EQ(in({{52, 148}, {48, 152}, true}), Ids{"above"}) << "inside a triangle, away from its lines";
    const kernel::Plane3 cut{{0, 0, 20}, {0, 0, 1}, {1, 0, 0}};
    EXPECT_EQ(in({{45, 155}, {30, 165}, true}, cut), Ids{"left"}) << "the one above is cut away";
}
