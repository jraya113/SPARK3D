#pragma once

#include "render_parts.hpp"
#include "render_settings.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/picture_places.hpp"
#include "spark3d/bim/sun_position.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// The building of a document as the photorealistic pictures show it: one body, whose faces are the pieces of the
/// building that look the same everywhere, such as the frame of a window
struct RenderBuilding {
    kernel::BoundingBox bounds;
    std::shared_ptr<const render::Mesh> mesh;
    std::vector<std::string> faces;         // IDs
    std::vector<RenderPart> parts;          // The levels, and the parts on them
    std::vector<render::Material> looks;
    std::vector<int> lookOf;                // By face, in `looks`
    double ground = 0.0;                    // Its height, in millimeters
    std::function<double(double x, double y)> heightAt; // Of a ground that isn't flat, in meters
    std::vector<bim::EyePlace> places;
    std::optional<bim::SitePlace> site;
};
inline constexpr const char* kBuildingBody = "@building";

struct RenderBuildingFilter {
    std::set<std::string> hiddenLevels;
    std::set<bim::IfcDiscipline> hiddenTrades;
};
/// Null when nothing of the building is shown.
[[nodiscard]] std::shared_ptr<const RenderBuilding> MakeRenderBuilding(const bim::IfcDocument& building, const RenderBuildingFilter& filter);

/// What a picture of a building starts with: sun and sky, grass, a few trees and automatic brightness
[[nodiscard]] RenderSettings BuildingRenderSettings();

/// Where the sun of the settings stands over the building. Empty when its place on earth isn't known.
[[nodiscard]] std::optional<bim::SunAngles> SunOver(const RenderBuilding& building, const RenderSun& sun);

/// Puts the ground, the sun and the trees of a building into a scene that already has its other settings.
void PlaceSurroundings(const RenderBuilding& building, const RenderSettings& settings, render::Scene& scene);

/// The camera at an eye place
[[nodiscard]] viewport::CameraState CameraAt(const bim::EyePlace& place);

} // namespace spark3d::ui::desktop
