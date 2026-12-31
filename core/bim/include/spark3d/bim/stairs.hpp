#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <optional>
#include <string>
#include <vector>

/// Stairs with flights and landings, ramps, and the railings beside them
namespace spark3d::bim {

enum class StairPlan { Straight, Quarter, Half }; // How far it turns on its landing

struct StairWish {
    StairPlan plan = StairPlan::Straight;
    Vec3 start{};         // In the middle of the first step's edge
    double degrees = 0.0; // The way that it starts in, counterclockwise from x
    bool turnsLeft = true;
    double width = 1.2;
    double tread = 0.28; // Depth of a step
    int steps = 17;
    double gap = 0.2; // Between the two flights of a stair that turns around
    double slab = 0.15;
};
/// The form of such a stair. `height` is from floor to floor.
[[nodiscard]] PartForm StairForm(const StairWish& wish, double height);
/// Makes a stair or a ramp wider or narrower. Its landings and flights move apart, so that the steps keep their depth.
void SetClimbWidth(PartForm& form, double width);
/// The least number of steps that are no higher than this
[[nodiscard]] int StepsFor(double height, double highest = 0.178);

struct StairSizes {
    double riser = 0.0;
    double tread = 0.0; // The least one
    double width = 0.0;
    int flights = 0;
    int landings = 0;
    double slope = 0.0; // Of ramps: meters up for each meter, the most
};
/// Nothing for stairs that are only a shape
[[nodiscard]] std::optional<StairSizes> StairSizesOf(const IfcElement& stair);

/// The foot of a railing along one side of a stair or a ramp, `inset` inside its edge
[[nodiscard]] std::vector<Vec3> RailingLine(const PartForm& climb, bool left, double inset);

Result<std::string> AddStairs(IfcDocument& building, const std::string& id, const std::string& name, const std::string& baseLevel, const std::string& topLevel, const StairWish& wish,
                              const std::string& material);
/// `line` is its middle, seen from above. It starts on the level and rises by `rise` in all.
Result<std::string> AddRamp(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, std::vector<Vec3> line, double width, double rise, double slab,
                            const std::string& material);

struct RailingSizes {
    double height = 0.9;
    double post = 0.04;
    double between = 1.2; // Posts
    double bars = 0.11;   // From bar to bar. 0 without bars
};
/// The heights of the points count from the level.
Result<std::string> AddRailing(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, std::vector<Vec3> line, const RailingSizes& sizes,
                               const std::string& material);
/// One on each side of a stair or a ramp. They follow it when it changes. Gives back their IDs.
Result<std::vector<std::string>> AddRailingsTo(IfcDocument& building, const std::string& stair, const RailingSizes& sizes, const std::string& material);

} // namespace spark3d::bim
