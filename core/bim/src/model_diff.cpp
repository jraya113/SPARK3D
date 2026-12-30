#include "spark3d/bim/model_diff.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <cmath>
#include <iomanip>
#include <map>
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
        std::vector<std::string> changes;
        if (!BoundsEqual(baseEl->bounds, revEl->bounds, geometryToleranceM)) changes.push_back("geometry");
        if (baseEl->materialName != revEl->materialName) changes.push_back("material");
        if (baseEl->phase != revEl->phase) changes.push_back("phase");
        if (baseEl->familyTypeId != revEl->familyTypeId) changes.push_back("type");
        if (baseEl->name != revEl->name) changes.push_back("name");
        if (!changes.empty()) {
            std::ostringstream sum;
            sum << "Modified: ";
            for (std::size_t i = 0; i < changes.size(); ++i) {
                if (i > 0) sum << ", ";
                sum << changes[i];
            }
            const double dVol = after.VolumeOf(*revEl) - before.VolumeOf(*baseEl);
            report.entries.push_back({DiffKind::Modified, gid, revEl->name, sum.str(), dVol});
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
