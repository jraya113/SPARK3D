#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

// ---------------------------------------------------------------------------
// 1. Analytical Sun-Path & Shadow Study
// ---------------------------------------------------------------------------

struct SolarPosition {
    double latitudeDeg = 40.7;
    int dayOfYear = 172;       // June 21 summer solstice default
    double solarHour = 12.0;   // 0..24 local solar time
    double declinationDeg = 0.0;
    double hourAngleDeg = 0.0;
    double altitudeDeg = 0.0;  // Degrees above horizon (negative = below)
    double azimuthDeg = 180.0; // Clockwise from true North (0=N, 90=E, 180=S, 270=W)
    Vec3 sunDirection{};       // Unit vector pointing FROM scene TOWARD sun (+Z up, +Y North)
    bool isDaylight = false;
};

struct Point2D {
    double x = 0.0;
    double y = 0.0;
};

struct ShadowPolygon {
    std::string elementGlobalId;
    std::vector<Point2D> vertices; // CCW 2D convex hull on ground plane (z = groundZ)
    double areaM2 = 0.0;
};

struct DailyShadowSample {
    double solarHour = 0.0;
    SolarPosition solar{};
    double totalGroundShadowAreaM2 = 0.0;
    double shadowLengthMultiplier = 0.0; // cot(altitude) when daylight
    std::size_t shadowPolygonCount = 0;
};

class SolarStudyAnalyzer {
public:
    /// Computes analytical solar altitude, azimuth, and sun vector (NOAA/Spencer formula).
    [[nodiscard]] static SolarPosition ComputeSolarPosition(
        double latitudeDeg,
        int dayOfYear,
        double solarHour,
        double northOffsetDeg = 0.0);

    /// Projects an element's axis-aligned bounding box onto `groundZ` along `solar.sunDirection`.
    /// Returns empty vertices when the sun is below the horizon or element is entirely below `groundZ`.
    [[nodiscard]] static ShadowPolygon ProjectElementShadow(
        const IfcElement& element,
        const SolarPosition& solar,
        double groundZ = 0.0);

    /// Projects ground-plane shadow polygons for all solid non-space elements in `doc`.
    [[nodiscard]] static std::vector<ShadowPolygon> ComputeDocumentShadows(
        const IfcDocument& doc,
        const SolarPosition& solar,
        double groundZ = 0.0);

    /// Runs an hourly solar sweep across `[startHour, endHour]` at `stepHours`.
    [[nodiscard]] static std::vector<DailyShadowSample> ComputeDailyStudy(
        const IfcDocument& doc,
        double latitudeDeg,
        int dayOfYear,
        double startHour = 6.0,
        double endHour = 18.0,
        double stepHours = 1.0,
        double northOffsetDeg = 0.0,
        double groundZ = 0.0);

    /// Generates a standalone SVG sun-path & ground shadow study diagram.
    [[nodiscard]] static Result<std::string> GenerateShadowStudySvg(
        const IfcDocument& doc,
        const SolarPosition& solar,
        int canvasWidthPx = 1000,
        int canvasHeightPx = 760,
        double groundZ = 0.0);
};

// ---------------------------------------------------------------------------
// 2. Procedural PBR-Style Material Presets (VTK/OpenGL/WebGL compatible)
// ---------------------------------------------------------------------------

struct PbrMaterialPreset {
    std::string id;
    std::string displayName;
    std::array<float, 3> baseColor{0.75f, 0.75f, 0.75f};
    float metallic = 0.0f;
    float roughness = 0.65f;
    float opacity = 1.0f;
    float ambient = 0.18f;
    float diffuse = 0.78f;
    float specular = 0.25f;
    float specularPower = 18.0f;
    std::array<float, 3> emissive{0.0f, 0.0f, 0.0f};
};

class MaterialPresetLibrary {
public:
    /// Returns a calibrated PBR preset matching `materialName` (case-insensitive substring match).
    [[nodiscard]] static PbrMaterialPreset Lookup(std::string_view materialName);

    /// Returns the full built-in library of architectural, structural, and MEP presets.
    [[nodiscard]] static std::vector<PbrMaterialPreset> AllPresets();
};

// ---------------------------------------------------------------------------
// 3. Solid Cross-Section Capping Geometry
// ---------------------------------------------------------------------------

struct SectionCapQuad {
    std::string elementGlobalId;
    std::string materialName;
    Vec3 normal{};
    std::array<RenderVertex, 4> vertices{};
    std::array<std::uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
    double areaM2 = 0.0;
};

struct SectionCapMesh {
    char cutAxis = 'Z';
    double cutPositionM = 0.0;
    std::vector<SectionCapQuad> quads;
    double totalCutAreaM2 = 0.0;

    /// Packs all solid cap quads into a single indexed `RenderMeshNode` ready for VTK/OpenGL.
    [[nodiscard]] RenderMeshNode ToRenderMeshNode() const;
};

class SectionCapGenerator {
public:
    /// Slices all non-space solid elements crossed by the plane `axis = cutPositionM`
    /// ('X', 'Y', or 'Z') and returns solid, outward-facing cap quads for poché rendering.
    [[nodiscard]] static SectionCapMesh BuildCapMesh(
        const IfcDocument& doc,
        char cutAxis,
        double cutPositionM,
        bool positiveNormal = true);
};

} // namespace spark3d::bim
