#pragma once

#include "spark3d/bim/frame_solver.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/structure_check.hpp"

#include <string>
#include <vector>

/// The beams and columns of a building as lines that meet in nodes
namespace spark3d::bim {

struct StructureMember {
    const IfcElement* part = nullptr;
    bool isColumn = false;
    Vec3 a{};
    Vec3 b{};
    Vec3 side{0.0, 1.0, 0.0};
    Vec3 up{0.0, 0.0, 1.0};
    double width = 0.0;
    double height = 0.0;
    SectionValues values{};
    /// Where it meets others or ends, from its start to its end, and the pieces between
    std::vector<std::size_t> joints{};
    struct Piece {
        std::size_t bar = 0;
        std::size_t span = 0; // Between which two joints
    };
    std::vector<Piece> pieces{};
};

struct StructureModel {
    std::vector<FrameNode> nodes;
    std::vector<FrameBar> bars;
    std::vector<StructureMember> members;
    std::vector<std::size_t> memberOf;             // Of each bar
    std::vector<std::vector<std::size_t>> meeting; // The members at each node
    std::vector<std::string> notes;
};

[[nodiscard]] StructureModel ModelOf(const IfcDocument& building, const StructureLoads& loads);

/// Young's modulus in Pa
[[nodiscard]] double StiffnessOf(const std::string& material);
[[nodiscard]] bool IsSteel(const std::string& material);

/// The weight and the use of the floors on the bars, in N for each meter
struct FloorLoads {
    std::vector<double> weight; // For each bar
    std::vector<double> use;
    double weightN = 0.0; // Of the floors that rest on something
    double useN = 0.0;
    double onWallsN = 0.0;
};
[[nodiscard]] FloorLoads FloorLoadsOf(const IfcDocument& building, const StructureModel& model, double useN);

} // namespace spark3d::bim
