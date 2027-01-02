#include "spark3d/bim/mesh_reports.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/project_report.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <iomanip>
#include <set>
#include <sstream>

namespace spark3d::bim {

using json = nlohmann::json;

std::string BimMeshReports::ExportSceneMtl(const RenderScene& scene) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "# Spark Designer Wavefront Material Library\n";
    std::set<std::string> seen;
    for (const auto& node : scene.nodes) {
        if (!seen.insert(node.globalId).second) continue;
        out << "newmtl " << node.globalId << "_mat\n"
            << "Kd " << node.color.r << " " << node.color.g << " " << node.color.b << "\n"
            << "d " << node.color.a << "\n\n";
    }
    return out.str();
}

std::string BimMeshReports::ExportSceneAsciiStl(const RenderScene& scene) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "solid spark3d_bim\n";
    for (const auto& node : scene.nodes) {
        for (std::size_t i = 0; i + 2 < node.indices.size(); i += 3) {
            const auto& v0 = node.vertices[node.indices[i]];
            const auto& v1 = node.vertices[node.indices[i + 1]];
            const auto& v2 = node.vertices[node.indices[i + 2]];
            out << "  facet normal " << v0.normal.x << " " << v0.normal.y << " " << v0.normal.z << "\n"
                << "    outer loop\n"
                << "      vertex " << v0.position.x << " " << v0.position.y << " " << v0.position.z << "\n"
                << "      vertex " << v1.position.x << " " << v1.position.y << " " << v1.position.z << "\n"
                << "      vertex " << v2.position.x << " " << v2.position.y << " " << v2.position.z << "\n"
                << "    endloop\n"
                << "  endfacet\n";
        }
    }
    out << "endsolid spark3d_bim\n";
    return out.str();
}

std::string BimMeshReports::ExportElementsJsonl(const IfcDocument& doc) {
    std::ostringstream out;
    const PartAmounts amounts(doc);
    for (const auto& el : doc.Elements()) {
        json row = {
            {"globalId", el.globalId},
            {"name", el.name},
            {"entity", ToIfcEntityName(el.type)},
            {"discipline", ToDisciplineLabel(el.discipline)},
            {"levelId", el.levelGlobalId},
            {"material", el.materialName},
            {"phase", ToPhaseLabel(el.phase)},
            {"volumeM3", amounts.VolumeOf(el)},
        };
        out << row.dump() << "\n";
    }
    return out.str();
}

std::string BimMeshReports::GenerateMarkdownReport(const IfcDocument& doc) {
    const auto sum = BimProjectReport::ComputeSummary(doc);
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "# " << doc.ProjectName() << " — BIM Coordination Report\n\n"
        << "| Metric | Value |\n|---|---|\n"
        << "| Levels | " << sum.levelCount << " |\n"
        << "| Family Types | " << sum.familyTypeCount << " |\n"
        << "| Elements | " << sum.elementCount << " |\n"
        << "| Gross Floor Area | " << sum.grossFloorAreaM2 << " m² |\n"
        << "| Estimated Cost | $" << std::setprecision(0) << sum.totalEstimatedCost << " |\n"
        << "| Active Clashes | " << sum.clashCount << " |\n"
        << "| Audit Errors / Warnings | " << sum.auditErrorCount << " / " << sum.auditWarningCount << " |\n"
        << "| Fingerprint | `" << ComputeModelFingerprintHex(doc) << "` |\n";
    return out.str();
}

std::string BimMeshReports::ComputeModelFingerprintHex(const IfcDocument& doc) {
    // Deterministic 64-bit FNV-1a fingerprint over project name + sorted element IDs/bounds
    std::uint64_t hash = 14695981039346656037ULL;
    auto mix = [&](const std::string& s) {
        for (unsigned char c : s) {
            hash ^= static_cast<std::uint64_t>(c);
            hash *= 1099511628211ULL;
        }
    };
    mix(doc.ProjectName());
    for (const auto& el : doc.Elements()) {
        mix(el.globalId);
        mix(el.materialName);
        mix(std::to_string(static_cast<int>(SolidVolume(el) * 1000.0)));
    }
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << hash;
    return oss.str();
}

} // namespace spark3d::bim
