#include "spark3d/bim/model_audit.hpp"

#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/rooms.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace spark3d::bim {

namespace {

/// What stands beyond the property line or too close to it
void AddSiteFaults(const IfcDocument& doc, ModelAuditReport& report) {
    for (const auto& fault : SiteFaultsOf(doc)) {
        const auto part = doc.FindElement(fault.part);
        const std::string far = std::to_string(std::lround(fault.distance * 1000.0)) + " mm";
        const std::string what = fault.isOutside ? " stands " + far + " beyond the property line." : " is only " + far + " away from the property line, less than the setback.";
        ++report.warningCount;
        report.issues.push_back({AuditSeverity::Warning, "AUD-PROPERTY-LINE", fault.part, (part ? part->name : fault.part) + what});
    }
}

std::string NameOf(const IfcElement& part) {
    return part.name.empty() ? part.globalId : part.name;
}

/// The kinds that people choose a type for. Ducts, devices and reinforcement have their sizes themselves.
bool NeedsType(const IfcElement& part) {
    switch (part.type) {
    case IfcElementType::Space:
    case IfcElementType::Duct:
    case IfcElementType::Pipe:
    case IfcElementType::Rebar:
    case IfcElementType::Generic: return false;
    default: return !IsDetail(part);
    }
}

/// Faults come first, and what is only about types comes last.
void Sort(ModelAuditReport& report) {
    const auto rank = [](const AuditIssue& each) { return each.severity == AuditSeverity::Error ? 0 : each.severity == AuditSeverity::Info ? 3 : each.code == "AUD-NO-TYPE" ? 2 : 1; };
    std::stable_sort(report.issues.begin(), report.issues.end(), [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
}

} // namespace

const char* BimModelAudit::SeverityLabel(AuditSeverity severity) noexcept {
    switch (severity) {
    case AuditSeverity::Error:   return "ERROR";
    case AuditSeverity::Warning: return "WARNING";
    case AuditSeverity::Info:    return "INFO";
    default:                     return "INFO";
    }
}

ModelAuditReport BimModelAudit::RunAudit(const IfcDocument& doc) {
    if (HasSiteParts(doc)) {
        auto report = RunAudit(WithoutSite(doc));
        AddSiteFaults(doc, report);
        Sort(report);
        return report;
    }
    ModelAuditReport report;
    report.elementCount = doc.Elements().size();
    report.levelCount = doc.Levels().size();
    report.familyTypeCount = doc.FamilyTypes().size();

    auto push = [&](AuditSeverity sev, std::string code, std::string gid, std::string msg) {
        if (sev == AuditSeverity::Error) ++report.errorCount;
        else if (sev == AuditSeverity::Warning) ++report.warningCount;
        else ++report.infoCount;
        report.issues.push_back({sev, std::move(code), std::move(gid), std::move(msg)});
    };

    for (const auto& id : OpenRooms(doc)) {
        const auto room = doc.FindElement(id);
        push(AuditSeverity::Warning, "AUD-OPEN-ROOM", id, room->name + " no longer follows its walls, because they leave a gap.");
    }

    std::set<std::string> seenIds;
    for (const auto& el : doc.Elements()) {
        if (!seenIds.insert(el.globalId).second) {
            push(AuditSeverity::Error, "AUD-DUP-ID", el.globalId,
                 "Duplicate GlobalId detected: " + el.globalId);
        }
        if (el.levelGlobalId.empty() || !doc.FindLevel(el.levelGlobalId)) {
            push(AuditSeverity::Error, "AUD-MISSING-LVL", el.globalId,
                 NameOf(el) + " references missing level '" + el.levelGlobalId + "'.");
        }
        if (el.bounds.Volume() <= 0.0) {
            push(AuditSeverity::Error, "AUD-ZERO-VOL", el.globalId,
                 NameOf(el) + " has zero or negative bounding volume.");
        }
        if ((el.type == IfcElementType::Door || el.type == IfcElementType::Window) &&
            !el.hostGlobalId.empty()) {
            const auto host = doc.FindElement(el.hostGlobalId);
            if (!host || host->type != IfcElementType::Wall) {
                push(AuditSeverity::Error, "AUD-BAD-HOST", el.globalId,
                     NameOf(el) + " references invalid host wall '" + el.hostGlobalId + "'.");
            }
        }
        if (el.familyTypeId.empty() && NeedsType(el)) {
            push(AuditSeverity::Warning, "AUD-NO-TYPE", el.globalId,
                 NameOf(el) + " has no type.");
        } else if (!el.familyTypeId.empty() && !doc.FindFamilyType(el.familyTypeId)) {
            push(AuditSeverity::Warning, "AUD-UNKNOWN-TYPE", el.globalId,
                 NameOf(el) + " has the type '" + el.familyTypeId + "', which the building does not have.");
        }
    }

    const auto clashes = doc.DetectClashes(true, 0.0);
    for (const auto& c : clashes) {
        push(AuditSeverity::Warning, "AUD-CLASH", c.elementBGlobalId, c.id + ": " + c.description);
    }

    for (const auto& d : BimEngineeringTools::CheckDuctVelocities(doc)) {
        if (!d.velocityPass) {
            push(AuditSeverity::Info, "AUD-DUCT-VEL", d.globalId,
                 d.name + " exceeds recommended trunk duct velocity (1500 FPM).");
        }
    }

    Sort(report);
    return report;
}

std::string BimModelAudit::FormatReportText(const ModelAuditReport& report) {
    std::ostringstream out;
    out << "BIM Model Audit Report\n"
        << "  Elements: " << report.elementCount
        << " | Levels: " << report.levelCount
        << " | Types: " << report.familyTypeCount << "\n"
        << "  Errors: " << report.errorCount
        << " | Warnings: " << report.warningCount
        << " | Info: " << report.infoCount << "\n\n";
    if (report.issues.empty()) {
        out << "No issues found. Model is clean.\n";
    } else {
        for (const auto& i : report.issues) {
            out << "[" << SeverityLabel(i.severity) << "] "
                << i.code << " (" << i.elementGlobalId << "): "
                << i.message << "\n";
        }
    }
    return out.str();
}

} // namespace spark3d::bim
