#pragma once

#include "area_layer.hpp"
#include "scene_body.hpp"
#include "screen_select.hpp"
#include "section_planes.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace spark3d::viewport {

/// What the scene shows now. Its parts, such as the picker and the highlight, read it.
struct SceneState {
    vtkSmartPointer<vtkRenderer> renderer;
    std::unordered_map<std::string, BodyRenderEntry> bodies;
    std::unordered_set<std::string> hidden; // Those that the user hides, and surfaces when none are shown
    ObjectVisibility kinds;
    std::unordered_map<std::string, gp_Trsf> shifted; // Where bodies are drawn, from their own place
    std::vector<BodyRenderEntry> preview;
    std::vector<std::string> ghosts;
    std::unique_ptr<AreaLayer> areas;
    std::vector<SketchGeometry> sketches;
    std::string openSketch;
    SectionPlanes section;
    bool hasStandIn = false; // In place of the bodies
    double pickRadius = 2.0;
    SceneStyle style = SceneStyle::Backdrop;
    DisplayMode displayMode = DisplayMode::ShadedWithEdges;

    [[nodiscard]] bool IsHidden(const std::string& bodyId) const;
    /// Where a body is drawn when that is not its own place, or null.
    [[nodiscard]] const gp_Trsf* ShiftOf(const std::string& bodyId) const;
    /// Where a corner point of a body is drawn.
    [[nodiscard]] std::optional<Point> CornerPoint(const SelectionInfo& item) const;
    /// The sketch with this ID when it is drawn, or null.
    [[nodiscard]] const SketchGeometry* DrawnSketch(const std::string& id) const;
    [[nodiscard]] TopoDS_Shape ShapeOf(const SelectionInfo& item) const;
    /// The bodies that are drawn, in alphabetical order.
    [[nodiscard]] std::vector<std::string> ShownBodies() const;
    /// Whether what lies behind a face is in the picture too.
    [[nodiscard]] bool SeesThrough() const;
    /// How the camera brings the model to the screen now.
    [[nodiscard]] select::View CurrentView() const;
    [[nodiscard]] gp_Pnt WorldAt(double x, double y, double z) const;
};

} // namespace spark3d::viewport
