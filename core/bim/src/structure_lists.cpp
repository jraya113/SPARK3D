// The lists of steel parts and of reinforcement
#include "structure_lists.hpp"

#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <map>
#include <tuple>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kMm = 1000.0; // In a meter

bool IsSteel(const std::string& material) {
    std::string low;
    std::transform(material.begin(), material.end(), std::back_inserter(low), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return low.find("steel") != std::string::npos || low.find("stahl") != std::string::npos;
}

double LengthOf(const std::vector<Vec3>& line) {
    double sum = 0.0;
    for (std::size_t i = 1; i < line.size(); ++i) {
        sum += std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y, line[i].z - line[i - 1].z);
    }
    return sum;
}

/// Equal parts: what they are, their section or shape, their material and their length in mm
using Key = std::tuple<std::string, std::string, std::string, long>;

struct Group {
    std::vector<std::string> ids;
    double mass = 0.0;
};

Key KeyOf(const IfcElement& part) {
    if (part.type == IfcElementType::Rebar) {
        const auto form = FormOf(part);
        const bool isStraight = !form || form->line.size() <= 2;
        const double length = form ? LengthOf(form->line) : std::max({part.bounds.SizeX(), part.bounds.SizeY(), part.bounds.SizeZ()});
        const double size = form ? form->width : std::min({part.bounds.SizeX(), part.bounds.SizeY(), part.bounds.SizeZ()});
        return {isStraight ? "Bar" : "Stirrup", NumberText(std::round(size * kMm * 10.0) / 10.0) + " mm", part.materialName, std::lround(length * kMm)};
    }
    if (IsDetail(part)) {
        return {part.ifcClass == "IFCPLATE" ? "Plate" : "Bolts", part.name, part.materialName, 0};
    }
    const auto form = FormOf(part);
    const bool isRun = form && form->line.size() == 2;
    const double length = isRun ? LengthOf(form->line) : part.type == IfcElementType::Column ? part.bounds.SizeZ() : PlanSizeOf(part).length;
    std::string section = form ? form->section.name : std::string();
    if (section.empty()) {
        const double width = isRun ? form->width : part.bounds.SizeX();
        const double height = isRun ? form->height : part.bounds.SizeY();
        section = std::to_string(std::lround(width * kMm)) + " x " + std::to_string(std::lround(height * kMm)) + " mm";
    }
    return {KindName(part.type), section, part.materialName, std::lround(length * kMm)};
}

bool IsSteelPart(const IfcElement& part) {
    if (part.type == IfcElementType::Beam || part.type == IfcElementType::Column) {
        return IsSteel(part.materialName);
    }
    return IsDetail(part) && part.type != IfcElementType::Rebar;
}

std::map<Key, Group> GroupsOf(const IfcDocument& building, bool bars) {
    std::map<Key, Group> groups;
    const PartAmounts amounts(building);
    for (const auto& part : building.Elements()) {
        if (bars ? part.type == IfcElementType::Rebar : IsSteelPart(part)) {
            auto& group = groups[KeyOf(part)];
            group.ids.push_back(part.globalId);
            group.mass += amounts.MassOf(part);
        }
    }
    return groups;
}

} // namespace

Schedule StructureList(const IfcDocument& building, bool bars) {
    Schedule list{{{"Part", ""}, {bars ? "Diameter" : "Section", ""}, {"Material", ""}, {"Length", "m"}, {"Number", ""}, {"Weight", "kg"}}, {}};
    for (auto& [key, group] : GroupsOf(building, bars)) {
        const auto& [part, section, material, length] = key;
        const auto count = static_cast<double>(group.ids.size());
        list.lines.push_back({std::move(group.ids),
                              {{part, {}}, {section, {}}, {material, {}}, length > 0 ? ScheduleCell{{}, static_cast<double>(length) / kMm} : ScheduleCell{}, {{}, count}, {{}, group.mass}}});
    }
    return list;
}

std::vector<PieceToCut> PiecesToCut(const IfcDocument& building) {
    std::map<std::tuple<std::string, std::string, double>, PieceToCut> pieces;
    for (const bool bars : {false, true}) {
        for (const auto& [key, group] : GroupsOf(building, bars)) {
            const auto& [part, section, material, length] = key;
            if (length <= 0) { // Plates and bolts
                continue;
            }
            auto& piece = pieces[{section, material, static_cast<double>(length)}];
            piece.section = section;
            piece.material = material;
            piece.lengthM = static_cast<double>(length) / kMm;
            piece.ids.insert(piece.ids.end(), group.ids.begin(), group.ids.end());
        }
    }
    std::vector<PieceToCut> out;
    for (auto& [key, piece] : pieces) {
        out.push_back(std::move(piece));
    }
    return out;
}

} // namespace spark3d::bim
