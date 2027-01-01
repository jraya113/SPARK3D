#include "text_shape.hpp"

#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <gtest/gtest.h>
#include <vtkActor.h>
#include <vtkActorCollection.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

using namespace spark3d;

namespace {

double AreaOf(const viewport::TextShape& shape) {
    double area = 0.0;
    for (const auto& [a, b, c] : shape.triangles) {
        const auto& p = shape.points.at(static_cast<std::size_t>(a));
        const auto& q = shape.points.at(static_cast<std::size_t>(b));
        const auto& r = shape.points.at(static_cast<std::size_t>(c));
        area += 0.5 * std::abs((q.u - p.u) * (r.v - p.v) - (r.u - p.u) * (q.v - p.v));
    }
    return area;
}

/// Dark pixels of a note without a leader to its text, drawn on white.
int DarkPixels(const std::string& text) {
    vtkNew<vtkRenderWindow> window;
    window->SetOffScreenRendering(1);
    window->SetSize(400, 300);
    vtkNew<vtkRenderer> renderer;
    window->AddRenderer(renderer);
    renderer->SetBackground(1.0, 1.0, 1.0);
    viewport::ModelScene scene{renderer};
    drawing::ModelAnnotation note;
    note.id = 1;
    note.frame = {{1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}};
    note.at = {10.0, 0.0, 10.0};
    note.content = text;
    scene.SetAnnotations({note});
    scene.SetStandardView(viewport::StandardView::Front);
    scene.FitAll();
    window->Render();
    vtkNew<vtkUnsignedCharArray> pixels;
    window->GetPixelData(0, 0, 399, 299, 0, pixels);
    int dark = 0;
    for (vtkIdType i = 0; i < pixels->GetNumberOfTuples(); ++i) {
        dark += pixels->GetComponent(i, 0) < 100.0 ? 1 : 0;
    }
    return dark;
}

} // namespace

TEST(TextShapeTest, LettersHaveTheirSizeAndTheirHoles) {
    const auto heights = [](const char* letter) {
        const auto points = viewport::ShapeOfText(letter, 64, false).points;
        const auto isLower = [](const kernel::Vec2& a, const kernel::Vec2& b) { return a.v < b.v; };
        const auto [low, high] = std::minmax_element(points.begin(), points.end(), isLower);
        return points.empty() ? std::pair{0.0, 0.0} : std::pair{low->v, high->v};
    };
    EXPECT_NEAR(heights("H").first, 0.0, 0.5) << "It stands on the base line";
    EXPECT_NEAR(heights("H").second, 0.72 * 64.0, 3.0);
    EXPECT_LT(heights("g").first, -8.0);
    const double ring = AreaOf(viewport::ShapeOfText("O", 64, false));
    EXPECT_GT(ring, 300.0);
    EXPECT_LT(ring, 1000.0) << "The hole of the letter is filled";
}

TEST(TextShapeTest, EachLetterOfATextIsFilled) {
    const std::string text = "5 60° Ø12±0.1 R8 46% A&B@";
    double alone = 0.0;
    for (const std::string letter : {"5", "6", "0", "°", "Ø", "1", "2", "±", "0", ".", "1", "R", "8", "4", "6", "%", "A", "&", "B", "@"}) {
        const double area = AreaOf(viewport::ShapeOfText(letter, 64, false));
        EXPECT_GT(area, 5.0) << letter;
        alone += area;
    }
    EXPECT_NEAR(AreaOf(viewport::ShapeOfText(text, 64, false)), alone, 0.02 * alone);
    EXPECT_GT(AreaOf(viewport::ShapeOfText(text, 64, true)), 1.1 * alone) << "Bold";
}

TEST(TextShapeTest, ATextWithoutLettersHasNoShape) {
    EXPECT_TRUE(viewport::ShapeOfText("", 64, false).triangles.empty());
    EXPECT_TRUE(viewport::ShapeOfText(" ", 64, false).triangles.empty());
}

TEST(TextShapeTest, TextsOnTheModelAreDrawn) {
    EXPECT_GT(DarkPixels("HHHH"), DarkPixels(" ") + 200);
}

// VTK keeps one shift of the coordinates for an actor on Android, although it shifts lines and faces by different amounts.
TEST(TextShapeTest, LinesStayBesideTheShapesOnAndroid) {
    vtkNew<vtkRenderWindow> window;
    window->SetOffScreenRendering(1);
    vtkNew<vtkRenderer> renderer;
    window->AddRenderer(renderer);
    viewport::ModelScene scene{renderer};
    drawing::ModelAnnotation note;
    note.id = 1;
    note.frame = {{1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}};
    note.tip = {20.0, 0.0, 30.0};
    note.at = {50.0, 0.0, 70.0};
    note.content = std::string("Debur");
    scene.SetAnnotations({note});
    scene.FitAll();
    window->Render();
    int mixed = 0;
    auto* actors = renderer->GetActors();
    actors->InitTraversal();
    while (auto* actor = actors->GetNextActor()) {
        auto* mapper = vtkPolyDataMapper::SafeDownCast(actor->GetMapper());
        auto* data = mapper ? mapper->GetInput() : nullptr;
        if (data && data->GetNumberOfLines() > 0 && data->GetNumberOfPolys() > 0) {
            ++mixed;
            EXPECT_EQ(mapper->GetVBOShiftScaleMethod(), vtkPolyDataMapper::DISABLE_SHIFT_SCALE);
        }
    }
    EXPECT_EQ(mixed, 1) << "The note";
}
