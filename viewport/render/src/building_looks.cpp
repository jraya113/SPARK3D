#include "spark3d/render/building_looks.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace spark3d::render {

namespace {

struct Word {
    const char* in;
    const char* look;
    const char* roof = nullptr; // Instead, on a roof
    const char* floor = nullptr;
};

/// The first word that is in the name counts, so special ones come before general ones. Also German ones, which many
/// building files have.
constexpr Word kWords[] = {
    {"plasterboard", "plaster"}, {"gypsum", "plaster"}, {"gips", "plaster"}, {"plaster", "plaster"}, {"putz", "plaster"}, {"stucco", "plaster"},
    {"render", "plaster"}, {"paint", "plaster"},
    {"yellow brick", "brick_wall_yellow"}, {"white brick", "brick_wall_white"}, {"sand-lime", "brick_wall_white"}, {"kalksand", "brick_wall_white"},
    {"brick", "brick_wall", "roof_tiles_red"}, {"klinker", "brick_wall"}, {"ziegel", "brick_wall", "roof_tiles_red"}, {"clay", "brick_wall", "roof_tiles_red"},
    {"concrete tile", "paving", "roof_tiles_dark"}, {"concrete block", "block_wall"}, {"aerated", "block_wall"}, {"porenbeton", "block_wall"},
    {"masonry", "block_wall"}, {"mauerwerk", "block_wall"}, {"block", "block_wall"},
    {"slate", "slate_roof"}, {"schiefer", "slate_roof"}, {"shingle", "slate_roof"}, {"bitum", "roof_tiles_dark"}, {"asphalt", "steel_black_oxide", "slate_roof"},
    {"carpet", "foam"}, {"teppich", "foam"}, {"linoleum", "foam"}, {"rubber", "foam"},
    {"tile", "floor_tiles", "roof_tiles_red"}, {"fliese", "floor_tiles"}, {"ceramic", "floor_tiles"}, {"keramik", "floor_tiles"},
    {"paving", "paving"}, {"gravel", "paving"}, {"kies", "paving"},
    {"screed", "concrete"}, {"estrich", "concrete"}, {"concrete", "concrete"}, {"beton", "concrete"}, {"cement", "concrete"}, {"zement", "concrete"}, {"mortar", "concrete"},
    {"marble", "marble_white"}, {"marmor", "marble_white"}, {"granit", "granite"}, {"stone", "stone_wall"}, {"stein", "stone_wall"},
    {"walnut", "wood_walnut", nullptr, "wood_floor"}, {"oak", "wood_oak", nullptr, "wood_floor"}, {"eiche", "wood_oak", nullptr, "wood_floor"},
    {"parquet", "wood_floor"}, {"parkett", "wood_floor"}, {"laminate", "wood_floor"}, {"cladding", "wood_cladding"}, {"schalung", "wood_cladding"},
    {"plywood", "plywood"}, {"osb", "plywood"}, {"wood fib", "plaster"}, {"wood", "wood_pine", "wood_cladding", "wood_floor"}, {"timber", "wood_pine", "wood_cladding", "wood_floor"},
    {"holz", "wood_pine", "wood_cladding", "wood_floor"}, {"pine", "wood_pine", nullptr, "wood_floor"}, {"spruce", "wood_pine", nullptr, "wood_floor"}, {"larch", "wood_pine", nullptr, "wood_floor"},
    {"glass wool", "plaster"}, {"wool", "plaster"}, {"insulation", "plaster"}, {"polystyrene", "plaster"}, {"polyurethane", "plaster"}, {"xps", "plaster"}, {"eps", "plaster"},
    {"glazing", "glass"}, {"glass", "glass"}, {"glas", "glass"},
    {"galvani", "steel_galvanized"}, {"verzinkt", "steel_galvanized"}, {"zinc", "steel_galvanized"}, {"stainless", "brushed_stainless"}, {"copper", "copper"}, {"kupfer", "copper"},
    {"alumin", "anodized_aluminum"}, {"steel", "powder_coated_steel"}, {"stahl", "powder_coated_steel"}, {"iron", "cast_iron"}, {"metal", "steel_galvanized"},
    {"pvc", "ceramic_white"}, {"plastic", "ceramic_white"}, {"grass", "grass"}, {"lawn", "grass"}, {"rasen", "grass"}, {"soil", "bark"}, {"earth", "bark"},
};

} // namespace

const Material* LookOfBuildingMaterial(std::string_view name, BuildingSide side) {
    std::string low(name);
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto word = std::find_if(std::begin(kWords), std::end(kWords), [&low](const Word& each) { return low.find(each.in) != std::string::npos; });
    if (word == std::end(kWords)) {
        return nullptr;
    }
    const char* other = side == BuildingSide::Roof ? word->roof : side == BuildingSide::Floor ? word->floor : nullptr;
    return FindMaterial(other ? other : word->look);
}

} // namespace spark3d::render
