#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

enum class MakingWay { Milling,  // From a block
                       Turning,  // From a round bar along the longest side
                       Printing, // In layers of plastic or metal
                       Sheet };  // Cut from a sheet and bent

/// What the shop pays and how fast it works. Money has no currency: all prices are in the same one.
struct ShopRates {
    double materialPerKg = 4.0;
    double hour = 70.0;          // Of the machine with its operator
    double setupMinutes = 30.0;  // For each batch and each time that the part is clamped
    double removal = 40.0;       // cm3 per minute that a mill or lathe takes away
    double finishing = 60.0;     // cm2 per minute
    double holeSeconds = 25.0;   // For each hole
    double printing = 20.0;      // cm3 per hour that a printer lays down
    double infill = 0.3;         // The share of the inside that is filled
    double cutting = 3000.0;     // mm per minute along the outline of a sheet
    double bendSeconds = 20.0;   // For each bend
    double extra = 0.0;          // Percent on top of everything, such as for profit
};

/// What to start from for each way of making a part.
[[nodiscard]] ShopRates UsualRates(MakingWay way);

struct CostLine {
    enum class Kind { Material,
                      Setup,
                      Removal,
                      Finishing,
                      Holes,
                      Printing,
                      Cutting,
                      Bending,
                      Extra };
    Kind kind = Kind::Material;
    double amount = 0.0;  // kg, minutes, or a number of holes or bends
    double minutes = 0.0; // For each part
    double cost = 0.0;    // For each part
};

struct CostEstimate {
    std::vector<CostLine> lines;
    double each = 0.0;
    double all = 0.0;
    double minutes = 0.0;  // For each part, with its share of the setup
    double stockKg = 0.0;  // What is bought
    double partKg = 0.0;
};

/// Estimates what `count` pieces of a body cost. It is a rough figure from sizes, not a quotation.
[[nodiscard]] kernel::Result<CostEstimate> EstimateCost(const ICommandSession& session, const std::string& bodyId, MakingWay way,
                                                        const ShopRates& rates, double density, int count);
/// The way that suits the shape of the body.
[[nodiscard]] MakingWay LikelyWay(const ICommandSession& session, const std::string& bodyId);

} // namespace spark3d::document
