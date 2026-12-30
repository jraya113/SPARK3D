#include "spark3d/bim/project_report.hpp"

#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/model_audit.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace spark3d::bim {

namespace {

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string EscapeHtml(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&':  out += "&amp;"; break;
        case '<':  out += "&lt;"; break;
        case '>':  out += "&gt;"; break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default:   out += c; break;
        }
    }
    return out;
}

} // namespace

ProjectSummary BimProjectReport::ComputeSummary(const IfcDocument& doc) {
    ProjectSummary s;
    s.levelCount = doc.Levels().size();
    s.familyTypeCount = doc.FamilyTypes().size();
    s.elementCount = doc.Elements().size();

    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Slab) {
            s.grossFloorAreaM2 += std::max(0.0, el.bounds.SizeX()) * std::max(0.0, el.bounds.SizeY());
        } else if (el.type == IfcElementType::Space) {
            if (auto it = el.properties.find("Occupancy"); it != el.properties.end()) {
                try { s.totalOccupants += std::stoi(it->second); } catch (...) {}
            }
        }
    }

    for (const auto& row : doc.BuildSchedule()) {
        s.totalVolumeM3 += row.totalVolumeM3;
        s.totalEstimatedCost += row.estimatedCost;
    }

    s.clashCount = doc.DetectClashes(true, 0.0).size();
    const auto audit = BimModelAudit::RunAudit(doc);
    s.auditErrorCount = audit.errorCount;
    s.auditWarningCount = audit.warningCount;
    return s;
}

std::vector<IfcElement> BimProjectReport::SearchElements(
    const IfcDocument& doc,
    std::string_view query) {
    const std::string q = ToLowerAscii(query);
    std::vector<IfcElement> out;
    for (const auto& el : doc.Elements()) {
        if (q.empty()) {
            out.push_back(el);
            continue;
        }
        const bool match =
            ToLowerAscii(el.globalId).find(q) != std::string::npos ||
            ToLowerAscii(el.name).find(q) != std::string::npos ||
            ToLowerAscii(el.materialName).find(q) != std::string::npos ||
            ToLowerAscii(ToIfcEntityName(el.type)).find(q) != std::string::npos ||
            ToLowerAscii(el.familyTypeId).find(q) != std::string::npos ||
            ToLowerAscii(ToPhaseLabel(el.phase)).find(q) != std::string::npos;
        if (match) {
            out.push_back(el);
        }
    }
    return out;
}

