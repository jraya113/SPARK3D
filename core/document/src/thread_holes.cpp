#include "thread_holes.hpp"

#include "feature_support.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace spark3d::document {

using namespace support;

namespace {

/// A piece of the wall of a hole, in the direction of the drill.
struct HoleWall {
    int faceIndex = 0;
    double start = 0.0;
    double length = 0.0;
    bool isAlong = true; // Its axis points the way of the drill
};

/// The pieces of the wall of `hole`. There are several when it goes through a gap.
std::vector<HoleWall> WallsOf(const Shape& body, const kernel::HoleSpec& hole) {
    const Vec3 into = UnitOr(hole.axis.direction, {0, 0, -1});
    std::vector<HoleWall> walls;
    const auto faces = KernelAdapter::EnumerateFaces(body);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (faces[i].surfaceType != kernel::FaceSurfaceType::Cylinder) {
            continue;
        }
        const auto wall = kernel::DescribeCylinderFace(body, static_cast<int>(i));
        if (!wall || std::abs(wall.value.radius - 0.5 * hole.diameter) > kTolerance) {
            continue;
        }
        const double lean = Dot(wall.value.axis.direction, into);
        const Vec3 from = wall.value.axis.origin - hole.axis.origin;
        const double along = Dot(from, into);
        if (std::abs(std::abs(lean) - 1.0) > kTolerance || Length(from - into * along) > 10.0 * kTolerance) {
            continue;
        }
        walls.push_back({static_cast<int>(i), lean > 0.0 ? along : along - wall.value.length, wall.value.length, lean > 0.0});
    }
    return walls;
}

} // namespace

kernel::Result<Shape> ThreadHoles(Shape body, const std::vector<kernel::HoleSpec>& holes, double pitch, double depth, bool leftHanded,
                                  kernel::TopologyHistory& history, std::vector<ToolStep>* steps) {
    for (const auto& hole : holes) {
        for (const auto& wall : WallsOf(body, hole)) {
            const double length = depth > 0.0 ? std::min(wall.length, depth - wall.start) : wall.length;
            if (length < pitch) {
                continue;
            }
            // Every cut numbers the faces anew.
            const auto now = WallsOf(body, hole);
            const auto same = std::find_if(now.begin(), now.end(), [&](const auto& other) {
                return std::abs(other.start - wall.start) < 1.0e-4 && std::abs(other.length - wall.length) < 1.0e-4;
            });
            if (same == now.end()) {
                continue;
            }
            kernel::ThreadCut cut;
            cut.faceIndex = same->faceIndex;
            cut.pitch = pitch;
            cut.length = length;
            cut.fromFarEnd = !same->isAlong;
            cut.leftHanded = leftHanded;
            kernel::TopologyHistory cutHistory;
            Shape groove;
            const auto threaded = kernel::CutThread(body, cut, &cutHistory, &groove);
            if (!threaded) {
                return threaded;
            }
            body = threaded.value;
            history = kernel::JoinHistories(history, cutHistory);
            if (steps) {
                steps->push_back({kernel::BooleanOp::Cut, groove});
            }
        }
    }
    return kernel::Result<Shape>::Success(body);
}

} // namespace spark3d::document
