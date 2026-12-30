#include "spark3d/render/material.hpp"

#include <algorithm>

namespace spark3d::render {

namespace {

// The colors of bare metals are the usual published reflectances at a right angle, in linear light.
constexpr Vec3f kAluminum{0.912F, 0.914F, 0.920F};
constexpr Vec3f kSteel{0.560F, 0.570F, 0.580F};
constexpr Vec3f kStainless{0.640F, 0.620F, 0.590F};
constexpr Vec3f kCopper{0.955F, 0.638F, 0.538F};
constexpr Vec3f kBrass{0.900F, 0.740F, 0.390F};

constexpr const char* kMetal = "Metal";
constexpr const char* kPlastic = "Plastic and rubber";
constexpr const char* kComposite = "Composite";
constexpr const char* kPaint = "Paint";
constexpr const char* kWood = "Wood";
constexpr const char* kMineral = "Stone and ceramic";
constexpr const char* kGlass = "Glass and liquid";
constexpr const char* kBuilding = "Buildings";
constexpr const char* kSoft = "Leather, foam and paper";
constexpr const char* kLight = "Light";

/// Builds one entry step by step.
class Make {
public:
    Make(const char* group, const char* id, const char* name, const Vec3f& color, float metallic, float roughness) {
        m_.group = group;
        m_.id = id;
        m_.name = name;
        m_.color = color;
        m_.metallic = metallic;
        m_.roughness = roughness;
    }
    Make& With(Pattern pattern, float size, float depth, const Vec3f& second = {}) {
        m_.pattern = pattern;
        m_.patternSize = size;
        m_.patternDepth = depth;
        m_.patternColor = second;
        return *this;
    }
    /// One of the patterns of buildings: how long a brick, a tile or a plank is, and how high its row
    Make& Laid(Pattern pattern, float length, float height, float depth, const Vec3f& second) {
        m_.patternHeight = height;
        return With(pattern, length, depth, second);
    }
    Make& Coated(float amount = 1.0F, float roughness = 0.03F) {
        m_.coat = amount;
        m_.coatRoughness = roughness;
        return *this;
    }
    Make& Clear(float ior, float tintDepth, float amount = 1.0F) {
        m_.transmission = amount;
        m_.ior = ior;
        m_.tintDepth = tintDepth;
        return *this;
    }
    Make& Glowing(const Vec3f& light) {
        m_.glow = light;
        return *this;
    }
    operator Material() const { return m_; } // NOLINT: lets the list below hold these directly

private:
    Material m_;
};

std::vector<Material> BuildLibrary() {
    return {
        Make(kMetal, "aluminum_polished", "Aluminum, polished", kAluminum, 1.0F, 0.08F),
        Make(kMetal, "aluminum_brushed", "Aluminum, brushed", kAluminum * 0.95F, 1.0F, 0.28F).With(Pattern::Brushed, 0.25F, 0.7F),
        Make(kMetal, "aluminum_cast", "Aluminum, cast", kAluminum * 0.78F, 1.0F, 0.48F).With(Pattern::Cast, 0.9F, 0.6F),
        Make(kMetal, "anodized_aluminum", "Aluminum, anodized", {0.76F, 0.77F, 0.79F}, 1.0F, 0.34F).With(Pattern::Cast, 0.12F, 0.12F),
        Make(kMetal, "anodized_black", "Aluminum, anodized black", {0.030F, 0.030F, 0.033F}, 0.6F, 0.36F).With(Pattern::Cast, 0.12F, 0.12F),
        Make(kMetal, "anodized_red", "Aluminum, anodized red", {0.55F, 0.018F, 0.022F}, 1.0F, 0.32F).With(Pattern::Cast, 0.12F, 0.12F),
        Make(kMetal, "anodized_blue", "Aluminum, anodized blue", {0.020F, 0.110F, 0.55F}, 1.0F, 0.32F).With(Pattern::Cast, 0.12F, 0.12F),
        Make(kMetal, "steel_polished", "Steel, polished", kSteel, 1.0F, 0.07F),
        Make(kMetal, "steel_machined", "Steel, machined", kSteel, 1.0F, 0.24F).With(Pattern::Brushed, 0.18F, 0.45F),
        Make(kMetal, "brushed_stainless", "Stainless steel, brushed", kStainless, 1.0F, 0.26F).With(Pattern::Brushed, 0.22F, 0.8F),
        Make(kMetal, "steel_black_oxide", "Steel, black oxide", {0.040F, 0.041F, 0.045F}, 0.75F, 0.38F).With(Pattern::Cast, 0.2F, 0.15F),
        Make(kMetal, "steel_galvanized", "Steel, galvanized", {0.60F, 0.62F, 0.64F}, 1.0F, 0.36F).With(Pattern::Flakes, 7.0F, 0.22F),
        Make(kMetal, "cast_iron", "Cast iron", {0.19F, 0.19F, 0.195F}, 0.9F, 0.55F).With(Pattern::Cast, 0.8F, 0.8F),
        Make(kMetal, "chrome", "Chrome", {0.550F, 0.556F, 0.554F}, 1.0F, 0.02F),
        Make(kMetal, "nickel", "Nickel", {0.660F, 0.609F, 0.526F}, 1.0F, 0.12F),
        Make(kMetal, "titanium", "Titanium", {0.542F, 0.497F, 0.449F}, 1.0F, 0.30F).With(Pattern::Brushed, 0.2F, 0.25F),
        Make(kMetal, "copper", "Copper, polished", kCopper, 1.0F, 0.10F),
        Make(kMetal, "copper_brushed", "Copper, brushed", kCopper * 0.95F, 1.0F, 0.28F).With(Pattern::Brushed, 0.22F, 0.7F),
        Make(kMetal, "brass", "Brass, polished", kBrass, 1.0F, 0.09F),
        Make(kMetal, "brass_brushed", "Brass, brushed", kBrass * 0.95F, 1.0F, 0.27F).With(Pattern::Brushed, 0.22F, 0.7F),
        Make(kMetal, "bronze", "Bronze", {0.61F, 0.40F, 0.20F}, 1.0F, 0.26F).With(Pattern::Cast, 0.8F, 0.18F),
        Make(kMetal, "gold", "Gold", {1.0F, 0.71F, 0.29F}, 1.0F, 0.10F),
        Make(kMetal, "silver", "Silver", {0.972F, 0.960F, 0.915F}, 1.0F, 0.09F),
        Make(kMetal, "magnesium", "Magnesium", {0.66F, 0.65F, 0.63F}, 1.0F, 0.42F).With(Pattern::Cast, 0.6F, 0.3F),
        Make(kMetal, "lead", "Lead", {0.33F, 0.34F, 0.36F}, 1.0F, 0.50F).With(Pattern::Cast, 2.0F, 0.3F),

        Make(kPlastic, "plastic_white", "Plastic, glossy white", {0.80F, 0.80F, 0.79F}, 0.0F, 0.18F).With(Pattern::Orange, 1.4F, 0.4F),
        Make(kPlastic, "plastic_black", "Plastic, glossy black", {0.012F, 0.012F, 0.013F}, 0.0F, 0.16F).With(Pattern::Orange, 1.4F, 0.4F),
        Make(kPlastic, "plastic_gray", "Plastic, gray", {0.24F, 0.25F, 0.26F}, 0.0F, 0.32F).With(Pattern::Cast, 0.25F, 0.15F),
        Make(kPlastic, "plastic_red", "Plastic, red", {0.62F, 0.016F, 0.014F}, 0.0F, 0.20F).With(Pattern::Orange, 1.4F, 0.4F),
        Make(kPlastic, "plastic_blue", "Plastic, blue", {0.010F, 0.085F, 0.48F}, 0.0F, 0.20F).With(Pattern::Orange, 1.4F, 0.4F),
        Make(kPlastic, "plastic_green", "Plastic, green", {0.014F, 0.26F, 0.060F}, 0.0F, 0.20F).With(Pattern::Orange, 1.4F, 0.4F),
        Make(kPlastic, "plastic_yellow", "Plastic, yellow", {0.80F, 0.47F, 0.010F}, 0.0F, 0.20F).With(Pattern::Orange, 1.4F, 0.4F),
        Make(kPlastic, "plastic_matte_white", "Plastic, matte white", {0.76F, 0.76F, 0.75F}, 0.0F, 0.55F).With(Pattern::Cast, 0.22F, 0.3F),
        Make(kPlastic, "plastic_matte_black", "Plastic, matte black", {0.018F, 0.018F, 0.019F}, 0.0F, 0.50F).With(Pattern::Cast, 0.22F, 0.35F),
        Make(kPlastic, "nylon", "Nylon", {0.74F, 0.72F, 0.66F}, 0.0F, 0.42F),
        Make(kPlastic, "polycarbonate", "Polycarbonate, clear", {0.93F, 0.95F, 0.97F}, 0.0F, 0.02F).Clear(1.585F, 40.0F),
        Make(kPlastic, "acrylic_frosted", "Acrylic, frosted", {0.92F, 0.94F, 0.95F}, 0.0F, 0.38F).Clear(1.49F, 30.0F),
        Make(kPlastic, "rubber_black", "Rubber, black", {0.018F, 0.018F, 0.018F}, 0.0F, 0.72F).With(Pattern::Cast, 0.4F, 0.25F),
        Make(kPlastic, "silicone_red", "Silicone, red", {0.52F, 0.035F, 0.020F}, 0.0F, 0.48F),

        Make(kComposite, "carbon_fiber", "Carbon fiber, glossy", {0.055F, 0.057F, 0.062F}, 0.85F, 0.30F).With(Pattern::CarbonFiber, 2.0F, 0.8F).Coated(),
        Make(kComposite, "carbon_fiber_matte", "Carbon fiber, matte", {0.055F, 0.057F, 0.062F}, 0.85F, 0.36F).With(Pattern::CarbonFiber, 2.0F, 0.8F).Coated(0.8F, 0.35F),
        Make(kComposite, "fiberglass", "Fiberglass", {0.42F, 0.50F, 0.36F}, 0.0F, 0.36F).With(Pattern::CarbonFiber, 1.2F, 0.25F).Coated(0.8F, 0.12F),

        Make(kPaint, "paint_white", "Paint, white", {0.80F, 0.80F, 0.79F}, 0.0F, 0.45F).With(Pattern::Orange, 1.6F, 0.35F).Coated(),
        Make(kPaint, "paint_black", "Paint, black", {0.006F, 0.006F, 0.007F}, 0.0F, 0.45F).With(Pattern::Orange, 1.6F, 0.35F).Coated(),
        Make(kPaint, "paint_red", "Paint, red", {0.50F, 0.008F, 0.010F}, 0.0F, 0.45F).With(Pattern::Orange, 1.6F, 0.35F).Coated(),
        Make(kPaint, "paint_blue", "Paint, blue", {0.006F, 0.045F, 0.30F}, 0.0F, 0.45F).With(Pattern::Orange, 1.6F, 0.35F).Coated(),
        Make(kPaint, "paint_metallic_silver", "Paint, metallic silver", {0.55F, 0.56F, 0.58F}, 0.9F, 0.36F).With(Pattern::Flakes, 0.10F, 0.6F).Coated(),
        Make(kPaint, "paint_metallic_blue", "Paint, metallic blue", {0.020F, 0.085F, 0.36F}, 0.9F, 0.34F).With(Pattern::Flakes, 0.10F, 0.6F).Coated(),
        Make(kPaint, "powder_coated_steel", "Powder coat, blue-gray", {0.070F, 0.100F, 0.140F}, 0.0F, 0.42F).With(Pattern::Cast, 0.45F, 0.35F),
        Make(kPaint, "powder_coat_black", "Powder coat, black", {0.016F, 0.016F, 0.017F}, 0.0F, 0.42F).With(Pattern::Cast, 0.45F, 0.35F),

        Make(kWood, "wood_oak", "Oak", {0.47F, 0.29F, 0.145F}, 0.0F, 0.45F).With(Pattern::Wood, 6.0F, 0.75F, {0.25F, 0.130F, 0.053F}),
        Make(kWood, "wood_walnut", "Walnut", {0.165F, 0.083F, 0.040F}, 0.0F, 0.40F).With(Pattern::Wood, 7.0F, 0.85F, {0.060F, 0.027F, 0.012F}),
        Make(kWood, "wood_pine", "Pine", {0.66F, 0.44F, 0.23F}, 0.0F, 0.50F).With(Pattern::Wood, 9.0F, 0.6F, {0.45F, 0.22F, 0.080F}),
        Make(kWood, "wood_beech", "Beech", {0.58F, 0.36F, 0.205F}, 0.0F, 0.45F).With(Pattern::Wood, 4.0F, 0.4F, {0.38F, 0.20F, 0.100F}),
        Make(kWood, "plywood", "Plywood", {0.62F, 0.43F, 0.245F}, 0.0F, 0.55F).With(Pattern::Wood, 12.0F, 0.5F, {0.44F, 0.26F, 0.125F}),

        Make(kMineral, "concrete", "Concrete", {0.40F, 0.39F, 0.375F}, 0.0F, 0.80F).With(Pattern::Concrete, 12.0F, 0.7F, {0.245F, 0.238F, 0.228F}),
        Make(kMineral, "marble_white", "Marble, white", {0.78F, 0.77F, 0.75F}, 0.0F, 0.10F).With(Pattern::Marble, 35.0F, 0.8F, {0.23F, 0.24F, 0.26F}),
        Make(kMineral, "granite", "Granite", {0.42F, 0.40F, 0.385F}, 0.0F, 0.12F).With(Pattern::Granite, 1.8F, 1.0F, {0.045F, 0.045F, 0.050F}),
        Make(kMineral, "ceramic_white", "Ceramic, white", {0.80F, 0.79F, 0.76F}, 0.0F, 0.35F).Coated(1.0F, 0.02F),
        Make(kMineral, "brick", "Brick clay", {0.36F, 0.115F, 0.060F}, 0.0F, 0.85F).With(Pattern::Concrete, 8.0F, 0.8F, {0.21F, 0.062F, 0.035F}),
        Make(kMineral, "plaster", "Plaster", {0.77F, 0.76F, 0.73F}, 0.0F, 0.90F).With(Pattern::Cast, 2.5F, 0.15F),

        // Lengths and heights are those from one joint to the next.
        Make(kBuilding, "brick_wall", "Brick wall, red", {0.33F, 0.115F, 0.068F}, 0.0F, 0.85F).Laid(Pattern::Brick, 250.0F, 75.0F, 0.8F, {0.46F, 0.44F, 0.40F}),
        Make(kBuilding, "brick_wall_yellow", "Brick wall, yellow", {0.52F, 0.36F, 0.19F}, 0.0F, 0.85F).Laid(Pattern::Brick, 250.0F, 75.0F, 0.7F, {0.50F, 0.48F, 0.44F}),
        Make(kBuilding, "brick_wall_white", "Brick wall, white", {0.70F, 0.69F, 0.66F}, 0.0F, 0.75F).Laid(Pattern::Brick, 250.0F, 75.0F, 0.3F, {0.62F, 0.61F, 0.58F}),
        Make(kBuilding, "block_wall", "Concrete blocks", {0.39F, 0.385F, 0.37F}, 0.0F, 0.88F).Laid(Pattern::Brick, 400.0F, 200.0F, 0.45F, {0.30F, 0.295F, 0.285F}),
        Make(kBuilding, "stone_wall", "Stone blocks", {0.45F, 0.40F, 0.31F}, 0.0F, 0.85F).Laid(Pattern::Brick, 600.0F, 300.0F, 0.7F, {0.33F, 0.31F, 0.27F}),
        Make(kBuilding, "roof_tiles_red", "Roof tiles, red", {0.36F, 0.105F, 0.052F}, 0.0F, 0.70F).Laid(Pattern::RoofTiles, 230.0F, 340.0F, 0.7F, {0.20F, 0.055F, 0.03F}),
        Make(kBuilding, "roof_tiles_dark", "Roof tiles, dark", {0.060F, 0.060F, 0.066F}, 0.0F, 0.55F).Laid(Pattern::RoofTiles, 230.0F, 340.0F, 0.6F, {0.03F, 0.03F, 0.033F}),
        Make(kBuilding, "slate_roof", "Slate roof", {0.095F, 0.10F, 0.115F}, 0.0F, 0.50F).Laid(Pattern::RoofTiles, 300.0F, 200.0F, 0.25F, {0.055F, 0.06F, 0.07F}),
        Make(kBuilding, "floor_tiles", "Floor tiles", {0.58F, 0.565F, 0.54F}, 0.0F, 0.30F).Laid(Pattern::Tiles, 600.0F, 600.0F, 0.35F, {0.30F, 0.29F, 0.28F}),
        Make(kBuilding, "wall_tiles", "Wall tiles, white", {0.78F, 0.78F, 0.76F}, 0.0F, 0.12F).Laid(Pattern::Tiles, 200.0F, 200.0F, 0.2F, {0.55F, 0.55F, 0.54F}),
        Make(kBuilding, "paving", "Paving stones", {0.36F, 0.35F, 0.335F}, 0.0F, 0.88F).Laid(Pattern::Tiles, 400.0F, 400.0F, 0.5F, {0.19F, 0.18F, 0.165F}),
        Make(kBuilding, "wood_floor", "Wood floor", {0.46F, 0.29F, 0.155F}, 0.0F, 0.38F).Laid(Pattern::Planks, 1800.0F, 140.0F, 0.6F, {0.25F, 0.135F, 0.06F}),
        Make(kBuilding, "wood_cladding", "Wood cladding", {0.40F, 0.235F, 0.115F}, 0.0F, 0.65F).Laid(Pattern::Planks, 3000.0F, 160.0F, 0.8F, {0.20F, 0.10F, 0.045F}),
        Make(kBuilding, "grass", "Grass", {0.085F, 0.155F, 0.032F}, 0.0F, 0.90F).With(Pattern::Grass, 60.0F, 0.8F, {0.16F, 0.19F, 0.055F}),
        Make(kBuilding, "leaves", "Leaves", {0.075F, 0.165F, 0.030F}, 0.0F, 0.65F).With(Pattern::Grass, 700.0F, 0.5F, {0.15F, 0.21F, 0.045F}),
        Make(kBuilding, "bark", "Bark", {0.13F, 0.095F, 0.070F}, 0.0F, 0.90F).With(Pattern::Cast, 40.0F, 0.9F),

        Make(kGlass, "glass", "Glass, clear", {0.93F, 0.97F, 0.95F}, 0.0F, 0.0F).Clear(1.52F, 60.0F),
        Make(kGlass, "glass_green", "Glass, green", {0.18F, 0.62F, 0.27F}, 0.0F, 0.0F).Clear(1.52F, 8.0F),
        Make(kGlass, "glass_smoked", "Glass, smoked", {0.17F, 0.17F, 0.18F}, 0.0F, 0.0F).Clear(1.52F, 6.0F),
        Make(kGlass, "glass_frosted", "Glass, frosted", {0.93F, 0.97F, 0.95F}, 0.0F, 0.45F).Clear(1.52F, 60.0F),
        Make(kGlass, "water", "Water", {0.80F, 0.93F, 0.97F}, 0.0F, 0.0F).Clear(1.333F, 200.0F),

        Make(kSoft, "leather_brown", "Leather, brown", {0.23F, 0.085F, 0.033F}, 0.0F, 0.42F).With(Pattern::Leather, 1.3F, 0.7F),
        Make(kSoft, "leather_black", "Leather, black", {0.020F, 0.018F, 0.017F}, 0.0F, 0.42F).With(Pattern::Leather, 1.3F, 0.7F),
        Make(kSoft, "foam", "Foam", {0.10F, 0.10F, 0.105F}, 0.0F, 0.95F).With(Pattern::Leather, 0.8F, 1.0F),
        Make(kSoft, "cork", "Cork", {0.44F, 0.26F, 0.135F}, 0.0F, 0.85F).With(Pattern::Granite, 1.6F, 0.6F, {0.20F, 0.095F, 0.042F}),
        Make(kSoft, "paper", "Paper", {0.80F, 0.79F, 0.76F}, 0.0F, 0.95F),

        Make(kLight, "led_white", "Light, white", {0.8F, 0.8F, 0.8F}, 0.0F, 0.5F).Glowing({6.0F, 6.1F, 6.4F}),
        Make(kLight, "led_warm", "Light, warm", {0.8F, 0.8F, 0.8F}, 0.0F, 0.5F).Glowing({7.0F, 4.6F, 2.4F}),
    };
}

} // namespace

const std::vector<Material>& MaterialLibrary() {
    static const std::vector<Material> kLibrary = BuildLibrary();
    return kLibrary;
}

const Material* FindMaterial(std::string_view id) {
    const auto& library = MaterialLibrary();
    const auto it = std::find_if(library.begin(), library.end(), [id](const Material& m) { return m.id == id; });
    return it == library.end() ? nullptr : &*it;
}

} // namespace spark3d::render
