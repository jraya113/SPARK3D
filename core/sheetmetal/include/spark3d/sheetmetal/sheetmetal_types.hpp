#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <vector>

namespace spark3d::sheetmetal {

enum class BendReliefType {
    None,
    Rectangular,
    Round,
};

struct SheetMetalRule {
    double thicknessMm = 2.0;
    double bendRadiusMm = 2.0;
    double kFactor = 0.44;
    double reliefWidthMm = 2.0;
    double reliefDepthMm = 3.0;
};

struct BendTableRow {
    std::string bendId;
    double angleDeg = 90.0;
    double radiusMm = 2.0;
    double kFactor = 0.44;
    double bendAllowanceMm = 0.0;
    double bendDeductionMm = 0.0;
    std::string direction = "UP"; // "UP" or "DOWN"
};

struct BendLine2D {
    std::string bendId;
    kernel::Vec2 start{};
    kernel::Vec2 end{};
    double angleDeg = 90.0;
    std::string direction = "UP"; // "UP" or "DOWN"
};

struct FlatPolyline2D {
    std::vector<kernel::Vec2> points;
    bool closed = true;
};

struct FlangeSpec {
    std::string id;
    // Overall outside length, bend included. For a hem, measured from the outermost point of the fold.
    double flangeLengthMm = 25.0;
    double bendAngleDeg = 90.0;
    double bendRadiusMm = -1.0;   // < 0 uses rule.bendRadiusMm, or half of hemGapMm for a hem
    double kFactor = -1.0;        // < 0 uses rule.kFactor
    BendReliefType reliefType = BendReliefType::Rectangular;
    bool isHem = false;
    double hemGapMm = 0.5;
    std::string direction = "UP";
};

struct FlatPattern2D {
    std::vector<FlatPolyline2D> outerContours;
    std::vector<BendLine2D> bendLines;
    std::vector<BendTableRow> bendTable;
    double developedLengthMm = 0.0;
    double widthMm = 0.0;
    double thicknessMm = 2.0;
    double bendRadiusMm = 2.0;
    double kFactor = 0.44;
};

} // namespace spark3d::sheetmetal
