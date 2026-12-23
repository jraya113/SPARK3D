// Pictures of the model that are drawn without a window. They need OpenGL.
#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/render_image.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace spark3d;
using viewport::Picture;
using viewport::PictureOptions;
using viewport::PicturePainter;

namespace {

document::FeatureNode Box(const std::string& id, double x) {
    document::FeatureNode box;
    box.type = document::FeatureType::Box;
    box.outputBodyId = id;
    box.origin = {x, 0.0, 0.0};
    box.parameters = {{"dx", 20.0}, {"dy", 20.0}, {"dz", 20.0}};
    return box;
}

std::array<int, 3> At(const Picture& picture, int x, int y) {
    const auto i = static_cast<std::size_t>(y * picture.width + x) * 3;
    return {picture.rgb.at(i), picture.rgb.at(i + 1), picture.rgb.at(i + 2)};
}

TEST(RenderImageTest, DrawsTheModelInTheMiddleOfThePicture) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = 201; // Rows of this width show whether the pixels have gaps.
    options.height = 150;
    options.view = viewport::StandardView::Front;
    const auto picture = painter.Draw(session, options);
    ASSERT_TRUE(picture) << picture.error;
    EXPECT_EQ(picture.value.rgb.size(), 201u * 150u * 3u);
    const auto background = At(picture.value, 0, 0);
    EXPECT_EQ(At(picture.value, 200, 149), background);
    EXPECT_NE(At(picture.value, 100, 75), background);
}

TEST(RenderImageTest, HasABackgroundAndAnAppearance) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = 100;
    options.height = 100;
    options.top = {1.0, 0.0, 0.0};
    options.bottom = {0.0, 0.0, 1.0};
    const auto plain = painter.Draw(session, options);
    ASSERT_TRUE(plain) << plain.error;
    EXPECT_GT(At(plain.value, 0, 0)[0], 240);
    EXPECT_GT(At(plain.value, 0, 99)[2], 240);
    options.appearance = "brushed_stainless";
    const auto copper = painter.Draw(session, options);
    ASSERT_TRUE(copper) << copper.error;
    EXPECT_NE(At(copper.value, 50, 50), At(plain.value, 50, 50));
    EXPECT_EQ(At(copper.value, 0, 0), At(plain.value, 0, 0));
    options.appearance = "no such thing";
    EXPECT_FALSE(painter.Draw(session, options));
}

TEST(RenderImageTest, TheCenterMarkIsDrawnOverTheModel) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = options.height = 100;
    options.view = viewport::StandardView::Front;
    const auto plain = painter.Draw(session, options);
    ASSERT_TRUE(plain) << plain.error;
    options.centerMark = kernel::Vec3{10.0, 10.0, 10.0}; // Inside the box
    const auto marked = painter.Draw(session, options);
    ASSERT_TRUE(marked) << marked.error;
    EXPECT_LT(At(marked.value, 53, 46)[0], 60); // The quarter at the top right is dark,
    EXPECT_GT(At(marked.value, 46, 46)[0], 240); // the one at the top left is white.
    EXPECT_EQ(At(marked.value, 65, 50), At(plain.value, 65, 50));
    options.centerMark.reset();
    const auto again = painter.Draw(session, options);
    EXPECT_EQ(again.value.rgb, plain.value.rgb);
}

TEST(RenderImageTest, TurnsAndZoomsTheView) {
    viewport::CameraState camera;
    camera.focalPoint = {10.0, 0.0, 5.0};
    camera.position = {10.0, -100.0, 5.0}; // From the front
    const auto turned = viewport::TurnedAndZoomed(camera, 90.0, 2.0);
    // The model turns counterclockwise, so its left side comes to the front.
    EXPECT_NEAR(turned.position[0], -40.0, 1e-9);
    EXPECT_NEAR(turned.position[1], 0.0, 1e-9);
    EXPECT_NEAR(turned.position[2], 5.0, 1e-9);
    EXPECT_NEAR(turned.parallelScale, camera.parallelScale / 2.0, 1e-9);
    EXPECT_NEAR(turned.viewUp[2], 1.0, 1e-9);
}

