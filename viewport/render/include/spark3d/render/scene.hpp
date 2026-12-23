#pragma once

#include "spark3d/kernel/decal_place.hpp"
#include "spark3d/render/image.hpp"
#include "spark3d/render/material.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::render {

/// The triangles of one body.
struct Mesh {
    std::string bodyId;
    std::vector<Vec3f> positions;
    std::vector<Vec3f> normals; // One per position
    std::vector<std::array<std::uint32_t, 3>> triangles;
    std::vector<int> faceOfTriangle; // Index of the face in the body

    /// A piece of a sharp edge, with the outward directions of the two faces that meet there.
    struct SharpEdge {
        Vec3f from;
        Vec3f to;
        Vec3f normalA;
        Vec3f normalB;
        int edge = 0; // Pieces of the same edge have the same number
    };
    std::vector<SharpEdge> sharpEdges;
};

/// A picture on some faces of a body.
struct Decal {
    kernel::DecalPlace place{};
    float opacity = 1.0F;
    std::vector<int> faces;
    std::shared_ptr<const Picture> picture;
};

/// A mesh with its materials.
struct Object {
    std::shared_ptr<const Mesh> mesh;
    Material material;
    std::vector<std::pair<int, Material>> faceMaterials; // For single faces, by their index
    std::vector<Decal> decals{}; // The later ones cover the earlier ones
};

/// Where the light comes from.
enum class Lighting {
    SoftStudio,  // Two large soft boxes and a light from above
    ProductTent, // Even light from all sides
    DarkStudio,  // Narrow strips in a dark room, for bright edges
    WarmRoom,    // Warm lamps and a cool window
    SunAndSky,
    Overcast,
    Photo,       // From Scene::photo
    Dark,        // Nothing but Scene::lamps
};

/// A lamp at a place in the scene. The camera does not see it, but shiny parts reflect it.
struct Lamp {
    Vec3f position{0.0F, 0.0F, 100.0F};
    Vec3f target{};               // Where a spot points
    Vec3f color{1.0F, 1.0F, 1.0F};
    float strength = 1.0F;        // At its target. 1 is as bright as the other light on a level surface
    float radius = 1.0F;          // In millimeters. Large lamps make soft shadows
    float beam = 0.0F;            // Of a spot, in degrees. Zero shines to all sides
};

enum class Ground {
    None,
    Shadow,   // Shows only the shadow of the parts
    Surface,  // A wide floor or table top of Scene::groundMaterial
};

enum class Backdrop {
    Surroundings, // The lights or the photo themselves
    Color,
    Transparent,
};

struct Scene {
    std::vector<Object> objects;

    Lighting lighting = Lighting::SoftStudio;
    std::shared_ptr<const Image> photo; // All directions in one picture, twice as wide as high
    float lightTurn = 0.0F;             // Degrees around the vertical
    float lightStrength = 1.0F;
    float sunHeight = 40.0F;            // Degrees above the horizon
    std::vector<Lamp> lamps{};

    Ground ground = Ground::Surface;
    Material groundMaterial;
    float groundHeight = 0.0F;          // Usually the lowest point of the parts

    Backdrop backdrop = Backdrop::Color;
    Vec3f backdropTop{0.75F, 0.78F, 0.82F};
    Vec3f backdropBottom{0.75F, 0.78F, 0.82F};

    float edgeRadius = 0.0F; // Sharp edges catch the light as if they were rounded like this. In millimeters
};

struct Camera {
    Vec3f position{0.0F, -100.0F, 0.0F};
    Vec3f target{};
    Vec3f up{0.0F, 0.0F, 1.0F};
    float viewAngle = 30.0F; // Degrees, from the top to the bottom of the picture
    bool parallel = false;
    float parallelHeight = 100.0F; // What the picture shows from top to bottom, when parallel
    float aperture = 0.0F;         // The f-number, such as 2.8. Zero keeps everything sharp
    float focusDistance = 0.0F;    // Zero focuses on the target
};

enum class Tone {
    Natural,  // Keeps the colors of materials and softens only the brightest parts
    Film,     // More contrast
    Straight, // No change. Bright parts are cut off
};

} // namespace spark3d::render
