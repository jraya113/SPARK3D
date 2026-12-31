#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <optional>
#include <string>
#include <vector>

/// Lists of what a building is made of. Some of their cells can be changed, and then the parts change.
namespace spark3d::bim {

enum class ScheduleKind { Parts, // By kind, level and material
                          Openings,
                          Rooms,
                          Materials,
                          Types,
                          Steel, // Beams, columns, plates and bolts
                          Bars,  // Reinforcement
                          Runs,  // Ducts and pipes with their bends and branches
                          Equipment,
                          Circuits };

struct ScheduleColumn {
    enum class Field { None, // Cannot be changed
                       Mark,
                       Name,
                       Material,
                       Width,
                       Height,
                       Sill,
                       Cost };
    std::string name; // In English
    std::string unit; // Such as "m3", "kg" or nothing
    Field field = Field::None;
};

struct ScheduleCell {
    std::string text{};
    std::optional<double> number{};
};

struct ScheduleLine {
    std::vector<std::string> ids; // The parts in this line, or the one type
    std::vector<ScheduleCell> cells;
};

struct Schedule {
    std::vector<ScheduleColumn> columns;
    std::vector<ScheduleLine> lines;
};

[[nodiscard]] Schedule ScheduleOf(const IfcDocument& building, ScheduleKind kind);

/// Gives the parts of a line the value that the user typed. Sizes are in meters. When it does not fit, nothing changes.
Result<bool> ChangeSchedule(IfcDocument& building, ScheduleKind kind, const std::vector<std::string>& ids, ScheduleColumn::Field field, const std::string& value);

/// Beams and columns of steel and bars of reinforcement with the same section, material and length
struct PieceToCut {
    std::string section;
    std::string material;
    double lengthM = 0.0; // To the millimeter
    std::vector<std::string> ids{};
};
[[nodiscard]] std::vector<PieceToCut> PiecesToCut(const IfcDocument& building);

} // namespace spark3d::bim
