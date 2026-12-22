#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/viewport/viewport_types.hpp"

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
    std::vector<std::string> hiddenBodies;
    std::vector<SelectionInfo> highlighted; // Drawn as if they were selected
    DisplayMode displayMode = DisplayMode::ShadedWithEdges;
};

/// Draws the model as the 3D view shows it, on a plain light blue background and without a window. One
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

} // namespace spark3d::viewport
