// Pictures of the model that are drawn without a window. They need OpenGL.
#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/render_image.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>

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
    options.hiddenBodies = {"body_2"};
    const auto one = painter.Draw(session, options);
    ASSERT_TRUE(one) << one.error;
    EXPECT_NE(At(one.value, 100, 75), background) << "only the visible body is framed";
    options.highlighted = {{viewport::SelectionKind::Body, "body_1", {}, -1, {}}};
    EXPECT_NE(painter.Draw(session, options).value.rgb, one.value.rgb);
    options.width = 100000;
    EXPECT_FALSE(painter.Draw(session, options).ok);
}

} // namespace
