#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

enum class AuditSeverity {
    Info,
    Warning,
    Error,
};

struct AuditIssue {
    AuditSeverity severity = AuditSeverity::Warning;
    std::string code;
    std::string elementGlobalId;
    std::string message;
};

struct ModelAuditReport {
    std::size_t elementCount = 0;
    std::size_t levelCount = 0;
    std::size_t familyTypeCount = 0;
    std::size_t errorCount = 0;
    std::size_t warningCount = 0;
    std::size_t infoCount = 0;
    std::vector<AuditIssue> issues;

    [[nodiscard]] bool IsClean() const noexcept { return errorCount == 0 && warningCount == 0; }
};

/// Pure headless C++20 Revit-style Warnings & Model Audit tool (zero Qt).
/// Validates referential integrity, hosting rules, geometry validity,
/// types, cross-discipline clashes, the property line, and duct speeds. CheckStructure looks at beams and columns.
class BimModelAudit {
public:
    [[nodiscard]] static ModelAuditReport RunAudit(const IfcDocument& doc);
    [[nodiscard]] static std::string FormatReportText(const ModelAuditReport& report);
    [[nodiscard]] static const char* SeverityLabel(AuditSeverity severity) noexcept;
};

} // namespace spark3d::bim
