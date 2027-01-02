#include "drawing_svg.hpp"

#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>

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

std::vector<Loop> PlanOutline(const IfcElement& element, double cutHeight) {
    const ElementMesh mesh = ShapeOf(element);
    const bool isCut = element.type != IfcElementType::Stair && element.bounds.min.z < cutHeight && element.bounds.max.z > cutHeight;
    auto loops = isCut ? SectionOf(mesh, 2, cutHeight) : std::vector<Loop>{};
    return loops.empty() ? SeenFrom(mesh, 2, true) : loops;
}

double MiddleCut(const IfcDocument& doc, char axis) {
    const auto low = [axis](const Aabb3& box) { return axis == 'X' ? box.min.x : box.min.y; };
    const auto high = [axis](const Aabb3& box) { return axis == 'X' ? box.max.x : box.max.y; };
    double from = std::numeric_limits<double>::max();
    double to = std::numeric_limits<double>::lowest();
    for (const auto& el : doc.Elements()) {
        from = std::min(from, low(el.bounds));
        to = std::max(to, high(el.bounds));
    }
    if (from > to) {
        return 0.0;
    }
    const double middle = (from + to) * 0.5;
    const auto isInWall = [&](double at) {
        return std::any_of(doc.Elements().begin(), doc.Elements().end(), [&](const IfcElement& el) {
            const bool along = axis == 'X' ? el.bounds.SizeX() < el.bounds.SizeY() : el.bounds.SizeY() < el.bounds.SizeX();
            return el.type == IfcElementType::Wall && along && IsPlainBox(el) && at > low(el.bounds) - 0.05 && at < high(el.bounds) + 0.05;
        });
    };
    for (double step = 0.0; step < (to - from) * 0.5; step += 0.1) {
        for (const double at : {middle + step, middle - step}) {
            if (!isInWall(at)) {
                return at;
            }
        }
    }
    return middle;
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
        << scalePxPerMeter << " px/m | Spark Designer</text>\n";
    out << "</g>\n";
}

} // namespace spark3d::bim
