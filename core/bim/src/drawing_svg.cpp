#include "drawing_svg.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>

namespace spark3d::bim {

std::string EscapeXml(std::string_view s) {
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

std::set<std::string> ClashElementIds(const IfcDocument& doc) {
    std::set<std::string> ids;
    for (const auto& c : doc.DetectClashes(true, 0.0)) {
        ids.insert(c.elementAGlobalId);
        ids.insert(c.elementBGlobalId);
    }
    return ids;
}

void WriteSvgHeader(std::ostringstream& out, const Drawing2DOptions& opt, const std::string& title) {
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << opt.canvasWidthPx
        << "\" height=\"" << opt.canvasHeightPx << "\" viewBox=\"0 0 "
        << opt.canvasWidthPx << " " << opt.canvasHeightPx << "\">\n";
    if (opt.showOuterBorder) {
        out << "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/>\n";
        out << "<rect x=\"16\" y=\"16\" width=\"" << (opt.canvasWidthPx - 32)
            << "\" height=\"" << (opt.canvasHeightPx - 32)
            << "\" fill=\"none\" stroke=\"#0f172a\" stroke-width=\"2\"/>\n";
    }
    if (opt.showHeader) {
        out << "<text x=\"36\" y=\"48\" font-family=\"sans-serif\" font-size=\"20\" font-weight=\"bold\" fill=\"#0f172a\">"
            << EscapeXml(title) << "</text>\n";
    }
}

std::vector<double> DedupeSorted(std::vector<double> values, double eps) {
    std::sort(values.begin(), values.end());
    std::vector<double> out;
    for (double v : values) {
        if (out.empty() || std::abs(v - out.back()) > eps) {
            out.push_back(v);
        }
    }
    return out;
}

void WriteTitleBlock(
    std::ostringstream& out,
    const Drawing2DOptions& opt,
    const std::string& projectName,
    const std::string& sheetName,
    double scalePxPerMeter) {
    if (!opt.showTitleBlock) return;
    const int x = opt.canvasWidthPx - 340;
    const int y = opt.canvasHeightPx - 96;
    out << "<g id=\"title-block\">\n";
    out << "<rect x=\"" << x << "\" y=\"" << y << "\" width=\"324\" height=\"80\" fill=\"#f8fafc\" stroke=\"#0f172a\" stroke-width=\"1.5\"/>\n";
    out << "<text x=\"" << (x + 12) << "\" y=\"" << (y + 24) << "\" font-family=\"sans-serif\" font-size=\"13\" font-weight=\"bold\" fill=\"#0f172a\">"
        << EscapeXml(projectName) << "</text>\n";
    out << "<text x=\"" << (x + 12) << "\" y=\"" << (y + 46) << "\" font-family=\"sans-serif\" font-size=\"12\" fill=\"#334155\">Sheet: "
        << EscapeXml(sheetName) << "</text>\n";
    out << std::fixed << std::setprecision(1)
        << "<text x=\"" << (x + 12) << "\" y=\"" << (y + 66) << "\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#64748b\">Scale: "
        << scalePxPerMeter << " px/m | SPARK3D</text>\n";
    out << "</g>\n";
}

} // namespace spark3d::bim
