#pragma once

#include "spark3d/render/scene.hpp"

#include <QImage>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace spark3d::ui::desktop {

struct PaintedBody {
    std::shared_ptr<const render::Mesh> mesh;
    render::Vec3f color;
};

/// Draws bodies without perspective and without the graphics card. Can be used on any thread.
class ShapePainter {
public:
    static constexpr int kFiner = 2; // Draw the picture this much larger and then make it smaller, for smooth edges.

    /// `size` is in pixels, and `toEye` points from the bodies to the one who looks at them.
    ShapePainter(int size, const render::Vec3f& toEye);
    /// Bodies keep their size when `toEye` changes, `zoom` times larger than the picture has room for from all sides. `x` and
    /// `y` move them right and down, as shares of the picture.
    void FixSize(float zoom, float x, float y);
    /// `marked` shows through the bodies in front of it.
    [[nodiscard]] QImage Paint(const std::vector<PaintedBody>& bodies, const std::vector<PaintedBody>& marked = {});

private:
    [[nodiscard]] std::size_t Count() const { return static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_); }
    [[nodiscard]] std::size_t At(int x, int y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(size_) + static_cast<std::size_t>(x); }
    /// X and Y in pixels from the upper left corner. Z grows towards the eye.
    [[nodiscard]] render::Vec3f Seen(const render::Vec3f& point) const;
    void Frame(const std::vector<PaintedBody>& bodies, const std::vector<PaintedBody>& marked);
    void Draw(const std::vector<PaintedBody>& bodies);
    void Triangle(const render::Mesh& mesh, const std::array<std::uint32_t, 3>& corners, const render::Vec3f& color);
    void Line(const render::Vec3f& from, const render::Vec3f& to);

    int size_;
    std::vector<float> depth_;
    QImage picture_;
    render::Vec3f toEye_;
    render::Vec3f right_;
    render::Vec3f up_;
    render::Vec3f light_;
    render::Vec3f middle_;
    float scale_ = 1.0F;
    float zoom_ = 0.0F; // 0 makes the bodies fill the picture.
    float x_ = 0.0F;
    float y_ = 0.0F;
};

} // namespace spark3d::ui::desktop
