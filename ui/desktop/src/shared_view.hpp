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
    std::string body; // Its ID. It does not go into the file
    std::string name;
    kernel::Shape shape;
    kernel::Plane3 motion{}; // Where the origin and the axes of the model go
    std::array<double, 3> color{0.76, 0.80, 0.85};
    std::map<int, std::array<double, 3>> faces{}; // Faces with a color of their own, by index
};

class DesktopWorkspace;

/// The parts as the 3D view shows them: where they are, in their colors, and without the hidden ones.
class PartsToShare {
public:
    [[nodiscard]] static std::vector<SharedPart> Of(const DesktopWorkspace& workspace);
};

/// The file that services/pdm/web/scene.js reads: triangles, edges and colors, and
/// where the camera is. It has no features, sizes or materials, so the model itself stays private. `withFaces`
/// also says which triangles belong to which face.
[[nodiscard]] kernel::Result<QByteArray> WriteSharedView(const std::vector<SharedPart>& parts, const viewport::CameraState& camera,
                                                         bool withFaces = false);

} // namespace spark3d::ui::desktop
