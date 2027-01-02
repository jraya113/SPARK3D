#include "sample_files.hpp"

#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/stairs.hpp"

#include <stdexcept>
#include <string>
#include <utility>

namespace spark3d::tests::samples {

namespace {

template <class Made>
void Expect(const bim::Result<Made>& made) {
    if (!made) {
        throw std::logic_error(made.error);
    }
}

bim::IfcElement Part(const char* id, bim::IfcElementType type, bim::PartForm form) {
    bim::IfcElement part;
    part.globalId = id;
    part.name = id;
    part.type = type;
    part.levelGlobalId = "LVL_1";
    part.materialName = "Concrete C30";
    bim::SetForm(part, std::move(form));
    return part;
}

} // namespace

/// A part of each kind that is made from a line or an outline
Files Building(const Folder&) {
    using enum bim::IfcElementType;
    bim::IfcDocument building;
    building.AddLevel({"LVL_1", "Ground", 0.0});
    building.AddLevel({"LVL_2", "Upper", 3.0});
    const std::vector<bim::Vec3> outline{{0, 0, 0}, {10, 0, 0}, {10, 6, 0}, {0, 6, 0}};
    building.AddElement(Part("WALL_1", Wall, bim::RunForm({0, 0, 0}, {10, 0, 0}, 0.3, 3.0)));
    building.AddElement(Part("WALL_2", Wall, bim::RunForm({10, 0, 0}, {12, 6, 0}, 0.3, 3.0)));
    auto door = Part("DOOR_1", Door, bim::RunForm({2, 0, 0}, {3, 0, 0}, 0.3, 2.1));
    door.hostGlobalId = "WALL_1";
    building.AddElement(door);
    building.AddElement(Part("SLAB_1", Slab, bim::AreaForm({outline}, 0.2)));
    building.AddElement(Part("BEAM_1", Beam, bim::RunForm({0, 3, 2}, {10, 3, 4}, 0.2, 0.3)));
    building.AddElement(Part("PIPE_1", Pipe, bim::RunForm({0, 5, 2}, {10, 5, 2}, 0.1, 0.1)));
    Expect(bim::AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", {bim::StairPlan::Half}, "Concrete C30"));
    Expect(bim::AddRailingsTo(building, "STAIR_1", {}, "Steel S235"));
    Expect(bim::AddRamp(building, "RAMP_1", "Ramp", "LVL_1", {{20, 0, 0}, {26, 0, 0}}, 1.2, 0.5, 0.15, "Concrete C30"));
    Expect(bim::AddGlassWall(building, "GLASS_1", "Glass Wall", "LVL_1", {0, 9, 0}, {6, 9, 0}, {}, "Aluminum 6063-T5"));
    auto roof = bim::AreaForm({outline}, 0.2);
    roof.slopes = {0.5, 0.5, 0.5, 0.5};
    building.AddElement(Part("ROOF_1", Roof, roof));
    bim::UpdateShapes(building);
    auto own = bim::BuildingText().Write(building);
    // Openings are cut only into the walls of other programs.
    auto others = own;
    const std::string name = "'Spark Designer','Spark Designer'";
    const auto at = others.find(name);
    if (at == std::string::npos) {
        throw std::logic_error("The file doesn't name its program.");
    }
    others.replace(at, name.size(), "'Other','Other'");
    return {std::move(own), std::move(others)};
}

} // namespace spark3d::tests::samples
