#include "spark3d/bim/content_catalog.hpp"

namespace spark3d::bim {

namespace {

FamilyDefinition MakeFam(
    std::string id,
    std::string name,
    IfcElementType cat,
    std::map<std::string, double> params,
    std::map<std::string, std::string> formulas = {}) {
    FamilyDefinition f;
    f.familyId = std::move(id);
    f.familyName = std::move(name);
    f.category = cat;
    f.parameters = std::move(params);
    f.formulas = std::move(formulas);
    return f;
}

} // namespace

std::vector<FamilyDefinition> BuiltInFamilyCatalog::AllFamilies() {
    return {
        // Doors (3)
        MakeFam("DOOR_SINGLE_900", "Single Flush Door 900x2100", IfcElementType::Door,
                {{"Width", 0.90}, {"Height", 2.10}, {"Thickness", 0.045}}, {{"Area", "Width * Height"}}),
        MakeFam("DOOR_DOUBLE_1800", "Double Entry Door 1800x2100", IfcElementType::Door,
                {{"Width", 1.80}, {"Height", 2.10}, {"Thickness", 0.05}}, {{"Area", "Width * Height"}}),
        MakeFam("DOOR_ADA_915", "ADA Accessible Door 915x2135", IfcElementType::Door,
                {{"Width", 0.915}, {"Height", 2.135}, {"Thickness", 0.045}}, {{"Area", "Width * Height"}}),
        // Windows (3)
        MakeFam("WIN_FIXED_1500", "Fixed Curtain Window 1500x1500", IfcElementType::Window,
                {{"Width", 1.50}, {"Height", 1.50}, {"SillHeight", 0.90}}, {{"Area", "Width * Height"}}),
        MakeFam("WIN_CASEMENT_1200", "Casement Window 1200x1400", IfcElementType::Window,
                {{"Width", 1.20}, {"Height", 1.40}, {"SillHeight", 0.90}}, {{"Area", "Width * Height"}}),
        MakeFam("WIN_CLERESTORY_2400", "Clerestory Window 2400x600", IfcElementType::Window,
                {{"Width", 2.40}, {"Height", 0.60}, {"SillHeight", 2.40}}, {{"Area", "Width * Height"}}),
        // Columns (3)
        MakeFam("COL_W12X40", "Steel Column W12x40", IfcElementType::Column,
                {{"Width", 0.203}, {"Depth", 0.303}, {"Height", 3.60}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("COL_HSS8X8", "Steel Column HSS8x8x3/8", IfcElementType::Column,
                {{"Width", 0.203}, {"Depth", 0.203}, {"Height", 3.60}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("COL_CONC_400", "Concrete Column 400x400", IfcElementType::Column,
                {{"Width", 0.40}, {"Depth", 0.40}, {"Height", 3.60}}, {{"Volume", "Width * Depth * Height"}}),
        // Beams (2)
        MakeFam("BM_W18X50", "Steel Beam W18x50", IfcElementType::Beam,
                {{"Width", 0.190}, {"Depth", 0.457}, {"Length", 6.00}}, {{"Volume", "Width * Depth * Length"}}),
        MakeFam("BM_GLULAM_175", "Glulam Timber Beam 175x450", IfcElementType::Beam,
                {{"Width", 0.175}, {"Depth", 0.450}, {"Length", 6.00}}, {{"Volume", "Width * Depth * Length"}}),
        // Walls (2)
        MakeFam("WALL_EXT_BRICK", "Insulated Brick Cavity Wall", IfcElementType::Wall,
                {{"Length", 6.0}, {"Height", 3.2}, {"Thickness", 0.35}}, {{"Area", "Length * Height"}}),
        MakeFam("WALL_INT_GYPSUM", "Interior Partition 150mm", IfcElementType::Wall,
                {{"Length", 4.0}, {"Height", 3.0}, {"Thickness", 0.15}}, {{"Area", "Length * Height"}}),
        // MEP HVAC & Plumbing (5)
        MakeFam("HVAC_AHU_2000", "Air Handling Unit 2000 CFM", IfcElementType::Duct,
                {{"Width", 1.20}, {"Depth", 0.90}, {"Height", 1.10}, {"AirflowCFM", 2000.0}}),
        MakeFam("HVAC_VAV_BOX", "VAV Terminal Box 600 CFM", IfcElementType::Duct,
                {{"Width", 0.55}, {"Depth", 0.45}, {"Height", 0.35}, {"AirflowCFM", 600.0}}),
        MakeFam("HVAC_DIFFUSER_600", "Ceiling Diffuser 600x600", IfcElementType::Duct,
                {{"Width", 0.60}, {"Depth", 0.60}, {"Height", 0.15}, {"AirflowCFM", 250.0}}),
        MakeFam("PLM_WC_ADA", "ADA Water Closet", IfcElementType::Pipe,
                {{"Width", 0.40}, {"Depth", 0.70}, {"Height", 0.45}, {"WSFU", 4.0}}),
        MakeFam("PLM_LAVATORY", "Wall-Hung Lavatory Sink", IfcElementType::Pipe,
                {{"Width", 0.52}, {"Depth", 0.46}, {"Height", 0.86}, {"WSFU", 1.0}}),
        // Additional Doors (4)
        MakeFam("DOOR_FIRE_90M", "Fire-Rated Door 90-Min 900x2100", IfcElementType::Door,
                {{"Width", 0.90}, {"Height", 2.10}, {"Thickness", 0.055}}, {{"Area", "Width * Height"}}),
        MakeFam("DOOR_SLIDER_2400", "Sliding Patio Door 2400x2100", IfcElementType::Door,
                {{"Width", 2.40}, {"Height", 2.10}, {"Thickness", 0.09}}, {{"Area", "Width * Height"}}),
        MakeFam("DOOR_OVERHEAD_3000", "Overhead Sectional Door 3000x3000", IfcElementType::Door,
                {{"Width", 3.00}, {"Height", 3.00}, {"Thickness", 0.06}}, {{"Area", "Width * Height"}}),
        MakeFam("DOOR_REVOLVING_2200", "Lobby Revolving Door 2200x2400", IfcElementType::Door,
                {{"Width", 2.20}, {"Height", 2.40}, {"Thickness", 2.20}}, {{"Area", "Width * Height"}}),
        // Additional Windows (4)
        MakeFam("WIN_AWNING_900", "Awning Window 900x600", IfcElementType::Window,
                {{"Width", 0.90}, {"Height", 0.60}, {"SillHeight", 1.50}}, {{"Area", "Width * Height"}}),
        MakeFam("WIN_DOUBLE_HUNG_1000", "Double-Hung Window 1000x1600", IfcElementType::Window,
                {{"Width", 1.00}, {"Height", 1.60}, {"SillHeight", 0.85}}, {{"Area", "Width * Height"}}),
        MakeFam("WIN_BAY_2400", "Bay Window Unit 2400x1500", IfcElementType::Window,
                {{"Width", 2.40}, {"Height", 1.50}, {"SillHeight", 0.75}}, {{"Area", "Width * Height"}}),
        MakeFam("WIN_SKYLIGHT_1200", "Roof Skylight 1200x1200", IfcElementType::Window,
                {{"Width", 1.20}, {"Height", 1.20}, {"SillHeight", 3.60}}, {{"Area", "Width * Height"}}),
        // Additional Structural Columns & Footings (5)
        MakeFam("COL_W14X90", "Steel Column W14x90", IfcElementType::Column,
                {{"Width", 0.369}, {"Depth", 0.356}, {"Height", 4.00}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("COL_HSS10X10", "Steel Column HSS10x10x1/2", IfcElementType::Column,
                {{"Width", 0.254}, {"Depth", 0.254}, {"Height", 4.00}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("COL_CONC_600", "Concrete Column 600x600", IfcElementType::Column,
                {{"Width", 0.60}, {"Depth", 0.60}, {"Height", 4.00}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("COL_TIMBER_250", "Mass Timber Column 250x250", IfcElementType::Column,
                {{"Width", 0.25}, {"Depth", 0.25}, {"Height", 3.60}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("FTG_SPREAD_1800", "Spread Footing 1800x1800x500", IfcElementType::Footing,
                {{"Width", 1.80}, {"Depth", 1.80}, {"Height", 0.50}}, {{"Volume", "Width * Depth * Height"}}),
        // Additional Beams (4)
        MakeFam("BM_W14X22", "Steel Beam W14x22", IfcElementType::Beam,
                {{"Width", 0.127}, {"Depth", 0.349}, {"Length", 4.50}}, {{"Volume", "Width * Depth * Length"}}),
        MakeFam("BM_W24X76", "Steel Girder W24x76", IfcElementType::Beam,
                {{"Width", 0.228}, {"Depth", 0.607}, {"Length", 9.00}}, {{"Volume", "Width * Depth * Length"}}),
        MakeFam("BM_CONC_400X600", "Concrete Beam 400x600", IfcElementType::Beam,
                {{"Width", 0.40}, {"Depth", 0.60}, {"Length", 6.00}}, {{"Volume", "Width * Depth * Length"}}),
        MakeFam("BM_JOIST_16K4", "Open-Web Steel Joist 16K4", IfcElementType::Beam,
                {{"Width", 0.10}, {"Depth", 0.406}, {"Length", 7.50}}, {{"Volume", "Width * Depth * Length"}}),
        // Additional Walls & Slabs (4)
        MakeFam("WALL_CMU_200", "CMU Concrete Block Wall 200mm", IfcElementType::Wall,
                {{"Length", 6.0}, {"Height", 3.6}, {"Thickness", 0.20}}, {{"Area", "Length * Height"}}),
        MakeFam("WALL_SHEAR_300", "RC Shear Wall 300mm", IfcElementType::Wall,
                {{"Length", 5.0}, {"Height", 3.6}, {"Thickness", 0.30}}, {{"Area", "Length * Height"}}),
        MakeFam("SLAB_CONC_200", "Concrete Floor Slab 200mm", IfcElementType::Slab,
                {{"Width", 6.0}, {"Depth", 6.0}, {"Height", 0.20}}, {{"Volume", "Width * Depth * Height"}}),
        MakeFam("ROOF_DECK_250", "Insulated Flat Roof Assembly", IfcElementType::Roof,
                {{"Width", 6.0}, {"Depth", 6.0}, {"Height", 0.25}}, {{"Area", "Width * Depth"}}),
        // Additional HVAC & Plumbing (6)
        MakeFam("HVAC_RTU_15TON", "Rooftop Unit 15-Ton", IfcElementType::Duct,
                {{"Width", 2.40}, {"Depth", 1.80}, {"Height", 1.45}, {"AirflowCFM", 6000.0}}),
        MakeFam("HVAC_EXHAUST_FAN", "Roof Exhaust Fan 1200 CFM", IfcElementType::Duct,
                {{"Width", 0.85}, {"Depth", 0.85}, {"Height", 0.70}, {"AirflowCFM", 1200.0}}),
        MakeFam("HVAC_FCU_800", "Fan Coil Unit 800 CFM", IfcElementType::Duct,
                {{"Width", 0.95}, {"Depth", 0.60}, {"Height", 0.32}, {"AirflowCFM", 800.0}}),
        MakeFam("PLM_WATER_HEATER", "Commercial Water Heater 100 Gal", IfcElementType::Pipe,
                {{"Width", 0.75}, {"Depth", 0.75}, {"Height", 1.65}, {"WSFU", 6.0}}),
        MakeFam("PLM_URINAL", "Wall-Mounted Urinal", IfcElementType::Pipe,
                {{"Width", 0.38}, {"Depth", 0.36}, {"Height", 0.62}, {"WSFU", 2.0}}),
        MakeFam("PLM_FLOOR_DRAIN", "Floor Drain 100mm", IfcElementType::Pipe,
                {{"Width", 0.25}, {"Depth", 0.25}, {"Height", 0.15}, {"DFU", 2.0}}),
        // Interior / FF&E (5)
        MakeFam("FFE_DESK_1600", "Office Workstation Desk 1600x800", IfcElementType::Generic,
                {{"Width", 1.60}, {"Depth", 0.80}, {"Height", 0.74}}),
        MakeFam("FFE_CONF_TABLE", "Conference Table 3000x1200", IfcElementType::Generic,
                {{"Width", 3.00}, {"Depth", 1.20}, {"Height", 0.74}}),
        MakeFam("FFE_CHAIR_TASK", "Ergonomic Task Chair", IfcElementType::Generic,
                {{"Width", 0.64}, {"Depth", 0.64}, {"Height", 1.05}}),
        MakeFam("FFE_CABINET_BASE", "Millwork Base Cabinet 900x600", IfcElementType::Generic,
                {{"Width", 0.90}, {"Depth", 0.60}, {"Height", 0.90}}),
        MakeFam("FFE_RACK_SERVER", "IT Server Rack 42U", IfcElementType::Generic,
                {{"Width", 0.60}, {"Depth", 1.07}, {"Height", 2.00}}),
    };
}

std::vector<FamilyDefinition> BuiltInFamilyCatalog::ByCategory(IfcElementType category) {
    std::vector<FamilyDefinition> out;
    for (auto& f : AllFamilies()) {
        if (f.category == category) out.push_back(std::move(f));
    }
    return out;
}

std::optional<FamilyDefinition> BuiltInFamilyCatalog::FindById(const std::string& familyId) {
    for (const auto& f : AllFamilies()) {
        if (f.familyId == familyId) return f;
    }
    return std::nullopt;
}

} // namespace spark3d::bim