std::string BimProjectReport::GenerateHtmlReport(const IfcDocument& doc) {
    const auto sum = ComputeSummary(doc);
    const auto clashes = doc.DetectClashes(true, 0.0);
    const auto schedule = doc.BuildSchedule();
    const auto audit = BimModelAudit::RunAudit(doc);
    const auto env = BimEngineeringTools::ComputeEnvelopeMetrics(doc);
    const auto lat = BimEngineeringTools::CheckLateralBaseShear(doc);

    std::string embeddedPlan;
    if (!doc.Levels().empty()) {
        const auto plan = Drawing2DGenerator::GenerateFloorPlanSvg(doc, doc.Levels().front().globalId);
        if (plan.ok) embeddedPlan = plan.value;
    }

    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    out << "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"UTF-8\"/>\n"
        << "<title>" << EscapeHtml(doc.ProjectName()) << " — BIM Coordination Report</title>\n"
        << "<style>"
        << "body{font-family:Segoe UI,Arial,sans-serif;background:#f8fafc;color:#0f172a;margin:24px;line-height:1.45;}"
        << "h1{margin:0 0 6px;font-size:24px;}h2{margin:24px 0 8px;font-size:17px;border-bottom:2px solid #cbd5e1;padding-bottom:4px;}"
        << ".kpis{display:flex;flex-wrap:wrap;gap:12px;margin:16px 0;}"
        << ".card{background:#fff;border:1px solid #cbd5e1;border-radius:8px;padding:12px 16px;min-width:140px;}"
        << ".card .lbl{font-size:11px;text-transform:uppercase;color:#64748b;}"
        << ".card .val{font-size:20px;font-weight:700;margin-top:2px;}"
        << "table{border-collapse:collapse;width:100%;background:#fff;font-size:13px;}"
        << "th,td{border:1px solid #cbd5e1;padding:6px 8px;text-align:left;}"
        << "th{background:#0f172a;color:#fff;}"
        << ".plan{background:#fff;border:1px solid #cbd5e1;border-radius:8px;padding:8px;overflow:auto;max-width:100%;}"
        << ".warn{color:#b45309;font-weight:600;}.err{color:#b91c1c;font-weight:600;}"
        << "</style></head><body>\n";

    out << "<h1>" << EscapeHtml(doc.ProjectName()) << "</h1>\n"
        << "<div>SPARK3D-BIM Standalone Coordination &amp; Clash Report</div>\n";

    out << "<div class=\"kpis\">\n"
        << "<div class=\"card\"><div class=\"lbl\">Elements</div><div class=\"val\">" << sum.elementCount << "</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">Gross Floor Area</div><div class=\"val\">" << sum.grossFloorAreaM2 << " m&sup2;</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">Occupant Load</div><div class=\"val\">" << sum.totalOccupants << "</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">Est. Project Cost</div><div class=\"val\">$" << std::setprecision(0) << sum.totalEstimatedCost << "</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">Clashes</div><div class=\"val\">" << sum.clashCount << "</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">Audit Errors / Warn</div><div class=\"val\">"
        << sum.auditErrorCount << " / " << sum.auditWarningCount << "</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">ASHRAE 90.1 WWR</div><div class=\"val\">"
        << std::setprecision(1) << env.windowToWallRatioPct << "% (" << (env.ashraeWwrPass ? "PASS" : "FAIL") << ")</div></div>\n"
        << "<div class=\"card\"><div class=\"lbl\">Lateral Base Shear</div><div class=\"val\">"
        << std::setprecision(0) << lat.governingBaseShearKN << " kN (" << (lat.adequate ? "OK" : "CHECK") << ")</div></div>\n"
        << "</div>\n" << std::setprecision(2);

    if (!embeddedPlan.empty()) {
        out << "<h2>Level 1 Floor Plan</h2>\n<div class=\"plan\">\n" << embeddedPlan << "\n</div>\n";
    }

    out << "<h2>Clash Register (" << clashes.size() << ")</h2>\n";
    if (clashes.empty()) {
        out << "<p>No cross-discipline clashes detected.</p>\n";
    } else {
        out << "<table><tr><th>ID</th><th>Element A</th><th>Element B</th><th>Depth (m)</th><th>Description</th></tr>\n";
        for (const auto& c : clashes) {
            out << "<tr><td>" << EscapeHtml(c.id) << "</td><td>" << EscapeHtml(c.elementAGlobalId)
                << "</td><td>" << EscapeHtml(c.elementBGlobalId) << "</td><td>" << c.penetrationDepthMeters
                << "</td><td>" << EscapeHtml(c.description) << "</td></tr>\n";
        }
        out << "</table>\n";
    }

    out << "<h2>Quantity Take-Off &amp; Cost Schedule (" << schedule.size() << " rows)</h2>\n"
        << "<table><tr><th>Type</th><th>Level</th><th>Material</th><th>Count</th><th>Volume (m&sup3;)</th><th>Est. Cost ($)</th></tr>\n";
    for (const auto& r : schedule) {
        out << "<tr><td>" << EscapeHtml(ToIfcEntityName(r.type)) << "</td><td>" << EscapeHtml(r.levelName)
            << "</td><td>" << EscapeHtml(r.materialName) << "</td><td>" << r.count
            << "</td><td>" << r.totalVolumeM3 << "</td><td>$" << std::setprecision(0) << r.estimatedCost
            << std::setprecision(2) << "</td></tr>\n";
    }
    out << "</table>\n";

    out << "<h2>Model Audit Log (" << audit.issues.size() << " items)</h2>\n<ul>\n";
    for (const auto& i : audit.issues) {
        const char* cls = (i.severity == AuditSeverity::Error) ? "err" : (i.severity == AuditSeverity::Warning ? "warn" : "");
        out << "<li class=\"" << cls << "\">[" << BimModelAudit::SeverityLabel(i.severity) << "] "
            << EscapeHtml(i.code) << " — " << EscapeHtml(i.message) << "</li>\n";
    }
    out << "</ul>\n</body></html>\n";
    return out.str();
}

Result<bool> BimProjectReport::WriteHtmlFile(
    const std::string& htmlContent,
    const std::filesystem::path& outputPath) {
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open HTML output file: " + PathText(outputPath));
    }
    ofs << htmlContent;
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
