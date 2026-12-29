#include "modeled_threads.hpp"

#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::generators {

namespace {

using kernel::Result;
using kernel::Shape;

constexpr double kSame = 1.0e-4;
constexpr double kChamfer = 0.6; // At the ends of a thread, in pitches

/// Finds the round face with this radius and cuts the thread into it, from its lower end.
Result<Shape> CutInto(const Shape& part, double radius, const PartThread& thread, bool isHole, kernel::TopologyHistory* history) {
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(part)) {
        if (face.surfaceType != kernel::FaceSurfaceType::Cylinder) {
            continue;
        }
        const auto wall = kernel::DescribeCylinderFace(part, face.index);
        if (!wall || std::abs(wall.value.radius - radius) > kSame || kernel::IsHoleWall(part, face.index) != isHole) {
            continue;
        }
        kernel::ThreadCut cut;
        cut.faceIndex = face.index;
        cut.pitch = thread.pitch;
        cut.length = thread.length > 0.0 ? std::min(thread.length, wall.value.length) : wall.value.length;
        cut.fromFarEnd = wall.value.axis.direction.z < 0.0;
        if (!isHole) {
            const auto& axis = wall.value.axis;
            const double top = std::max(axis.origin.z, axis.origin.z + axis.direction.z * wall.value.length);
            cut.before = kChamfer * thread.pitch;
            cut.after = std::abs(top + cut.before) < kSame ? cut.before : 0.0; // A rod or a set screw
        }
        return kernel::CutThread(part, cut, history);
    }
    return Result<Shape>::Failure("It has no round face for its thread");
}

} // namespace

double CoreOfNut(double diameter, double pitch) {
    return diameter - 1.25 * 0.5 * std::sqrt(3.0) * pitch; // ISO 68-1
}

Result<Shape> CutShankThread(const Shape& screw, const PartThread& thread, kernel::TopologyHistory* history) {
    return CutInto(screw, 0.5 * thread.diameter, thread, false, history);
}

Result<Shape> CutNutThread(const Shape& nut, const PartThread& thread, kernel::TopologyHistory* history) {
    return CutInto(nut, 0.5 * CoreOfNut(thread.diameter, thread.pitch), thread, true, history);
}

} // namespace spark3d::generators
