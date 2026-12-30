#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

struct ProjectSummary {
    std::size_t levelCount = 0;
    std::size_t familyTypeCount = 0;
    std::size_t elementCount = 0;
    double grossFloorAreaM2 = 0.0;
    double totalVolumeM3 = 0.0;
    double totalEstimatedCost = 0.0;
    int totalOccupants = 0;
    std::size_t clashCount = 0;
    std::size_t auditErrorCount = 0;
    std::size_t auditWarningCount = 0;
};

/// Pure headless C++20 Revit-style Project Summary, Element Search/Filter,
/// and standalone HTML Coordination & Clash Report generator (zero Qt).
class BimProjectReport {
public:
    [[nodiscard]] static ProjectSummary ComputeSummary(const IfcDocument& doc);

    /// Case-insensitive substring search across GlobalId, Name, Material,
    /// IFC Entity name, FamilyTypeId, and Phase label.
    [[nodiscard]] static std::vector<IfcElement> SearchElements(
        const IfcDocument& doc,
        std::string_view query);

    /// Generates a self-contained HTML coordination report with KPI cards,
    /// embedded Level 1 SVG floor plan, clash register, QTO/cost table, and audit log.
    [[nodiscard]] static std::string GenerateHtmlReport(const IfcDocument& doc);

    [[nodiscard]] static Result<bool> WriteHtmlFile(
        const std::string& htmlContent,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
