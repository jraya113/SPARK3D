#include "spark3d/rocketry/materials.hpp"

#include <array>

namespace spark3d::rocketry {

const std::vector<RocketMaterial>& RocketMaterials() {
    // Shear moduli:
    // - Balsa and basswood: USDA Wood Handbook (GTR-190), tables 5-1, 5-3a and 5-5a. The modulus of
    //   elasticity in bending, raised by 10 %, times the smaller ratio G_LT/E_L.
    // - Birch plywood: Handbook of Finnish Plywood, table 3-7, panel shear.
    // - PLA, ABS and polycarbonate: E / (2 (1 + v)) of the material library. A print can be weaker.
    // - Fiberglass and carbon fiber: ACP Composites, fabric with the fibers along the edges.
    // - Aluminum: 6061-T6 in the material library.
    static const std::vector<RocketMaterial> kMaterials{
        {"Cardboard", 680.0},
        {"Balsa", 170.0, 138.0},
        {"Birch plywood", 630.0, 620.0},
        {"Polystyrene", 1050.0},
        {"Basswood", 500.0, 511.0},
        {"PLA, printed solid", 1240.0, 1338.0},
        {"PETG, printed solid", 1270.0},
        {"ABS, printed solid", 1040.0, 839.0},
        {"Fiberglass", 1850.0, 4000.0},
        {"Carbon fiber", 1600.0, 5000.0},
        {"Phenolic tube", 950.0},
        {"Polycarbonate", 1200.0, 803.0},
        {"Aluminum", 2700.0, 26000.0},
    };
    return kMaterials;
}

const char* LibraryName(int index) {
    constexpr std::array kNames{"", "Balsa", "", "", "Basswood, American", "PLA", "", "ABS",
                                "Glass Epoxy Laminate (FR-4, G10)", "", "", "Polycarbonate", "Aluminum 6061-T6"};
    return index >= 0 && index < static_cast<int>(kNames.size()) ? kNames[static_cast<std::size_t>(index)] : "";
}

} // namespace spark3d::rocketry
