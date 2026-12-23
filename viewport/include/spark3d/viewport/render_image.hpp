#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::viewport {

/// 8 bits each of red, green and blue per pixel, from the top left, without gaps between rows.
struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgb;
};

struct PictureOptions {
    int width = 1024;
    int height = 768;
    StandardView view = StandardView::Isometric;
    bool perspective = false;               // For `view`. Without it, parallel edges stay parallel
    std::optional<CameraState> camera;      // In place of `view`
    std::optional<kernel::Plane3> section;  // See ModelScene::SetSection
    std::optional<SectionView> sectionView; // In place of `section`
    std::vector<std::string> hiddenBodies;
    std::vector<BodyShift> exploded;        // See ModelScene::SetExplodedView
    bool trails = true;                     // Lines of the exploded view
    std::vector<SelectionInfo> highlighted; // Drawn as if they were selected
    DisplayMode displayMode = DisplayMode::ShadedWithEdges;
    GroundAndShadows groundAndShadows;
    std::string appearance;                 // See ModelScene::ApplyAppearance
    std::vector<BodyLook> looks;           // See ModelScene::SetBodyLooks
    std::optional<kernel::Vec3> centerMark; // See ModelScene::SetCenterMark
    std::array<double, 3> top{0.74, 0.79, 0.86};    // The background, from 0 to 1 for red, green and
    std::array<double, 3> bottom{0.74, 0.79, 0.86}; // blue. A face that the light hits head-on is white
};

/// Draws the model as the 3D view shows it, without a window. One
/// painter can draw many pictures, which saves preparing the bodies again. Needs OpenGL, and all
/// calls have to come from the same thread. Has no Qt dependency.
class PicturePainter {
public:
    PicturePainter();
    ~PicturePainter();
    PicturePainter(const PicturePainter&) = delete;
    PicturePainter& operator=(const PicturePainter&) = delete;

    [[nodiscard]] kernel::Result<Picture> Draw(const document::ICommandSession& session, const PictureOptions& options);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The view after the model has turned counterclockwise, as seen from above, around the upright axis
/// through the middle of the view. With a zoom of 2 it looks twice as large.
[[nodiscard]] CameraState TurnedAndZoomed(const CameraState& camera, double degrees, double zoom);

} // namespace spark3d::viewport
