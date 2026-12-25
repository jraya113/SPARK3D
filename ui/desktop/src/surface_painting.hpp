#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/inspection/surface_checks.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#if defined(SPARK3D_HAS_PRESENTATION)
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QColor>
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

/// What the checks share that color a body.
namespace spark3d::ui::desktop {

using Color = std::array<std::uint8_t, 3>;

inline constexpr Color kCavity{74, 144, 217};
inline constexpr Color kCore{122, 96, 190};
inline constexpr Color kWarning{240, 190, 48};
inline constexpr Color kBad{214, 52, 52};
inline constexpr Color kGood{96, 176, 128};
inline constexpr Color kInside{40, 70, 200};

/// Green up to `good`, then yellow to red outside, and light to dark blue inside. The color is full at `most`.
[[nodiscard]] inline Color DeviationColor(double distance, double good, double most) {
    constexpr Color kNearlyOut{240, 214, 70}, kNearlyIn{90, 200, 220};
    const double away = std::abs(distance);
    if (away <= good) {
        return kGood;
    }
    const double t = std::min(1.0, (away - good) / (most - good));
    const Color &from = distance > 0.0 ? kNearlyOut : kNearlyIn, &to = distance > 0.0 ? kBad : kInside;
    Color color{};
    for (std::size_t i = 0; i < color.size(); ++i) {
        color[i] = static_cast<std::uint8_t>(from[i] + t * (to[i] - from[i]));
    }
    return color;
}

/// The triangles of a body. Fails in a build without the exports, which make them.
[[nodiscard]] inline kernel::Result<inspection::Surface> SurfaceOf(const kernel::Shape& shape) {
    using Out = kernel::Result<inspection::Surface>;
#if defined(SPARK3D_HAS_PRESENTATION)
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(shape);
    if (!box) {
        return Out::Failure(box.error);
    }
    const double size = std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()});
    auto mesh = io::IoPipeline::TessellateShape(shape, std::max(size / 2000.0, 1.0e-3), 0.15);
    if (!mesh) {
        return Out::Failure(mesh.error);
    }
    return Out::Success({std::move(mesh.value.positions), std::move(mesh.value.triangles)});
#else
    static_cast<void>(shape);
    return Out::Failure("This build cannot check surfaces, because it has no mesh export");
#endif
}

[[nodiscard]] inline QString Legend(const Color& color, const QString& text) {
    return QStringLiteral("<span style=\"color:%1\">&#9632;</span> %2")
        .arg(QColor(color[0], color[1], color[2]).name(), text.toHtmlEscaped());
}

[[nodiscard]] inline QString Percent(double share) {
    // A small spot must not read as none.
    return share > 0.0 && share < 0.001 ? QStringLiteral("< 0.1 %") : QStringLiteral("%1 %").arg(100.0 * share, 0, 'f', 1);
}

[[nodiscard]] inline viewport::Painting Paint(const inspection::Surface& surface, const std::function<Color(std::size_t)>& colorOf) {
    viewport::Painting painting{surface.points, surface.triangles, {}};
    painting.colors.reserve(surface.triangles.size());
    for (std::size_t i = 0; i < surface.triangles.size(); ++i) {
        painting.colors.push_back(colorOf(i));
    }
    return painting;
}

/// Follows the picked body, so that its triangles are only made once.
struct CheckedBody {
    std::string id;
    kernel::Result<inspection::Surface> surface;

    void Follow(const document::ICommandSession& session, const PickField& field) {
        const std::string wanted = field.items.empty() ? std::string() : field.BodyId();
        if (wanted == id) {
            return;
        }
        id = wanted;
        const auto shape = session.GetBodyShape(id);
        surface = shape ? SurfaceOf(shape.value) : kernel::Result<inspection::Surface>::Failure(shape.error);
    }
};

} // namespace spark3d::ui::desktop
