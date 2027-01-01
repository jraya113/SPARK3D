#include "assembly_engine_impl.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepExtrema_DistShapeShape.hxx>

#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// Gaps and collisions between parts.
namespace spark3d::assembly {

namespace {

kernel::Result<InterferenceReport> MeasureClearance(
    const TopoDS_Shape& a,
    const TopoDS_Shape& b,
    double requiredClearanceMm) {
    BRepExtrema_DistShapeShape dist(a, b);
    dist.Perform();
    if (!dist.IsDone()) {
        return kernel::Result<InterferenceReport>::Failure("BRepExtrema_DistShapeShape failed");
    }
    InterferenceReport r;
    r.minDistanceMm = dist.Value();
    r.requiredClearanceMm = requiredClearanceMm;
    bool overlaps = false;
    if (r.minDistanceMm <= kLinearTol) {
        const auto shared = kernel::KernelAdapter::SolidsOverlap(kernel::FromOcctShape(a), kernel::FromOcctShape(b));
        overlaps = !shared || shared.value; // if in doubt, warn
        r.isContact = !overlaps;
    }
    r.hasCollision = overlaps || (requiredClearanceMm > 0.0 &&
                                  r.minDistanceMm < requiredClearanceMm - kLinearTol);
    return kernel::Result<InterferenceReport>::Success(r);
}

} // namespace

kernel::Result<InterferenceReport> AssemblyEngine::CheckClearance(
    std::string_view instanceA,
    std::string_view instanceB,
    double requiredClearanceMm) const {
    const auto itA = impl_->instances.find(std::string(instanceA));
    const auto itB = impl_->instances.find(std::string(instanceB));
    if (itA == impl_->instances.end() || itB == impl_->instances.end()) {
        return kernel::Result<InterferenceReport>::Failure("CheckClearance: unknown instance ID");
    }
    const TopoDS_Shape sA = impl_->MaterializeInstance(itA->second);
    const TopoDS_Shape sB = impl_->MaterializeInstance(itB->second);
    if (sA.IsNull() || sB.IsNull()) {
        return kernel::Result<InterferenceReport>::Failure("CheckClearance: null shape");
    }
    try {
        auto r = MeasureClearance(sA, sB, requiredClearanceMm);
        if (!r) {
            r.error = "CheckClearance: " + r.error;
            return r;
        }
        r.value.instanceA = std::string(instanceA);
        r.value.instanceB = std::string(instanceB);
        return r;
    } catch (const Standard_Failure& ex) {
        return kernel::Result<InterferenceReport>::Failure(
            std::string("CheckClearance failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

std::vector<InterferenceReport> AssemblyEngine::CheckAllInterferences(
    double requiredClearanceMm) const {
    std::vector<InterferenceReport> hits;
    std::vector<std::string> ids;
    ids.reserve(impl_->instances.size());
    for (const auto& [id, inst] : impl_->instances) {
        ids.push_back(id);
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        for (std::size_t j = i + 1; j < ids.size(); ++j) {
            const auto r = CheckClearance(ids[i], ids[j], requiredClearanceMm);
            if (r && r.value.hasCollision) {
                hits.push_back(r.value);
            }
        }
    }
    return hits;
}

std::vector<InterferenceReport> AssemblyEngine::CheckDynamicSweep(
    std::string_view movingInstanceId,
    const kernel::Vec3& sweepTranslation,
    int steps,
    double requiredClearanceMm) const {
    std::vector<InterferenceReport> hits;
    const auto it = impl_->instances.find(std::string(movingInstanceId));
    if (it == impl_->instances.end() || steps < 1) {
        return hits;
    }
    const ComponentInstance baseInst = it->second;
    for (int s = 1; s <= steps; ++s) {
        const double t = static_cast<double>(s) / static_cast<double>(steps);
        ComponentInstance moved = baseInst;
        moved.transform.translation.x += sweepTranslation.x * t;
        moved.transform.translation.y += sweepTranslation.y * t;
        moved.transform.translation.z += sweepTranslation.z * t;
        const TopoDS_Shape sMoving = impl_->MaterializeInstance(moved);
        if (sMoving.IsNull()) continue;

        for (const auto& [otherId, otherInst] : impl_->instances) {
            if (otherId == movingInstanceId) continue;
            const TopoDS_Shape sOther = impl_->MaterializeInstance(otherInst);
            if (sOther.IsNull()) continue;
            auto r = MeasureClearance(sMoving, sOther, requiredClearanceMm);
            if (r && r.value.hasCollision) {
                r.value.instanceA = std::string(movingInstanceId);
                r.value.instanceB = otherId;
                hits.push_back(r.value);
                break;
            }
        }
    }
    return hits;
}

} // namespace spark3d::assembly
