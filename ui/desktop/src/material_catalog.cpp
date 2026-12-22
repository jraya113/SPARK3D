#include "material_catalog.hpp"

namespace spark3d::ui::desktop {

const std::vector<MaterialDef>& MaterialCatalog() {
    static const std::vector<MaterialDef> kCatalog = {
        {"Generic", 1000.0, "default", {
            {"default", "Default"},
            {"anodized_aluminum", "Anodized Aluminum"},
            {"powder_coated_steel", "Powder-Coated Steel"},
            {"brushed_stainless", "Brushed Stainless"},
            {"polycarbonate", "Polycarbonate"},
            {"glass", "Clear Glass"},
        }},
        {"Aluminum 6061", 2700.0, "anodized_aluminum", {
            {"anodized_aluminum", "Anodized Aluminum"},
            {"default", "Default (Machined)"},
        }},
        {"Steel, Mild", 7850.0, "powder_coated_steel", {
            {"powder_coated_steel", "Powder-Coated Steel"},
            {"default", "Default (Raw)"},
        }},
        {"Stainless Steel", 8000.0, "brushed_stainless", {
            {"brushed_stainless", "Brushed Stainless"},
            {"default", "Default (Polished)"},
        }},
        {"Polycarbonate", 1200.0, "polycarbonate", {
            {"polycarbonate", "Polycarbonate"},
            {"glass", "Clear Tint"},
            {"default", "Default"},
        }},
        {"Clear Glass", 2500.0, "glass", {
            {"glass", "Clear Glass"},
            {"default", "Default"},
        }},
    };
    return kCatalog;
}

} // namespace spark3d::ui::desktop