TEST(RenderImageTest, FollowsTheDocumentAndTheOptions) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = 200;
    options.height = 150;
    options.view = viewport::StandardView::Front;
    ASSERT_TRUE(painter.Draw(session, options).ok);
    // Two boxes with a gap in the middle of the picture.
    ASSERT_TRUE(session.AddFeature(Box("body_2", 60.0)).ok);
    const auto both = painter.Draw(session, options);
    ASSERT_TRUE(both) << both.error;
    const auto background = At(both.value, 0, 0);
    EXPECT_EQ(At(both.value, 100, 75), background);
    options.exploded = {{"body_2", {{-30.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}};
    EXPECT_NE(painter.Draw(session, options).value.rgb, both.value.rgb);
    options.exploded.clear();
    EXPECT_EQ(painter.Draw(session, options).value.rgb, both.value.rgb) << "the parts are together again";
    options.hiddenBodies = {"body_2"};
    const auto one = painter.Draw(session, options);
    ASSERT_TRUE(one) << one.error;
    EXPECT_NE(At(one.value, 100, 75), background) << "only the visible body is framed";
    options.highlighted = {{viewport::SelectionKind::Body, "body_1", {}, -1, {}}};
    EXPECT_NE(painter.Draw(session, options).value.rgb, one.value.rgb);
    options.width = 100000;
    EXPECT_FALSE(painter.Draw(session, options).ok);
}

/// A box of 20 mm from the front, 200 x 150 pixels.
PictureOptions FromTheFront() {
    PictureOptions options;
    options.width = 200;
    options.height = 150;
    options.view = viewport::StandardView::Front;
    return options;
}

TEST(RenderImageTest, EveryVisualStyleLooksDifferent) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = 200;
    options.height = 150;
    std::vector<std::vector<std::uint8_t>> seen;
    using viewport::DisplayMode;
    for (const auto mode : {DisplayMode::ShadedWithEdges, DisplayMode::Shaded, DisplayMode::Wireframe, DisplayMode::Realistic,
                            DisplayMode::ShadedWithHiddenEdges, DisplayMode::WireframeWithHiddenEdges,
                            DisplayMode::WireframeVisibleEdges, DisplayMode::Monochrome, DisplayMode::Watercolor,
                            DisplayMode::SketchIllustration, DisplayMode::TechnicalIllustration}) {
        options.displayMode = mode;
        const auto picture = painter.Draw(session, options);
        ASSERT_TRUE(picture) << picture.error;
        EXPECT_EQ(std::count(seen.begin(), seen.end(), picture.value.rgb), 0) << static_cast<int>(mode);
        seen.push_back(picture.value.rgb);
    }
    options.displayMode = DisplayMode::Monochrome;
    const auto gray = painter.Draw(session, options);
    const auto middle = At(gray.value, 100, 60);
    EXPECT_NEAR(middle[0], middle[2], 6);
    // The first style again, to see that the others leave nothing behind.
    options.displayMode = DisplayMode::ShadedWithEdges;
    EXPECT_EQ(painter.Draw(session, options).value.rgb, seen.front());
}

TEST(RenderImageTest, SectionsLeaveAHalfAQuarterOrThreeQuarters) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    auto options = FromTheFront();
    const auto whole = painter.Draw(session, options);
    ASSERT_TRUE(whole) << whole.error;
    const auto background = At(whole.value, 1, 75);
    const auto shown = [&](viewport::SectionView::Kind kind) {
        viewport::SectionView view;
        view.kind = kind;
        view.first = {{10.0, 10.0, 10.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}; // Cuts away the right half
        view.second = kernel::Plane3{{10.0, 10.0, 10.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}; // And the upper one
        options.sectionView = view;
        const auto picture = painter.Draw(session, options);
        EXPECT_TRUE(picture) << picture.error;
        std::array<bool, 4> quarters{}; // Upper left, upper right, lower left, lower right
        for (std::size_t i = 0; i < 4; ++i) {
            quarters[i] = At(picture.value, i % 2 == 0 ? 85 : 115, i < 2 ? 60 : 90) != background;
        }
        return quarters;
    };
    using Kind = viewport::SectionView::Kind;
    EXPECT_EQ(shown(Kind::Half), (std::array<bool, 4>{true, false, true, false}));
    EXPECT_EQ(shown(Kind::Quarter), (std::array<bool, 4>{false, false, true, false}));
    EXPECT_EQ(shown(Kind::ThreeQuarter), (std::array<bool, 4>{true, false, true, true}));
}

TEST(RenderImageTest, GroundAndShadowsAreDrawnBelowAndOnTheModel) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = 200;
    options.height = 150;
    const auto plain = painter.Draw(session, options);
    ASSERT_TRUE(plain) << plain.error;
    for (const auto value : {&viewport::GroundAndShadows::ground, &viewport::GroundAndShadows::reflections,
                             &viewport::GroundAndShadows::groundShadow}) {
        options.groundAndShadows = {};
        options.groundAndShadows.*value = true;
        const auto picture = painter.Draw(session, options);
        ASSERT_TRUE(picture) << picture.error;
        EXPECT_NE(picture.value.rgb, plain.value.rgb);
    }
    options.groundAndShadows = {};
    EXPECT_EQ(painter.Draw(session, options).value.rgb, plain.value.rgb);
    options.groundAndShadows.ground = true;
    options.view = viewport::StandardView::Bottom;
    auto below = options;
    below.groundAndShadows = {};
    EXPECT_EQ(painter.Draw(session, options).value.rgb, painter.Draw(session, below).value.rgb) << "never hides the model";
}

TEST(RenderImageTest, OnePartThrowsAShadowOntoAnother) {
    document::DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Box("body_1", 0.0)).ok);
    auto plate = Box("body_2", -30.0);
    plate.origin.y = -30.0;
    plate.origin.z = -5.0;
    plate.parameters = {{"dx", 80.0}, {"dy", 80.0}, {"dz", 5.0}};
    ASSERT_TRUE(session.AddFeature(plate).ok);
    PicturePainter painter;
    PictureOptions options;
    options.width = 200;
    options.height = 150;
    options.displayMode = viewport::DisplayMode::Shaded;
    options.view = viewport::StandardView::Top;
    const auto plain = painter.Draw(session, options);
    ASSERT_TRUE(plain) << plain.error;
    const auto darker = [&](const viewport::GroundAndShadows& wanted) {
        options.groundAndShadows = wanted;
        const auto picture = painter.Draw(session, options);
        EXPECT_TRUE(picture) << picture.error;
        int count = 0;
        for (std::size_t i = 0; i < picture.value.rgb.size(); i += 3) {
            count += picture.value.rgb[i] + 15 < plain.value.rgb[i] ? 1 : 0;
        }
        return count;
    };
    viewport::GroundAndShadows object;
    object.objectShadows = true;
    EXPECT_GT(darker(object), 100);
    viewport::GroundAndShadows ambient;
    ambient.ambientShadows = true;
    EXPECT_GT(darker(ambient), 100);
}

} // namespace
