#pragma once

#include "part_fit.hpp"
#include "scene_state.hpp"
#include "screen_select.hpp"

#include <IVtkTools_ShapePicker.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <vtkSmartPointer.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::viewport {

/// Finds what the user points at.
class ScenePicker {
public:
    /// `scene` must outlive it.
    explicit ScenePicker(SceneState& scene);

    /// What a line of sight meets first behind the section plane.
    struct RayHit {
        SelectionInfo item; // Nothing for a cut surface
        double depth = 0.0; // From the eye, along the direction that the camera looks in
        bool any = false;
        gp_Pnt point;
    };

    void SetRadius(double pixels);
    void MakePickable(const BodyRenderEntry& entry);
    void Forget(const BodyRenderEntry& entry);

    /// See ModelScene::Pick.
    [[nodiscard]] SelectionInfo Pick(double x, double y, SelectionFilter filter);
    /// What a window on the screen selects. See ModelScene::ItemsInWindow.
    [[nodiscard]] std::vector<SelectionInfo> InWindow(const select::Window& window, bool touching, SelectionFilter wanted);
    /// Everything under a point of the screen. See ModelScene::ItemsUnder.
    [[nodiscard]] std::vector<SelectionInfo> Under(double x, double y, SelectionFilter wanted);
    RayHit CastRay(double x, double y, bool onlyMeshes) const;

private:
    friend class PlaceSearch; // Finds what lies at a place of the picture
    bool IsKept(double distance, const gp_Lin& ray);
    /// True when a face hides something that is this deep at a point of the screen. `corner` is a
    /// corner at that point, which its own faces do not hide.
    [[nodiscard]] bool IsBehindFace(double x, double y, double depth, const SelectionInfo* corner);
    /// The corner point of a body that is nearest to a point of the screen and can be seen, or nothing.
    [[nodiscard]] SelectionInfo PickCorner(double x, double y);
    /// The sketch whose lines are nearest to a point of the screen and not behind a body, or nothing.
    [[nodiscard]] SelectionInfo PickSketch(double x, double y);
    /// What a part of a line of sight meets first. It may start on a cut surface.
    RayHit CastRay(const gp_Lin& ray, double from, double to, bool isCut, bool onlyMeshes) const;
    [[nodiscard]] SelectionInfo ItemOf(const std::string& bodyId, const BodyRenderEntry& entry, int index, bool isFace) const;
    /// The picker does not know what is cut away or drawn at another place.
    [[nodiscard]] bool NeedsRay() const;
    /// The face or edge under a point, or nothing.
    [[nodiscard]] SelectionInfo PickKind(double x, double y, bool isFace);
    /// How far from the eye the picker found something, along the direction that the camera looks in.
    [[nodiscard]] double PickedDepth() const;
    RayHit PickFace(double x, double y);
    /// The point of an edge that is nearest to a point of the screen, and how deep it is there.
    [[nodiscard]] std::optional<std::pair<select::ScreenPoint, double>> NearestOnEdge(const SelectionInfo& edge, double x, double y);
    /// True for an edge near a point of the screen that lies behind a face.
    [[nodiscard]] bool IsCovered(const SelectionInfo& edge, double x, double y);
    // How far beside a corner or a line a pick may land, in framebuffer pixels. They are small targets.
    [[nodiscard]] double CornerReach() const { return 2.0 * scene_.pickRadius + 2.0; }
    [[nodiscard]] double LineReach() const { return scene_.pickRadius + 1.0; }
    [[nodiscard]] double SketchReach() const { return scene_.pickRadius + 2.0; }

    SceneState& scene_;
    vtkSmartPointer<IVtkTools_ShapePicker> picker_;
    PartFitter fitter_;
};

/// The parts of a body that can be picked. Makes them when they are first needed.
[[nodiscard]] const PickShapes& ShapesOf(BodyRenderEntry& entry);

} // namespace spark3d::viewport
