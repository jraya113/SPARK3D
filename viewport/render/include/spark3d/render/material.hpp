#pragma once

#include "spark3d/render/image.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::render {

/// What varies over the surface of a material that is made by formula.
enum class Pattern {
    None,
    Brushed,     // Fine scratches in one direction
    Cast,        // A rough skin with small dents
    Orange,      // The slightly wavy skin of paint and molded plastic
    Flakes,      // Metal flakes below a clear coat
    Wood,
    Concrete,
    Marble,
    Granite,
    CarbonFiber, // A twill weave
    Leather,
    // Of buildings, in their real sizes. Their rows run level on walls and roofs.
    Brick,       // Rows with joints of `patternColor`, each shifted by half a brick
    RoofTiles,   // Each row lies on the one below
    Tiles,       // Straight rows with joints of `patternColor`
    Planks,      // Boards of wood with ends at different places
    Grass,
};

/// Pictures of a real surface. Any of them may be missing.
struct MaterialImages {
    std::shared_ptr<const Image> color;
    std::shared_ptr<const Image> roughness; // Red channel
    std::shared_ptr<const Image> metalness; // Red channel
    std::shared_ptr<const Image> normal;    // As stored: 0.5, 0.5, 1 is flat. Green points up
};

/// How a surface looks. Lengths are in millimeters, colors in linear light.
struct Material {
    std::string id;
    std::string name;
    std::string group;
    Vec3f color{0.8F, 0.8F, 0.8F};
    float metallic = 0.0F;
    float roughness = 0.5F;
    float ior = 1.5F;
    float transmission = 0.0F; // 1 is clear glass
    float tintDepth = 10.0F;   // Light takes on `color` after this way through the material
    float coat = 0.0F;         // A clear, glossy layer on top
    float coatRoughness = 0.03F;
    Vec3f glow{};              // Light that the surface gives off
    Pattern pattern = Pattern::None;
    float patternSize = 1.0F;
    float patternHeight = 0.0F; // Of a row of bricks, tiles or planks
    float patternDepth = 0.5F; // How strongly the pattern shows, 0 to 1
    Vec3f patternColor{};      // The second color of Wood, Marble and the like
    MaterialImages images;
    float imageSize = 100.0F;  // Width of the pictures on the part
};

/// The materials that come with the program, grouped and in the order in which to show them.
[[nodiscard]] const std::vector<Material>& MaterialLibrary();
/// Also knows the appearances of the 3D view, such as "anodized_aluminum". Null when unknown.
[[nodiscard]] const Material* FindMaterial(std::string_view id);

} // namespace spark3d::render
