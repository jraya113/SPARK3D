#include "spark3d/rocketry/materials.hpp"

#include <array>

namespace spark3d::rocketry {

const std::vector<RocketMaterial>& RocketMaterials() {
    // Shear moduli:
    // - Balsa and basswood: USDA Wood Handbook (GTR-190), tables 5-1, 5-3a and 5-5a. The modulus of
    //   elasticity in bending, raised by 10 %, times the smaller ratio G_LT/E_L.
    // - Birch plywood: Handbook of Finnish Plywood, table 3-7, panel shear.
    // - PLA, ABS, polycarbonate and acetal: E / (2 (1 + v)) of the material library. A print can be weaker.
    // - PETG: the same for 3D Printed PETG. The library has no v of it, so 0.40, the high and careful end for PETG.
    // - Fiberglass and carbon fiber: ACP Composites, fabric with the fibers along the edges.
    // - Aluminum: 6061-T6 in the material library.
    // Young's moduli and the strength in compression, the careful end where sources differ:
    // - Cardboard: kraft paper across its fibers, 1.4 to 2.9 GPa, by Urbanik, Lee and Johnson, Column
    //   Compression Strength of Tubular Packaging Forms Made from Paper, 2006. The strength is that
    //   of the paper tubes for the Paper House, tested at Waseda University in 1991, by Latka, Paper
    //   in Architecture, 2017.
    // - Phenolic: typical values of the paper phenolic tube Norplex-Micarta RT629. It is denser than
    //   the usual rocket tube.
    // - Fiberglass and carbon fiber: ACP Composites, the same fabric.
    // - The others: the material library. The yield strength where compression is not listed, and
    //   for polystyrene the strength in tension.
    static const std::vector<RocketMaterial> kMaterials{
        {"Cardboard", 680.0, 0.0, 2000.0, 11.0},
        {"Balsa", 170.0, 138.0, 3378.0, 14.9},
        {"Birch plywood", 630.0, 620.0},
        {"Polystyrene", 1050.0, 0.0, 3000.0, 46.0},
        {"Basswood", 500.0, 511.0, 10066.0, 32.6},
        {"PLA, printed solid", 1240.0, 1338.0, 3640.0, 35.9},
        {"PETG, printed solid", 1270.0, 536.0, 1500.0, 47.0},
        {"ABS, printed solid", 1040.0, 839.0, 2300.0, 44.1},
        {"Fiberglass", 1850.0, 4000.0, 25000.0, 425.0},
        {"Carbon fiber", 1600.0, 5000.0, 70000.0, 570.0},
        {"Phenolic tube", 950.0, 0.0, 3800.0, 155.0},
        {"Polycarbonate", 1200.0, 803.0, 2200.0, 80.0},
        {"Aluminum", 2700.0, 26000.0, 68900.0, 276.0},
        {"Acetal (Delrin)", 1420.0, 1113.0, 3050.0, 67.3},
    };
    return kMaterials;
}

const char* LibraryName(int index) {
    constexpr std::array kNames{"", "Balsa", "", "", "Basswood, American", "PLA", "3D Printed PETG", "ABS",
                                "Glass Epoxy Laminate (FR-4, G10)", "", "", "Polycarbonate", "Aluminum 6061-T6",
                                "Acetal Homopolymer (POM-H)"};
    return index >= 0 && index < static_cast<int>(kNames.size()) ? kNames[static_cast<std::size_t>(index)] : "";
}

} // namespace spark3d::rocketry
