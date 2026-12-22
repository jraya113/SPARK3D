#include "spark3d/rocketry/materials.hpp"

namespace spark3d::rocketry {

const std::vector<RocketMaterial>& RocketMaterials() {
    static const std::vector<RocketMaterial> kMaterials{
        {"Cardboard", 680.0},
        {"Balsa", 170.0},
        {"Birch plywood", 630.0},
        {"Polystyrene", 1050.0},
        {"Basswood", 500.0},
        {"PLA, printed solid", 1240.0},
        {"PETG, printed solid", 1270.0},
        {"ABS, printed solid", 1040.0},
        {"Fiberglass", 1850.0},
        {"Carbon fiber", 1600.0},
        {"Phenolic tube", 950.0},
        {"Polycarbonate", 1200.0},
        {"Aluminum", 2700.0},
    };
    return kMaterials;
}

} // namespace spark3d::rocketry
