#pragma once

// What the files of the tablet's bridge share.

#include "spark3d/ui/tablet/tablet_bridge.hpp"

#if defined(SPARK3D_HAS_QUICK_VTK)
#include "spark3d/ui/tablet/quick_vtk_viewport.hpp"
#endif

namespace spark3d::ui::tablet {

namespace detail {

struct DisplayName {
    const char* name;
    viewport::DisplayMode mode;
};

inline constexpr DisplayName kDisplayModes[] = {
    {"edges", viewport::DisplayMode::ShadedWithEdges},
    {"shaded", viewport::DisplayMode::Shaded},
    {"wireframe", viewport::DisplayMode::Wireframe},
};

[[nodiscard]] inline kernel::Vec3 Plus(const kernel::Vec3& a, const kernel::Vec3& b, double scale) {
    return {a.x + scale * b.x, a.y + scale * b.y, a.z + scale * b.z};
}

[[nodiscard]] inline double Dot(const kernel::Vec3& a, const kernel::Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// The box of the building in the view, if there is one.
[[nodiscard]] inline std::optional<kernel::BoundingBox> BuildingBox(const viewport::ViewportWidget* view) {
    return view ? view->ColoredPartsBox() : std::nullopt;
}

} // namespace detail

template <typename Change>
void TabletBridge::OnView(Change change) {
#if defined(SPARK3D_HAS_QUICK_VTK)
    // The sketch follows the camera of the shared viewport, which passes it on.
    if (quick_ && !(viewport_ && SketchOpen())) {
        change(*quick_);
        return;
    }
#endif
    if (viewport_) {
        change(*viewport_);
    }
}

template <typename Change>
void TabletBridge::OnEveryView(Change change) {
    OnView(change);
    if (quick_ && viewport_) {
        change(*viewport_);
    }
}

} // namespace spark3d::ui::tablet
