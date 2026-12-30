#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

enum class MepFittingKind {
    Elbow90,
    Tee,
    Reducer,
};

struct MepPort {
    std::string id;
    Vec3 position{};
    Vec3 direction{1.0, 0.0, 0.0};
    double sizeM = 0.25;
    std::string connectedElementId;
};

struct MepRouteResult {
    std::string routePrefix;
    std::vector<Vec3> waypoints;
    std::vector<std::string> segmentIds;
    std::vector<std::string> fittingIds;
    std::size_t elbowCount = 0;
    double totalLengthM = 0.0;
    double estimatedPressureDropPa = 0.0;
    bool avoidedObstacles = false;
};

/// Pure C++20 connected MEP routing engine (zero Qt).
/// Routes orthogonal 3D ducts/pipes around solid structural obstacles with automatic 90-deg elbows.
class MepRouter {
public:
    /// Computes an orthogonal obstacle-avoiding route from `start` to `end` and authors
    /// connected duct/pipe segments + elbow fittings into `doc`.
    [[nodiscard]] static Result<MepRouteResult> RouteOrthogonal(
        IfcDocument& doc,
        const std::string& routePrefix,
        const std::string& levelGlobalId,
        IfcElementType kind, // Duct or Pipe
        const Vec3& start,
        const Vec3& end,
        double sizeM = 0.25,
        double verticalClearanceOffsetM = 0.45);

    /// Estimates straight-run + bend minor-loss pressure drop (Pa).
    [[nodiscard]] static double EstimatePressureDropPa(
        double totalLengthM,
        std::size_t elbowCount,
        double sizeM,
        bool isDuct = true);

    /// Places a parametric 3-way Tee branch fitting element at `center`.
    [[nodiscard]] static Result<std::string> AddTeeFitting(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& levelGlobalId,
        IfcElementType kind,
        const Vec3& center,
        double mainSizeM,
        double branchSizeM);

    /// Places a parametric concentric Reducer transition fitting between `sizeAM` and `sizeBM`.
    [[nodiscard]] static Result<std::string> AddReducerFitting(
        IfcDocument& doc,
        const std::string& globalId,
        const std::string& levelGlobalId,
        IfcElementType kind,
        const Vec3& center,
        double sizeAM,
        double sizeBM,
        double lengthM = 0.40);
};

} // namespace spark3d::bim
