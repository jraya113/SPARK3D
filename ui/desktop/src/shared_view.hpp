#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QByteArray>

#include <array>
#include <map>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// One body of a view that opens in a web browser.
struct SharedPart {
    std::string name;
    kernel::Shape shape;
    kernel::Plane3 motion{}; // Where the origin and the axes of the model go
    std::array<double, 3> color{0.76, 0.80, 0.85};
    std::map<int, std::array<double, 3>> faces{}; // Faces with a color of their own, by index
};

/// The file that the page in services/pdm/web/viewer.js reads: triangles, edges and colors, and
/// where the camera is. It has no features, sizes or materials, so the model itself stays private.
[[nodiscard]] kernel::Result<QByteArray> WriteSharedView(const std::vector<SharedPart>& parts, const viewport::CameraState& camera);

} // namespace spark3d::ui::desktop
