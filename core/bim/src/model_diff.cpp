#include "spark3d/bim/model_diff.hpp"

#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>

namespace spark3d::bim {

namespace {

bool BoundsEqual(const Aabb3& a, const Aabb3& b, double tol) noexcept {
    return std::abs(a.min.x - b.min.x) <= tol &&
           std::abs(a.min.y - b.min.y) <= tol &&
           std::abs(a.min.z - b.min.z) <= tol &&
           std::abs(a.max.x - b.max.x) <= tol &&
           std::abs(a.max.y - b.max.y) <= tol &&
           std::abs(a.max.z - b.max.z) <= tol;
}

/// How far the shape was moved, or nothing when it is another one
std::optional<Vec3> MoveBetween(const IfcElement& before, const IfcElement& after, double tolerance) {
    const Vec3 move{after.bounds.min.x - before.bounds.min.x, after.bounds.min.y - before.bounds.min.y, after.bounds.min.z - before.bounds.min.z};
    const Aabb3 moved{{before.bounds.min.x + move.x, before.bounds.min.y + move.y, before.bounds.min.z + move.z},
                      {before.bounds.max.x + move.x, before.bounds.max.y + move.y, before.bounds.max.z + move.z}};
    if (!BoundsEqual(moved, after.bounds, tolerance)) {
        return std::nullopt;
    }
    if (before.shape != after.shape) {
        // The bounds of a wall stay when a window moves in it.
        const ElementMesh one = ShapeOf(before);
        const ElementMesh other = ShapeOf(after);
        const bool isSame = one.points.size() == other.points.size() &&
                            std::equal(one.points.begin(), one.points.end(), other.points.begin(), [&](const Vec3& a, const Vec3& b) {
                                return std::abs(a.x + move.x - b.x) <= tolerance && std::abs(a.y + move.y - b.y) <= tolerance && std::abs(a.z + move.z - b.z) <= tolerance;
                            });
        // Another program can write the same shape with other triangles.
        if (!isSame && std::abs(SolidVolume(before) - SolidVolume(after)) > 1.0e-6 + 1.0e-6 * SolidVolume(before)) {
            return std::nullopt;
        }
        if (!isSame && one.points.size() == other.points.size()) {
            return std::nullopt;
        }
    }
    return move;
}

std::vector<std::string> ChangesBetween(const IfcElement& before, const IfcElement& after, double tolerance) {
    std::vector<std::string> changes;
    const auto move = MoveBetween(before, after, tolerance);
    if (!move) {
        changes.emplace_back("shape");
    } else if (std::abs(move->x) > tolerance || std::abs(move->y) > tolerance || std::abs(move->z) > tolerance) {
        changes.emplace_back("place");
    }
    const auto compare = [&](const auto& a, const auto& b, const char* name) {
        if (a != b) {
            changes.emplace_back(name);
        }
    };
    compare(before.materialName, after.materialName, "material");
    compare(before.phase, after.phase, "phase");
    compare(before.familyTypeId, after.familyTypeId, "type");
    compare(before.name, after.name, "name");
    compare(before.levelGlobalId, after.levelGlobalId, "level");
    return changes;
}

double TotalCost(const IfcDocument& doc) {
    double c = 0.0;
    for (const auto& r : doc.BuildSchedule()) c += r.estimatedCost;
    return c;
}

} // namespace

ModelDiffReport BimModelDiff::Compare(
    const IfcDocument& baseline,
    const IfcDocument& revised,
    double geometryToleranceM) {
    ModelDiffReport report;
    const PartAmounts before(baseline);
    const PartAmounts after(revised);
    std::map<std::string, const IfcElement*> baseMap;
    for (const auto& el : baseline.Elements()) baseMap[el.globalId] = &el;

    std::map<std::string, const IfcElement*> revMap;
    for (const auto& el : revised.Elements()) revMap[el.globalId] = &el;

    for (const auto& [gid, revEl] : revMap) {
        auto it = baseMap.find(gid);
        if (it == baseMap.end()) {
            const double vol = after.VolumeOf(*revEl);
            report.entries.push_back({DiffKind::Added, gid, revEl->name,
                                      std::string("Added ") + ToIfcEntityName(revEl->type), vol});
            ++report.addedCount;
            report.deltaTotalVolumeM3 += vol;
            continue;
        }
        const IfcElement* baseEl = it->second;
        const auto changes = ChangesBetween(*baseEl, *revEl, geometryToleranceM);
        if (!changes.empty()) {
            std::ostringstream sum;
            sum << "Modified: ";
            for (std::size_t i = 0; i < changes.size(); ++i) {
                if (i > 0) sum << ", ";
                sum << changes[i];
            }
            const double dVol = after.VolumeOf(*revEl) - before.VolumeOf(*baseEl);
            report.entries.push_back({DiffKind::Modified, gid, revEl->name, sum.str(), dVol, changes});
            ++report.modifiedCount;
            report.deltaTotalVolumeM3 += dVol;
        }
    }

    for (const auto& [gid, baseEl] : baseMap) {
        if (revMap.find(gid) == revMap.end()) {
            const double dVol = -before.VolumeOf(*baseEl);
            report.entries.push_back({DiffKind::Removed, gid, baseEl->name,
                                      std::string("Removed ") + ToIfcEntityName(baseEl->type), dVol});
            ++report.removedCount;
            report.deltaTotalVolumeM3 += dVol;
        }
    }

    report.deltaEstimatedCost = TotalCost(revised) - TotalCost(baseline);
    return report;
}

std::string BimModelDiff::FormatReportText(const ModelDiffReport& report) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "BIM Revision Comparison Report\n"
        << "  Added: " << report.addedCount
        << " | Removed: " << report.removedCount
        << " | Modified: " << report.modifiedCount << "\n"
        << "  Delta Volume: " << report.deltaTotalVolumeM3 << " m^3"
        << " | Delta Est. Cost: $" << std::setprecision(0) << report.deltaEstimatedCost << "\n\n";
    out << std::setprecision(2);
    if (report.entries.empty()) {
        out << "No differences detected.\n";
    } else {
        for (const auto& e : report.entries) {
            const char* tag = (e.kind == DiffKind::Added) ? "+" : (e.kind == DiffKind::Removed ? "-" : "~");
            out << "[" << tag << "] " << e.globalId << " (" << e.name << "): "
                << e.summary << " [dV=" << e.deltaVolumeM3 << " m^3]\n";
        }
    }
    return out.str();
}

} // namespace spark3d::bim
