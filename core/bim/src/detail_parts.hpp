#pragma once

#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

inline constexpr const char* kReinforcement = "Reinforcement"; // The properties of the part that the details belong to
inline constexpr const char* kJointStart = "JointStart";
inline constexpr const char* kJointEnd = "JointEnd";
inline constexpr const char* kJointFoot = "JointFoot";
inline constexpr const char* kDetail = "Detail"; // The property of the details

/// "bar=16 spacing=200" as numbers, and back
[[nodiscard]] std::map<std::string, double> ValuesFrom(std::string_view text);

/// The part as a run along its line, or straight up for a column. Nothing when its section is no rectangle and `anySection`
/// is false.
struct StraightPart {
    SectionFrame frame;
    double width = 0.0;
    double height = 0.0;
};
[[nodiscard]] std::optional<StraightPart> StraightOf(const IfcElement& part, bool anySection);

[[nodiscard]] std::vector<IfcElement> BarsOf(const IfcElement& part, const Reinforcement& wanted);
[[nodiscard]] std::vector<IfcElement> JointParts(const IfcElement& part, JointPlace place, const SteelJoint& joint);

/// A new detail of the part, without a shape and an ID
[[nodiscard]] IfcElement DetailOf(const IfcElement& part, IfcElementType type, const char* kind, std::string name, const std::string& material);

} // namespace spark3d::bim
