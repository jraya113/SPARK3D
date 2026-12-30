#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim/building_systems.hpp"
#include "spark3d/bim/code_compliance.hpp"

#include <fstream>
#include <iomanip>
#include <sstream>

namespace spark3d::bim {

namespace {

std::string EscapeXmlSheet(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&':  out += "&amp;"; break;
        case '<':  out += "&lt;"; break;
        case '>':  out += "&gt;"; break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:   out += c; break;
        }
    }
    return out;
}

std::string ExtractInnerSvg(const std::string& fullSvg) {
    const auto firstGt = fullSvg.find('>');
    if (firstGt == std::string::npos) return {};
    // Skip XML declaration if present
    auto svgStart = fullSvg.find("<svg");
    if (svgStart == std::string::npos) return {};
    auto svgBodyStart = fullSvg.find('>', svgStart);
    auto svgEnd = fullSvg.rfind("</svg>");
    if (svgBodyStart == std::string::npos || svgEnd == std::string::npos || svgEnd <= svgBodyStart) {
        return {};
    }
    return fullSvg.substr(svgBodyStart + 1, svgEnd - svgBodyStart - 1);
}

} // namespace

DrawingSheet SheetComposer::BuildDefaultA101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "A101";
    sheet.sheetTitle = "Architectural Plan, Section & Elevation";

    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({
        "Level 1 Floor Plan",
        SheetViewKind::FloorPlan,
        lvl1,
        'Y',
        6.0,
        ElevationDirection::South,
        "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "South Elevation",
        SheetViewKind::Elevation,
        lvl1,
        'Y',
        6.0,
        ElevationDirection::South,
        "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Building Section A-A (Y=6.0 m)",
        SheetViewKind::Section,
        lvl1,
        'Y',
        6.0,
        ElevationDirection::South,
        "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultS101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "S101";
    sheet.sheetTitle = "Structural Framing Plans & East Elevation";
    sheet.keynotes = {
        "S1: Cast-in-place concrete C30 footings",
        "S2: Wide-flange steel A992 framing",
        "S3: Verify bearing pressure >= 144 kPa",
    };

    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    const std::string lvl2 = doc.Levels().size() > 1 ? doc.Levels()[1].globalId : lvl1;
    sheet.viewports.push_back({
        "Level 1 Foundation / Framing Plan",
        SheetViewKind::FloorPlan,
        lvl1,
        'Y',
        6.0,
        ElevationDirection::East,
        "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Level 2 Framing Plan",
        SheetViewKind::FloorPlan,
        lvl2,
        'Y',
        6.0,
        ElevationDirection::East,
        "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "East Structural Elevation",
        SheetViewKind::Elevation,
        lvl1,
        'X',
        6.0,
        ElevationDirection::East,
        "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultM101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "M101";
    sheet.sheetTitle = "MEP Coordination & Clash Section";
    sheet.keynotes = {
        "M1: Galvanized steel trunk duct, max 1500 FPM",
        "M2: Maintain >= 80 mm clearance below beams",
        "M3: Coordinate riser chases w/ structure",
    };

    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({
        "Level 1 Mechanical / Clash Plan",
        SheetViewKind::FloorPlan,
        lvl1,
        'Y',
        6.0,
        ElevationDirection::North,
        "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "North Elevation",
        SheetViewKind::Elevation,
        lvl1,
        'Y',
        6.0,
        ElevationDirection::North,
        "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Clash Coordination Section (X=4.0 m)",
        SheetViewKind::Section,
        lvl1,
        'X',
        4.0,
        ElevationDirection::North,
        "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultA201Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "A201";
    sheet.sheetTitle = "Exterior Elevations (N/S/E/W)";
    sheet.keynotes = {
        "A1: Double-glazed aluminum curtain wall",
        "A2: CMU / insulated exterior wall assembly",
        "A3: Verify finish floor datums on site",
    };
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({"South Elevation", SheetViewKind::Elevation, lvl1, 'Y', 6.0, ElevationDirection::South, "Not to scale", 36.0, 36.0, 620.0, 480.0});
    sheet.viewports.push_back({"North Elevation", SheetViewKind::Elevation, lvl1, 'Y', 6.0, ElevationDirection::North, "Not to scale", 676.0, 36.0, 620.0, 480.0});
    sheet.viewports.push_back({"East Elevation",  SheetViewKind::Elevation, lvl1, 'X', 6.0, ElevationDirection::East,  "Not to scale", 36.0, 560.0, 620.0, 480.0});
    sheet.viewports.push_back({"West Elevation",  SheetViewKind::Elevation, lvl1, 'X', 6.0, ElevationDirection::West,  "Not to scale", 676.0, 560.0, 620.0, 480.0});
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultA301Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "A301";
    sheet.sheetTitle = "Reflected Ceiling Plan & Wall Section Details";
    sheet.keynotes = {
        "D1: 600x1200 mm ACT grid @ 2.7m AFF",
        "D2: 2x4 LED troffers w/ 0-10V dimming",
        "D3: Continuous slab-edge insulation",
        "D4: Roof membrane parapet flashing",
    };
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({
        "Level 1 Reflected Ceiling Plan (RCP)",
        SheetViewKind::ReflectedCeilingPlan,
        lvl1, 'Y', 6.0, ElevationDirection::South, "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Wall Section Detail — West Facade",
        SheetViewKind::Section,
        lvl1, 'X', 1.0, ElevationDirection::West, "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Transverse Structural / Enclosure Section",
        SheetViewKind::Section,
        lvl1, 'Y', 6.0, ElevationDirection::South, "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultS201Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "S201";
    sheet.sheetTitle = "Foundation Plan & Bearing Schedule";
    sheet.keynotes = {
        "F1: Pad footing min 3000 PSF soil bearing",
        "F2: Verify rebar cover >= 75 mm earth side",
        "F3: Frost depth per local code",
    };
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({"Foundation / Column Grid Plan", SheetViewKind::FloorPlan, lvl1, 'Y', 6.0, ElevationDirection::South, "Not to scale", 36.0, 36.0, 1260.0, 480.0});
    sheet.viewports.push_back({"Foundation Section A-A", SheetViewKind::Section, lvl1, 'Y', 6.0, ElevationDirection::South, "Not to scale", 36.0, 560.0, 1260.0, 480.0});
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultE101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "E101";
    sheet.sheetTitle = "Lighting & Power Plan";
    sheet.keynotes = {
        "E1: 2x4 LED troffer, 277V/0-10V dimming",
        "E2: Emergency egress fixture on battery",
        "E3: Provide duplex outlet @ 3.6m OC",
    };
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    const std::string lvl2 = doc.Levels().size() > 1 ? doc.Levels()[1].globalId : lvl1;
    sheet.viewports.push_back({"Level 1 Lighting / RCP", SheetViewKind::ReflectedCeilingPlan, lvl1, 'Y', 6.0, ElevationDirection::South, "Not to scale", 36.0, 36.0, 620.0, 960.0});
    sheet.viewports.push_back({"Level 2 Lighting / RCP", SheetViewKind::ReflectedCeilingPlan, lvl2, 'Y', 6.0, ElevationDirection::South, "Not to scale", 676.0, 36.0, 620.0, 960.0});
    return sheet;
}

Result<std::string> SheetComposer::ComposeSheetSvg(
    const IfcDocument& doc,
    const DrawingSheet& sheet) {
    if (sheet.viewports.empty()) {
        return Result<std::string>::Failure("Cannot compose sheet with zero viewports.");
    }

    const int W = sheet.sheetWidthPx;
    const int H = sheet.sheetHeightPx;
    const int tbWidth = 260;
    const int tbX = W - tbWidth - 18;

    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << W
        << "\" height=\"" << H << "\" viewBox=\"0 0 " << W << " " << H << "\">\n";
    out << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n";
    // Outer sheet border
    out << "<rect x=\"14\" y=\"14\" width=\"" << (W - 28) << "\" height=\"" << (H - 28)
        << "\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"2.5\"/>\n";

    // Render embedded viewports using nested <svg> elements
    int vpIdx = 1;
    for (const auto& vp : sheet.viewports) {
        Drawing2DOptions opt;
        opt.canvasWidthPx = 1200;
        opt.canvasHeightPx = 900;
        opt.marginPx = 70.0;
        opt.showHeader = false;
        opt.showTitleBlock = false;
        opt.showOuterBorder = false;

        Result<std::string> viewSvg;
        switch (vp.kind) {
        case SheetViewKind::FloorPlan:
            viewSvg = Drawing2DGenerator::GenerateFloorPlanSvg(doc, vp.levelGlobalId, opt);
            break;
        case SheetViewKind::Section:
            viewSvg = Drawing2DGenerator::GenerateSectionSvg(doc, vp.cutAxis, vp.cutPositionMeters, opt);
            break;
        case SheetViewKind::Elevation:
            viewSvg = Drawing2DGenerator::GenerateElevationSvg(doc, vp.elevationDir, opt);
            break;
        case SheetViewKind::ReflectedCeilingPlan:
            viewSvg = Drawing2DGenerator::GenerateRcpSvg(doc, vp.levelGlobalId, opt);
            break;
        }
        if (!viewSvg.ok) {
            return Result<std::string>::Failure("Viewport '" + vp.viewTitle + "' failed: " + viewSvg.error);
        }

        // Viewport frame (use <g transform=...> for universal SVG Tiny / QtSvg compatibility)
        const double innerW = vp.width - 12.0;
        const double innerH = vp.height - 42.0;
        const double s = std::min(innerW / opt.canvasWidthPx, innerH / opt.canvasHeightPx);
        const double tx = vp.x + (vp.width - opt.canvasWidthPx * s) * 0.5;
        const double ty = vp.y + 4.0 + (innerH - opt.canvasHeightPx * s) * 0.5;
        out << "<rect x=\"" << vp.x << "\" y=\"" << vp.y
            << "\" width=\"" << vp.width << "\" height=\"" << vp.height
            << "\" fill=\"#ffffff\" stroke=\"#cbd5e1\" stroke-width=\"1\"/>\n";
        out << "<g transform=\"translate(" << tx << "," << ty << ") scale(" << std::setprecision(4) << s << std::setprecision(1) << ")\">\n";
        out << ExtractInnerSvg(viewSvg.value);
        out << "</g>\n";

        // Revit-style circular viewport callout bubble
        const double cy = vp.y + vp.height - 16.0;
        out << "<circle cx=\"" << (vp.x + 22.0) << "\" cy=\"" << cy
            << "\" r=\"13\" fill=\"#0f172a\"/>\n";
        out << "<text x=\"" << (vp.x + 22.0) << "\" y=\"" << (cy + 4.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"12\" font-weight=\"bold\" fill=\"#ffffff\">"
            << vpIdx++ << "</text>\n";
        out << "<text x=\"" << (vp.x + 44.0) << "\" y=\"" << (cy - 1.0)
            << "\" font-family=\"sans-serif\" font-size=\"12\" font-weight=\"bold\" fill=\"#0f172a\">"
            << EscapeXmlSheet(vp.viewTitle) << "</text>\n";
        out << "<text x=\"" << (vp.x + 44.0) << "\" y=\"" << (cy + 12.0)
            << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#475569\">"
            << EscapeXmlSheet(vp.scaleLabel) << "</text>\n";
        out << "<line x1=\"" << (vp.x + 36.0) << "\" y1=\"" << (cy + 2.0)
            << "\" x2=\"" << (vp.x + std::min(vp.width - 16.0, 280.0)) << "\" y2=\"" << (cy + 2.0)
            << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
    }

    // Right-hand Revit-style vertical title block strip
    out << "<rect x=\"" << tbX << "\" y=\"18\" width=\"" << tbWidth << "\" height=\"" << (H - 36)
        << "\" fill=\"#f8fafc\" stroke=\"#0f172a\" stroke-width=\"2\"/>\n";

    // Project / Branding header
    out << "<rect x=\"" << tbX << "\" y=\"18\" width=\"" << tbWidth << "\" height=\"76\" fill=\"#0f172a\"/>\n";
    out << "<text x=\"" << (tbX + 16) << "\" y=\"50\" font-family=\"sans-serif\" font-size=\"20\" font-weight=\"bold\" fill=\"#ffffff\">SPARK3D-BIM</text>\n";
    out << "<text x=\"" << (tbX + 16) << "\" y=\"74\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#cbd5e1\">"
        << EscapeXmlSheet(doc.ProjectName()) << "</text>\n";

    // North Arrow
    const int naX = tbX + tbWidth / 2;
    const int naY = 148;
    out << "<circle cx=\"" << naX << "\" cy=\"" << naY << "\" r=\"26\" fill=\"none\" stroke=\"#0f172a\" stroke-width=\"1.5\"/>\n";
    out << "<polygon points=\"" << naX << "," << (naY - 22) << " " << (naX - 9) << "," << (naY + 12)
        << " " << naX << "," << (naY + 4) << " " << (naX + 9) << "," << (naY + 12)
        << "\" fill=\"#0f172a\"/>\n";
    out << "<text x=\"" << naX << "\" y=\"" << (naY + 40)
        << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">NORTH</text>\n";

    // Revision Schedule Table
    int revY = 230;
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << revY
        << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">REVISIONS</text>\n";
    revY += 8;
    out << "<line x1=\"" << tbX << "\" y1=\"" << revY << "\" x2=\"" << (tbX + tbWidth) << "\" y2=\"" << revY
        << "\" stroke=\"#0f172a\" stroke-width=\"1\"/>\n";
    for (const auto& rev : sheet.revisions) {
        revY += 20;
        out << "<text x=\"" << (tbX + 12) << "\" y=\"" << revY
            << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#1e293b\">"
            << EscapeXmlSheet(rev.revisionId) << " | " << EscapeXmlSheet(rev.date)
            << " | " << EscapeXmlSheet(rev.description) << "</text>\n";
    }

    // Bottom Sheet Metadata & Giant Sheet Number
    const int metaY = H - 210;
    // Compact Keynote / Symbol Legend in Title Block
    int legY = 320;
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << legY << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">SYMBOL LEGEND</text>\n";
    legY += 8;
    out << "<line x1=\"" << tbX << "\" y1=\"" << legY << "\" x2=\"" << (tbX + tbWidth) << "\" y2=\"" << legY << "\" stroke=\"#0f172a\" stroke-width=\"1\"/>\n";
    legY += 20;
    out << "<circle cx=\"" << (tbX + 24) << "\" cy=\"" << (legY - 3) << "\" r=\"8\" fill=\"#fef3c7\" stroke=\"#b45309\" stroke-width=\"1.2\"/>\n";
    out << "<text x=\"" << (tbX + 24) << "\" y=\"" << legY << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"7\" font-weight=\"bold\" fill=\"#78350f\">D1</text>\n";
    out << "<text x=\"" << (tbX + 42) << "\" y=\"" << legY << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#334155\">Door Tag</text>\n";
    legY += 24;
    out << "<polygon points=\"" << (tbX + 24) << "," << (legY - 11) << " " << (tbX + 32) << "," << (legY - 3) << " "
        << (tbX + 24) << "," << (legY + 5) << " " << (tbX + 16) << "," << (legY - 3) << "\" fill=\"#e0f2fe\" stroke=\"#0369a1\" stroke-width=\"1.2\"/>\n";
    out << "<text x=\"" << (tbX + 24) << "\" y=\"" << (legY - 0.5) << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"6.5\" font-weight=\"bold\" fill=\"#0c4a6e\">W1</text>\n";
    out << "<text x=\"" << (tbX + 42) << "\" y=\"" << legY << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#334155\">Window Tag</text>\n";
    legY += 24;
    out << "<rect x=\"" << (tbX + 16) << "\" y=\"" << (legY - 10) << "\" width=\"16\" height=\"12\" fill=\"#fca5a5\" stroke=\"#b91c1c\" stroke-width=\"1.2\"/>\n";
    out << "<text x=\"" << (tbX + 42) << "\" y=\"" << legY << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#334155\">Active Clash</text>\n";
    legY += 24;
    out << "<line x1=\"" << (tbX + 14) << "\" y1=\"" << (legY - 4) << "\" x2=\"" << (tbX + 34) << "\" y2=\"" << (legY - 4) << "\" stroke=\"#0f172a\" stroke-width=\"1.5\" stroke-dasharray=\"6,2,2,2\"/>\n";
    out << "<text x=\"" << (tbX + 42) << "\" y=\"" << legY << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#334155\">Section Cut Line</text>\n";
    if (!sheet.keynotes.empty()) {
        int knY = legY + 34;
        out << "<text x=\"" << (tbX + 12) << "\" y=\"" << knY << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">KEYNOTES</text>\n";
        knY += 8;
        out << "<line x1=\"" << tbX << "\" y1=\"" << knY << "\" x2=\"" << (tbX + tbWidth) << "\" y2=\"" << knY << "\" stroke=\"#0f172a\" stroke-width=\"1\"/>\n";
        for (const auto& kn : sheet.keynotes) {
            knY += 18;
            if (knY > metaY - 12) break;
            out << "<text x=\"" << (tbX + 12) << "\" y=\"" << knY << "\" font-family=\"sans-serif\" font-size=\"9\" fill=\"#334155\">"
                << EscapeXmlSheet(kn) << "</text>\n";
        }
    }
    out << "<line x1=\"" << tbX << "\" y1=\"" << metaY << "\" x2=\"" << (tbX + tbWidth) << "\" y2=\"" << metaY
        << "\" stroke=\"#0f172a\" stroke-width=\"1.5\"/>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 22)
        << "\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#64748b\">CLIENT: "
        << EscapeXmlSheet(sheet.clientName) << "</text>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 37)
        << "\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#64748b\">"
        << EscapeXmlSheet(sheet.projectAddress) << "</text>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 56)
        << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#64748b\">SHEET TITLE</text>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 74)
        << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(sheet.sheetTitle) << "</text>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 94)
        << "\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#475569\">Drawn: "
        << EscapeXmlSheet(sheet.drawnBy) << "</text>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 109)
        << "\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#475569\">Checked: "
        << EscapeXmlSheet(sheet.checkedBy) << "</text>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (metaY + 122)
        << "\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#475569\">Date: "
        << EscapeXmlSheet(sheet.issueDate) << "</text>\n";

    out << "<rect x=\"" << tbX << "\" y=\"" << (H - 86) << "\" width=\"" << tbWidth << "\" height=\"68\" fill=\"#e2e8f0\" stroke=\"#0f172a\" stroke-width=\"1.5\"/>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (H - 66)
        << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#475569\">SHEET NO.</text>\n";
    out << "<text x=\"" << (tbX + tbWidth / 2) << "\" y=\"" << (H - 30)
        << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"32\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(sheet.sheetNumber) << "</text>\n";

    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<bool> SheetComposer::WriteSheetSvg(
    const std::string& svgContent,
    const std::filesystem::path& outputPath) {
    return Drawing2DGenerator::WriteSvgFile(svgContent, outputPath);
}

Result<std::string> SheetComposer::ComposeCoverSheetSvg(const IfcDocument& doc) {
    const int W = 1600;
    const int H = 1100;
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << W << "\" height=\"" << H
        << "\" viewBox=\"0 0 " << W << " " << H << "\">\n";
    out << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n";
    out << "<rect x=\"18\" y=\"18\" width=\"" << (W - 36) << "\" height=\"" << (H - 36)
        << "\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n";
    out << "<rect x=\"18\" y=\"18\" width=\"" << (W - 36) << "\" height=\"190\" fill=\"#0f172a\"/>\n";
    out << "<text x=\"72\" y=\"98\" font-family=\"sans-serif\" font-size=\"44\" font-weight=\"bold\" fill=\"#ffffff\">"
        << EscapeXmlSheet(doc.ProjectName()) << "</text>\n";
    out << "<text x=\"72\" y=\"146\" font-family=\"sans-serif\" font-size=\"20\" fill=\"#94a3b8\">"
        << "CONSTRUCTION DOCUMENT SET — SHEET G001 (COVER &amp; SHEET INDEX)</text>\n";

    // Sheet Index Table
    int y = 290;
    out << "<text x=\"72\" y=\"" << y << "\" font-family=\"sans-serif\" font-size=\"20\" font-weight=\"bold\" fill=\"#0f172a\">SHEET INDEX</text>\n";
    y += 16;
    out << "<rect x=\"72\" y=\"" << y << "\" width=\"920\" height=\"32\" fill=\"#0696d7\"/>\n";
    out << "<text x=\"90\" y=\"" << (y + 22) << "\" font-family=\"sans-serif\" font-size=\"13\" font-weight=\"bold\" fill=\"#ffffff\">SHEET NO.</text>\n";
    out << "<text x=\"260\" y=\"" << (y + 22) << "\" font-family=\"sans-serif\" font-size=\"13\" font-weight=\"bold\" fill=\"#ffffff\">SHEET TITLE</text>\n";
    out << "<text x=\"780\" y=\"" << (y + 22) << "\" font-family=\"sans-serif\" font-size=\"13\" font-weight=\"bold\" fill=\"#ffffff\">DISCIPLINE</text>\n";
    y += 32;
    const auto disciplineOf = [](char letter) {
        switch (letter) {
        case 'A': return "Architecture";
        case 'S': return "Structure";
        case 'M': return "Mechanical and plumbing";
        case 'E': return "Electrical";
        case 'C': return "Site";
        default: return "General";
        }
    };
    for (const auto& [no, title] : AllSheets()) {
        const char* disc = disciplineOf(no.front());
        out << "<rect x=\"72\" y=\"" << y << "\" width=\"920\" height=\"34\" fill=\"#ffffff\" stroke=\"#cbd5e1\" stroke-width=\"1\"/>\n";
        out << "<text x=\"90\" y=\"" << (y + 22) << "\" font-family=\"sans-serif\" font-size=\"13\" font-weight=\"bold\" fill=\"#0f172a\">" << no << "</text>\n";
        out << "<text x=\"260\" y=\"" << (y + 22) << "\" font-family=\"sans-serif\" font-size=\"13\" fill=\"#334155\">" << EscapeXmlSheet(title) << "</text>\n";
        out << "<text x=\"780\" y=\"" << (y + 22) << "\" font-family=\"sans-serif\" font-size=\"13\" fill=\"#475569\">" << disc << "</text>\n";
        y += 34;
    }

    // Project KPI Card on Right
    out << "<rect x=\"1060\" y=\"290\" width=\"460\" height=\"310\" fill=\"#f1f5f9\" stroke=\"#cbd5e1\" stroke-width=\"1.5\"/>\n";
    out << "<text x=\"1090\" y=\"334\" font-family=\"sans-serif\" font-size=\"18\" font-weight=\"bold\" fill=\"#0f172a\">MODEL SUMMARY</text>\n";
    out << "<text x=\"1090\" y=\"376\" font-family=\"sans-serif\" font-size=\"14\" fill=\"#334155\">Levels: " << doc.Levels().size() << "</text>\n";
    out << "<text x=\"1090\" y=\"408\" font-family=\"sans-serif\" font-size=\"14\" fill=\"#334155\">Family Types: " << doc.FamilyTypes().size() << "</text>\n";
    out << "<text x=\"1090\" y=\"440\" font-family=\"sans-serif\" font-size=\"14\" fill=\"#334155\">Elements: " << doc.Elements().size() << "</text>\n";
    out << "<text x=\"1090\" y=\"472\" font-family=\"sans-serif\" font-size=\"14\" fill=\"#334155\">Active Clashes: " << doc.DetectClashes(true, 0.0).size() << "</text>\n";
    out << "<text x=\"1090\" y=\"520\" font-family=\"sans-serif\" font-size=\"13\" fill=\"#64748b\">Issued by SPARK3D-BIM</text>\n";
    out << "<text x=\"1090\" y=\"544\" font-family=\"sans-serif\" font-size=\"13\" fill=\"#64748b\">ISO-10303-21 IFC4 Native Model</text>\n";

    out << "<text x=\"1480\" y=\"1035\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"48\" font-weight=\"bold\" fill=\"#0f172a\">G001</text>\n";
    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> SheetComposer::ComposeComplianceSheetSvg(const IfcDocument& doc) {
    const auto ada = BimCodeCompliance::CheckAdaCompliance(doc);
    const auto st = BimCodeCompliance::CheckStairCodeIbc(doc);
    const auto spr = BimBuildingSystems::EstimateSprinklersNfpa13(doc);
    const auto elec = BimBuildingSystems::EstimateElectricalAndLpd(doc);
    const auto th = BimBuildingSystems::EstimateThermalPvAndLcc(doc);
    const auto storm = BimCodeCompliance::EstimateRoofStormwaterRunoff(doc);
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1600\" height=\"1100\" viewBox=\"0 0 1600 1100\">\n"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n"
        << "<rect x=\"18\" y=\"18\" width=\"1564\" height=\"1064\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n"
        << "<text x=\"60\" y=\"84\" font-family=\"sans-serif\" font-size=\"28\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(doc.ProjectName()) << " — CODE COMPLIANCE &amp; ENERGY (P201)</text>\n"
        << "<text x=\"60\" y=\"160\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">ADA Checks Run: " << ada.size() << " | Stair IBC Checks: " << st.size() << "</text>\n"
        << "<text x=\"60\" y=\"210\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">NFPA 13 Sprinklers: " << spr.headCount << " heads (" << spr.totalFloorAreaM2 << " m2)</text>\n"
        << "<text x=\"60\" y=\"260\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">Electrical Service: " << elec.totalKva << " kVA | LPD: " << elec.lpdWPerM2 << " W/m2 | Circuits: " << elec.recommendedPanelCircuits << "</text>\n"
        << "<text x=\"60\" y=\"310\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">Thermal UA: " << th.totalUaWPerK << " W/K | Est. EUI: " << th.estimatedEuiKwhPerM2Yr << " kWh/m2/yr</text>\n"
        << "<text x=\"60\" y=\"360\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">Rooftop Solar PV: " << th.rooftopPvKwp << " kWp (" << th.rooftopPvAnnualMwh << " MWh/yr)</text>\n"
        << "<text x=\"60\" y=\"410\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">30-Yr Lifecycle NPV: $" << std::setprecision(0) << th.lifecycle30YrNpvUsd << "</text>\n"
        << "<text x=\"60\" y=\"460\" font-family=\"sans-serif\" font-size=\"18\" fill=\"#334155\">Stormwater Peak Runoff: " << std::setprecision(2) << storm.peakFlowLps << " L/s (" << storm.peakFlowGpm << " GPM)</text>\n"
        << "<text x=\"1520\" y=\"1035\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"48\" font-weight=\"bold\" fill=\"#0f172a\">P201</text>\n"
        << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> SheetComposer::ComposeSiteSheetSvg(const IfcDocument& doc) {
    const auto storm = BimCodeCompliance::EstimateRoofStormwaterRunoff(doc);
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1600\" height=\"1100\" viewBox=\"0 0 1600 1100\">\n"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#f0fdf4\"/>\n"
        << "<rect x=\"18\" y=\"18\" width=\"1564\" height=\"1064\" fill=\"#f8fafc\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n"
        << "<rect x=\"240\" y=\"200\" width=\"820\" height=\"640\" fill=\"#dcfce7\" stroke=\"#15803d\" stroke-width=\"2\" stroke-dasharray=\"10,6\"/>\n"
        << "<rect x=\"420\" y=\"340\" width=\"460\" height=\"360\" fill=\"#cbd5e1\" stroke=\"#0f172a\" stroke-width=\"2.5\"/>\n"
        << "<text x=\"650\" y=\"525\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"20\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(doc.ProjectName()) << "</text>\n"
        << "<text x=\"60\" y=\"80\" font-family=\"sans-serif\" font-size=\"26\" font-weight=\"bold\" fill=\"#0f172a\">SITE &amp; STORMWATER PLAN — C101</text>\n"
        << "<text x=\"1120\" y=\"320\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">Roof Area: " << storm.roofAreaM2 << " m2</text>\n"
        << "<text x=\"1120\" y=\"356\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">Runoff Coeff C: " << storm.runoffCoeffC << "</text>\n"
        << "<text x=\"1120\" y=\"392\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">Peak Flow: " << storm.peakFlowLps << " L/s</text>\n"
        << "<text x=\"1520\" y=\"1035\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"48\" font-weight=\"bold\" fill=\"#0f172a\">C101</text>\n"
        << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> SheetComposer::ComposeStairDetailSheetSvg(const IfcDocument& doc) {
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1600\" height=\"1100\" viewBox=\"0 0 1600 1100\">\n"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n"
        << "<rect x=\"18\" y=\"18\" width=\"1564\" height=\"1064\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n"
        << "<text x=\"60\" y=\"84\" font-family=\"sans-serif\" font-size=\"26\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(doc.ProjectName()) << " — ENLARGED STAIR &amp; CORE DETAILS (A401)</text>\n";
    for (int i = 0; i < 12; ++i) {
        const int x = 140 + i * 72;
        const int y = 860 - i * 48;
        out << "<polyline points=\"" << x << "," << y << " " << x << "," << (y - 48) << " " << (x + 72) << "," << (y - 48)
            << "\" fill=\"none\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n";
    }
    out << "<line x1=\"140\" y1=\"860\" x2=\"1004\" y2=\"284\" stroke=\"#0696d7\" stroke-width=\"3\" stroke-dasharray=\"10,4\"/>\n"
        << "<text x=\"1080\" y=\"340\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">IBC 7-11 Max Riser: 178 mm</text>\n"
        << "<text x=\"1080\" y=\"380\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">Min Tread Depth: 279 mm</text>\n"
        << "<text x=\"1080\" y=\"420\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">Guardrail Height: 1067 mm</text>\n"
        << "<text x=\"1520\" y=\"1035\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"48\" font-weight=\"bold\" fill=\"#0f172a\">A401</text>\n"
        << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> SheetComposer::ComposePlumbingRiserSheetSvg(const IfcDocument& doc) {
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1600\" height=\"1100\" viewBox=\"0 0 1600 1100\">\n"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n"
        << "<rect x=\"18\" y=\"18\" width=\"1564\" height=\"1064\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n"
        << "<text x=\"60\" y=\"84\" font-family=\"sans-serif\" font-size=\"26\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(doc.ProjectName()) << " — PLUMBING RISER SCHEMATIC (M201)</text>\n"
        << "<line x1=\"420\" y1=\"220\" x2=\"420\" y2=\"860\" stroke=\"#0284c7\" stroke-width=\"6\"/>\n"
        << "<line x1=\"780\" y1=\"220\" x2=\"780\" y2=\"860\" stroke=\"#dc2626\" stroke-width=\"5\"/>\n"
        << "<line x1=\"1140\" y1=\"220\" x2=\"1140\" y2=\"860\" stroke=\"#475569\" stroke-width=\"7\"/>\n"
        << "<text x=\"420\" y=\"900\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"15\" font-weight=\"bold\" fill=\"#0284c7\">COLD WATER (CW)</text>\n"
        << "<text x=\"780\" y=\"900\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"15\" font-weight=\"bold\" fill=\"#dc2626\">HOT WATER (HW)</text>\n"
        << "<text x=\"1140\" y=\"900\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"15\" font-weight=\"bold\" fill=\"#334155\">SANITARY (SAN)</text>\n";
    for (std::size_t i = 0; i < doc.Levels().size(); ++i) {
        const int y = 800 - static_cast<int>(i) * 180;
        out << "<line x1=\"220\" y1=\"" << y << "\" x2=\"1340\" y2=\"" << y << "\" stroke=\"#cbd5e1\" stroke-width=\"1.5\" stroke-dasharray=\"8,6\"/>\n"
            << "<text x=\"230\" y=\"" << (y - 8) << "\" font-family=\"sans-serif\" font-size=\"13\" fill=\"#334155\">"
            << EscapeXmlSheet(doc.Levels()[i].name) << "</text>\n";
    }
    out << "<text x=\"1520\" y=\"1035\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"48\" font-weight=\"bold\" fill=\"#0f172a\">M201</text>\n"
        << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> SheetComposer::ComposeDoorWindowLegendSheetSvg(const IfcDocument& doc) {
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1600\" height=\"1100\" viewBox=\"0 0 1600 1100\">\n"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n"
        << "<rect x=\"18\" y=\"18\" width=\"1564\" height=\"1064\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"3\"/>\n"
        << "<text x=\"60\" y=\"84\" font-family=\"sans-serif\" font-size=\"26\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(doc.ProjectName()) << " — DOOR &amp; WINDOW TYPES LEGEND (A501)</text>\n";
    // Each one fills its place without changing its proportions, 6 in a row
    constexpr std::size_t kPlaces = 12;
    std::size_t count = 0;
    out << std::fixed << std::setprecision(2);
    for (const auto& el : doc.Elements()) {
        if ((el.type != IfcElementType::Door && el.type != IfcElementType::Window) || ++count > kPlaces) {
            continue;
        }
        const double width = std::max(el.bounds.SizeX(), el.bounds.SizeY());
        const double height = el.bounds.SizeZ();
        const double scale = std::min(200.0 / std::max(width, 0.01), 280.0 / std::max(height, 0.01));
        const double middle = 180.0 + static_cast<double>((count - 1) % 6) * 245.0;
        const double floor = count > 6 ? 900.0 : 460.0;
        out << "<rect x=\"" << (middle - width * scale / 2.0) << "\" y=\"" << (floor - height * scale) << "\" width=\"" << (width * scale)
            << "\" height=\"" << (height * scale) << "\" fill=\"" << (el.type == IfcElementType::Door ? "#fef3c7" : "#bae6fd")
            << "\" stroke=\"#0f172a\" stroke-width=\"2.5\"/>\n"
            << "<text x=\"" << middle << "\" y=\"" << (floor + 28.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"13\" font-weight=\"bold\" fill=\"#0f172a\">"
            << EscapeXmlSheet(el.name) << "</text>\n"
            << "<text x=\"" << middle << "\" y=\"" << (floor + 48.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"13\" fill=\"#334155\">" << width << " x " << height << " m</text>\n";
    }
    if (count > kPlaces) {
        out << "<text x=\"60\" y=\"1035\" font-family=\"sans-serif\" font-size=\"16\" fill=\"#334155\">And " << (count - kPlaces)
            << " more, see the schedules</text>\n";
    }
    out << "<text x=\"1520\" y=\"1035\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"48\" font-weight=\"bold\" fill=\"#0f172a\">A501</text>\n"
        << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> SheetComposer::ComposeScheduleSheetSvg(const IfcDocument& doc) {
    const int W = 1600;
    const int H = 1100;
    const int tbW = 260;
    const int tbX = W - tbW - 18;
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << W << "\" height=\"" << H
        << "\" viewBox=\"0 0 " << W << " " << H << "\">\n";
    out << "<rect width=\"100%\" height=\"100%\" fill=\"#f8fafc\"/>\n";
    out << "<rect x=\"14\" y=\"14\" width=\"" << (W - 28) << "\" height=\"" << (H - 28)
        << "\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"2.5\"/>\n";

    // Header
    out << "<text x=\"40\" y=\"58\" font-family=\"sans-serif\" font-size=\"22\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXmlSheet(doc.ProjectName()) << " — Project Schedules</text>\n";

    // QTO & Cost Schedule Table
    int y = 96;
    out << "<text x=\"40\" y=\"" << y << "\" font-family=\"sans-serif\" font-size=\"14\" font-weight=\"bold\" fill=\"#0f172a\">QUANTITY TAKE-OFF &amp; COST SCHEDULE</text>\n";
    y += 12;
    out << "<rect x=\"40\" y=\"" << y << "\" width=\"1240\" height=\"26\" fill=\"#0f172a\"/>\n";
    out << "<text x=\"50\" y=\"" << (y + 18) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">ENTITY</text>\n";
    out << "<text x=\"240\" y=\"" << (y + 18) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">LEVEL</text>\n";
    out << "<text x=\"470\" y=\"" << (y + 18) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">MATERIAL</text>\n";
    out << "<text x=\"780\" y=\"" << (y + 18) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">COUNT</text>\n";
    out << "<text x=\"880\" y=\"" << (y + 18) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">VOLUME (m3)</text>\n";
    out << "<text x=\"1060\" y=\"" << (y + 18) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">EST. COST ($)</text>\n";
    y += 26;

    double totalCost = 0.0;
    int rowIdx = 0;
    for (const auto& r : doc.BuildSchedule()) {
        if (y > 680) break;
        const char* bg = (rowIdx++ % 2 == 0) ? "#f8fafc" : "#ffffff";
        out << "<rect x=\"40\" y=\"" << y << "\" width=\"1240\" height=\"22\" fill=\"" << bg << "\" stroke=\"#cbd5e1\" stroke-width=\"0.7\"/>\n";
        out << "<text x=\"50\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(ToIfcEntityName(r.type)) << "</text>\n";
        out << "<text x=\"240\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(r.levelName) << "</text>\n";
        out << "<text x=\"470\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(r.materialName) << "</text>\n";
        out << "<text x=\"780\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << r.count << "</text>\n";
        out << "<text x=\"880\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << std::setprecision(2) << r.totalVolumeM3 << "</text>\n";
        out << "<text x=\"1060\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">$" << std::setprecision(0) << r.estimatedCost << "</text>\n";
        totalCost += r.estimatedCost;
        y += 22;
    }
    out << "<text x=\"880\" y=\"" << (y + 20) << "\" font-family=\"sans-serif\" font-size=\"12\" font-weight=\"bold\" fill=\"#0f172a\">TOTAL EST. COST: $" << std::setprecision(0) << totalCost << "</text>\n";

    // Door & Window Schedule
    y += 52;
    out << "<text x=\"40\" y=\"" << y << "\" font-family=\"sans-serif\" font-size=\"14\" font-weight=\"bold\" fill=\"#0f172a\">DOOR &amp; WINDOW SCHEDULE</text>\n";
    y += 12;
    out << "<rect x=\"40\" y=\"" << y << "\" width=\"1240\" height=\"24\" fill=\"#334155\"/>\n";
    out << "<text x=\"50\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">ID</text>\n";
    out << "<text x=\"180\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">TYPE</text>\n";
    out << "<text x=\"330\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">NAME</text>\n";
    out << "<text x=\"600\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">W x H (m)</text>\n";
    out << "<text x=\"730\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">AREA (m2)</text>\n";
    out << "<text x=\"860\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">FIRE</text>\n";
    out << "<text x=\"960\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">MATERIAL</text>\n";
    y += 24;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Door && el.type != IfcElementType::Window) continue;
        if (y > 1030) break;
        const double widthM = std::max(el.bounds.SizeX(), el.bounds.SizeY());
        const double heightM = el.bounds.SizeZ();
        const double areaM2 = widthM * heightM;
        const auto fireIt = el.properties.find("FireRating");
        const std::string fire = (fireIt != el.properties.end()) ? fireIt->second : "—";
        out << "<rect x=\"40\" y=\"" << y << "\" width=\"1240\" height=\"22\" fill=\"#ffffff\" stroke=\"#cbd5e1\" stroke-width=\"0.7\"/>\n";
        out << "<text x=\"50\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(el.globalId) << "</text>\n";
        out << "<text x=\"180\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(ToIfcEntityName(el.type)) << "</text>\n";
        out << "<text x=\"330\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(el.name) << "</text>\n";
        out << "<text x=\"600\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << std::setprecision(2) << widthM << " x " << heightM << "</text>\n";
        out << "<text x=\"730\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << std::setprecision(2) << areaM2 << "</text>\n";
        out << "<text x=\"860\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(fire) << "</text>\n";
        out << "<text x=\"960\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(el.materialName) << "</text>\n";
        y += 22;
    }

    // Room Area & Occupancy Schedule on P101
    y += 42;
    if (y < 960) {
        out << "<text x=\"40\" y=\"" << y << "\" font-family=\"sans-serif\" font-size=\"14\" font-weight=\"bold\" fill=\"#0f172a\">ROOM &amp; OCCUPANCY SCHEDULE</text>\n";
        y += 12;
        out << "<rect x=\"40\" y=\"" << y << "\" width=\"1240\" height=\"24\" fill=\"#475569\"/>\n";
        out << "<text x=\"50\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">ROOM ID</text>\n";
        out << "<text x=\"220\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">NAME</text>\n";
        out << "<text x=\"560\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">AREA (m2)</text>\n";
        out << "<text x=\"740\" y=\"" << (y + 16) << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#ffffff\">OCCUPANCY</text>\n";
        y += 24;
        for (const auto& el : doc.Elements()) {
            if (el.type != IfcElementType::Space) continue;
            if (y > 1030) break;
            const auto occIt = el.properties.find("Occupancy");
            out << "<rect x=\"40\" y=\"" << y << "\" width=\"1240\" height=\"22\" fill=\"#ffffff\" stroke=\"#cbd5e1\" stroke-width=\"0.7\"/>\n";
            out << "<text x=\"50\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(el.globalId) << "</text>\n";
            out << "<text x=\"220\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(el.name) << "</text>\n";
            out << "<text x=\"560\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << std::setprecision(1) << (el.bounds.SizeX() * el.bounds.SizeY()) << "</text>\n";
            out << "<text x=\"740\" y=\"" << (y + 15) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">" << EscapeXmlSheet(occIt != el.properties.end() ? occIt->second : "") << "</text>\n";
            y += 22;
        }
    }

    // Right-hand title block
    out << "<rect x=\"" << tbX << "\" y=\"18\" width=\"" << tbW << "\" height=\"" << (H - 36)
        << "\" fill=\"#f8fafc\" stroke=\"#0f172a\" stroke-width=\"2\"/>\n";
    out << "<rect x=\"" << tbX << "\" y=\"18\" width=\"" << tbW << "\" height=\"76\" fill=\"#0f172a\"/>\n";
    out << "<text x=\"" << (tbX + 16) << "\" y=\"50\" font-family=\"sans-serif\" font-size=\"20\" font-weight=\"bold\" fill=\"#ffffff\">SPARK3D-BIM</text>\n";
    out << "<text x=\"" << (tbX + 16) << "\" y=\"74\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#cbd5e1\">" << EscapeXmlSheet(doc.ProjectName()) << "</text>\n";
    out << "<rect x=\"" << tbX << "\" y=\"" << (H - 86) << "\" width=\"" << tbW << "\" height=\"68\" fill=\"#e2e8f0\" stroke=\"#0f172a\" stroke-width=\"1.5\"/>\n";
    out << "<text x=\"" << (tbX + 12) << "\" y=\"" << (H - 66) << "\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#475569\">SHEET NO.</text>\n";
    out << "<text x=\"" << (tbX + tbW / 2) << "\" y=\"" << (H - 30) << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"32\" font-weight=\"bold\" fill=\"#0f172a\">P101</text>\n";
    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

} // namespace spark3d::bim
