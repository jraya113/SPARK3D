#include "spark3d/bim/drawing_2d.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <vector>

namespace spark3d::bim {

namespace {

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

std::size_t LettersOf(std::string_view text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
}

/// The name without the number of the part, as BimAuthoring::AddMepRun gives it
std::string RunName(const std::string& name) {
    return name.substr(0, name.find(", part "));
}

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

int GcdInt(int a, int b) {
    while (b != 0) {
        const int t = a % b;
        a = b;
        b = t;
    }
    return a == 0 ? 1 : a;
}

const char* MaterialHatchPatternId(std::string_view materialName) {
    const std::string lower = ToLowerAscii(materialName);
    if (lower.find("conc") != std::string::npos || lower.find("cmu") != std::string::npos) {
        return "hatch-concrete";
    }
    if (lower.find("steel") != std::string::npos || lower.find("metal") != std::string::npos ||
        lower.find("alum") != std::string::npos) {
        return "hatch-steel";
    }
    if (lower.find("brick") != std::string::npos || lower.find("mason") != std::string::npos) {
        return "hatch-masonry";
    }
    if (lower.find("insul") != std::string::npos || lower.find("foam") != std::string::npos ||
        lower.find("batt") != std::string::npos) {
        return "hatch-insulation";
    }
    if (lower.find("wood") != std::string::npos || lower.find("timber") != std::string::npos ||
        lower.find("ply") != std::string::npos || lower.find("gyps") != std::string::npos) {
        return "hatch-wood";
    }
    return "hatch-default";
}

void WriteSectionHatchDefs(std::ostringstream& out) {
    out << "<defs>\n";
    out << "  <pattern id=\"hatch-concrete\" width=\"12\" height=\"12\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"12\" height=\"12\" fill=\"#e2e8f0\"/>\n"
        << "    <line x1=\"0\" y1=\"12\" x2=\"12\" y2=\"0\" stroke=\"#64748b\" stroke-width=\"0.8\"/>\n"
        << "    <circle cx=\"3\" cy=\"3\" r=\"0.9\" fill=\"#475569\"/>\n"
        << "    <circle cx=\"9\" cy=\"8\" r=\"0.8\" fill=\"#475569\"/>\n"
        << "  </pattern>\n";
    out << "  <pattern id=\"hatch-steel\" width=\"10\" height=\"10\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"10\" height=\"10\" fill=\"#cbd5e1\"/>\n"
        << "    <line x1=\"0\" y1=\"10\" x2=\"10\" y2=\"0\" stroke=\"#1e293b\" stroke-width=\"0.9\"/>\n"
        << "    <line x1=\"-2\" y1=\"4\" x2=\"4\" y2=\"-2\" stroke=\"#1e293b\" stroke-width=\"0.9\"/>\n"
        << "    <line x1=\"6\" y1=\"12\" x2=\"12\" y2=\"6\" stroke=\"#1e293b\" stroke-width=\"0.9\"/>\n"
        << "  </pattern>\n";
    out << "  <pattern id=\"hatch-masonry\" width=\"16\" height=\"10\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"16\" height=\"10\" fill=\"#fed7aa\"/>\n"
        << "    <line x1=\"0\" y1=\"5\" x2=\"16\" y2=\"5\" stroke=\"#9a3412\" stroke-width=\"0.8\"/>\n"
        << "    <line x1=\"0\" y1=\"10\" x2=\"16\" y2=\"10\" stroke=\"#9a3412\" stroke-width=\"0.8\"/>\n"
        << "    <line x1=\"0\" y1=\"0\" x2=\"0\" y2=\"5\" stroke=\"#9a3412\" stroke-width=\"0.8\"/>\n"
        << "    <line x1=\"8\" y1=\"5\" x2=\"8\" y2=\"10\" stroke=\"#9a3412\" stroke-width=\"0.8\"/>\n"
        << "  </pattern>\n";
    out << "  <pattern id=\"hatch-insulation\" width=\"12\" height=\"8\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"12\" height=\"8\" fill=\"#fef9c3\"/>\n"
        << "    <path d=\"M 0 4 Q 3 0 6 4 T 12 4\" fill=\"none\" stroke=\"#ca8a04\" stroke-width=\"0.9\"/>\n"
        << "  </pattern>\n";
    out << "  <pattern id=\"hatch-wood\" width=\"14\" height=\"8\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"14\" height=\"8\" fill=\"#fde68a\"/>\n"
        << "    <line x1=\"0\" y1=\"2\" x2=\"14\" y2=\"2\" stroke=\"#92400e\" stroke-width=\"0.6\"/>\n"
        << "    <line x1=\"0\" y1=\"6\" x2=\"14\" y2=\"6\" stroke=\"#92400e\" stroke-width=\"0.6\"/>\n"
        << "  </pattern>\n";
    out << "  <pattern id=\"hatch-default\" width=\"8\" height=\"8\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"8\" height=\"8\" fill=\"#cbd5e1\"/>\n"
        << "    <line x1=\"0\" y1=\"8\" x2=\"8\" y2=\"0\" stroke=\"#334155\" stroke-width=\"0.7\"/>\n"
        << "  </pattern>\n";
    out << "</defs>\n";
}

std::vector<double> DedupeSorted(std::vector<double> values, double eps = 0.05) {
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

} // namespace

std::string Drawing2DGenerator::FormatLength(double meters, DrawingUnitSystem units, int metricDecimals) {
    if (units == DrawingUnitSystem::Metric) {
        std::ostringstream ss;
        ss << std::fixed << std::setprecision(std::max(0, metricDecimals)) << meters << " m";
        return ss.str();
    }

    const bool negative = meters < 0.0;
    const double totalInches = std::abs(meters) * 39.37007874015748;
    const int roundedEighths = static_cast<int>(std::llround(totalInches * 8.0));
    const int feet = roundedEighths / (12 * 8);
    const int remEighths = roundedEighths % (12 * 8);
    const int inches = remEighths / 8;
    const int eighths = remEighths % 8;

    std::ostringstream ss;
    if (negative) ss << "-";
    ss << feet << "'-" << inches;
    if (eighths > 0) {
        const int g = GcdInt(eighths, 8);
        ss << " " << (eighths / g) << "/" << (8 / g);
    }
    ss << "\"";
    return ss.str();
}

std::string Drawing2DGenerator::FormatArea(double sqMeters, DrawingUnitSystem units) {
    std::ostringstream ss;
    if (units == DrawingUnitSystem::Metric) {
        ss << std::fixed << std::setprecision(2) << sqMeters << " m&#178;";
    } else {
        ss << std::fixed << std::setprecision(1) << (sqMeters * 10.76391041670972) << " sq ft";
    }
    return ss.str();
}

int Drawing2DGenerator::ResolveTagCollisions(
    std::vector<TagBox>& tags,
    int maxIterations,
    double paddingPx) {
    int adjustments = 0;
    const std::size_t n = tags.size();
    if (n < 2) return 0;

    for (int iter = 0; iter < maxIterations; ++iter) {
        bool movedAny = false;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i + 1; j < n; ++j) {
                const double dx = tags[j].x - tags[i].x;
                const double dy = tags[j].y - tags[i].y;
                const double minW = 0.5 * (tags[i].width + tags[j].width) + paddingPx;
                const double minH = 0.5 * (tags[i].height + tags[j].height) + paddingPx;
                const double overlapX = minW - std::abs(dx);
                const double overlapY = minH - std::abs(dy);
                if (overlapX > 0.0 && overlapY > 0.0) {
                    if (overlapX <= overlapY) {
                        const double dir = (dx >= 0.0) ? 1.0 : -1.0;
                        const double push = 0.5 * overlapX + 0.25;
                        tags[i].x -= dir * push;
                        tags[j].x += dir * push;
                    } else {
                        const double dir = (dy >= 0.0) ? 1.0 : -1.0;
                        const double push = 0.5 * overlapY + 0.25;
                        tags[i].y -= dir * push;
                        tags[j].y += dir * push;
                    }
                    ++adjustments;
                    movedAny = true;
                }
            }
        }
        if (!movedAny) break;
    }
    return adjustments;
}

std::string Drawing2DGenerator::BuildRevisionCloudPath(
    double x,
    double y,
    double width,
    double height,
    double arcRadiusPx) {
    const double pad = 6.0;
    const double x0 = x - pad;
    const double y0 = y - pad;
    const double x1 = x + std::max(4.0, width) + pad;
    const double y1 = y + std::max(4.0, height) + pad;
    const double w = x1 - x0;
    const double h = y1 - y0;
    const double r = std::max(4.0, arcRadiusPx);

    const int segsX = std::max(2, static_cast<int>(std::ceil(w / (2.0 * r))));
    const int segsY = std::max(2, static_cast<int>(std::ceil(h / (2.0 * r))));
    const double stepX = w / static_cast<double>(segsX);
    const double stepY = h / static_cast<double>(segsY);
    const double rx = stepX * 0.55;
    const double ry = stepY * 0.55;

    std::ostringstream d;
    d << std::fixed << std::setprecision(1);
    d << "M " << x0 << " " << y0;
    // Top edge (left -> right)
    for (int i = 1; i <= segsX; ++i) {
        d << " A " << rx << " " << rx << " 0 0 1 " << (x0 + stepX * i) << " " << y0;
    }
    // Right edge (top -> bottom)
    for (int i = 1; i <= segsY; ++i) {
        d << " A " << ry << " " << ry << " 0 0 1 " << x1 << " " << (y0 + stepY * i);
    }
    // Bottom edge (right -> left)
    for (int i = 1; i <= segsX; ++i) {
        d << " A " << rx << " " << rx << " 0 0 1 " << (x1 - stepX * i) << " " << y1;
    }
    // Left edge (bottom -> top)
    for (int i = 1; i <= segsY; ++i) {
        d << " A " << ry << " " << ry << " 0 0 1 " << x0 << " " << (y1 - stepY * i);
    }
    d << " Z";
    return d.str();
}

Result<std::string> Drawing2DGenerator::GenerateFloorPlanSvg(
    const IfcDocument& doc,
    const std::string& levelGlobalId,
    const Drawing2DOptions& opt) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId);
    }

    double minX = 0.0, minY = 0.0, maxX = 12.0, maxY = 12.0;
    bool any = false;
    for (const auto& el : doc.Elements()) {
        if (!any) {
            minX = el.bounds.min.x; minY = el.bounds.min.y;
            maxX = el.bounds.max.x; maxY = el.bounds.max.y;
            any = true;
        } else {
            minX = std::min(minX, el.bounds.min.x);
            minY = std::min(minY, el.bounds.min.y);
            maxX = std::max(maxX, el.bounds.max.x);
            maxY = std::max(maxY, el.bounds.max.y);
        }
    }

    const double spanX = std::max(1.0, maxX - minX);
    const double spanY = std::max(1.0, maxY - minY);
    const double availW = static_cast<double>(opt.canvasWidthPx) - opt.marginPx * 2.0;
    const double availH = static_cast<double>(opt.canvasHeightPx) - opt.marginPx * 2.0 - 80.0;
    const double scale = std::min(availW / spanX, availH / spanY);
    const double offsetX = (static_cast<double>(opt.canvasWidthPx) - spanX * scale) * 0.5;
    const double offsetY = opt.marginPx + (availH - spanY * scale) * 0.5;

    auto mapX = [&](double x) { return offsetX + (x - minX) * scale; };
    auto mapY = [&](double y) { return offsetY + (maxY - y) * scale; };

    const auto clashIds = ClashElementIds(doc);
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    WriteSvgHeader(out, opt, "FLOOR PLAN — " + lvl->name);

    // Gridlines with circular bubbles, which go on top of everything else
    std::ostringstream bubbles;
    bubbles << std::fixed << std::setprecision(2);
    if (opt.showGridLines) {
        out << "<g id=\"grid-lines\">\n";
        for (const auto& g : doc.GridLines()) {
            double x1 = mapX(g.start.x), y1 = mapY(g.start.y);
            double x2 = mapX(g.end.x), y2 = mapY(g.end.y);
            // The letter goes above or to the right of the building, whose parts would cover it.
            constexpr double kOut = 15.0;
            if (std::abs(x1 - x2) < 1.0) {
                y2 = std::max(y1, y2);
                y1 = std::min({y1, mapY(g.end.y), mapY(maxY)}) - kOut;
            } else if (std::abs(y1 - y2) < 1.0) {
                x2 = std::min(x1, x2);
                x1 = std::max({x1, mapX(g.end.x), mapX(maxX)}) + kOut;
            }
            out << "<line x1=\"" << x1 << "\" y1=\"" << y1 << "\" x2=\"" << x2 << "\" y2=\"" << y2
                << "\" stroke=\"#94a3b8\" stroke-width=\"1\" stroke-dasharray=\"6,4\"/>\n";
            bubbles << "<circle cx=\"" << x1 << "\" cy=\"" << y1
                << "\" r=\"13\" fill=\"#ffffff\" stroke=\"#334155\" stroke-width=\"1.2\"/>\n";
            bubbles << "<text x=\"" << x1 << "\" y=\"" << (y1 + 4.0)
                << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">"
                << EscapeXml(g.label) << "</text>\n";
        }
        out << "</g>\n";
    }

    struct Label {
        std::string text; // Ready for the file
        std::size_t letters = 0;
        double x = 0.0;
        double y = 0.0;
        const char* color = "";
    };
    std::vector<Label> labels;

    // Room spaces first (subtle background fill)
    for (const auto& el : doc.Elements()) {
        if (el.levelGlobalId != levelGlobalId || el.type != IfcElementType::Space) continue;
        const double x = mapX(el.bounds.min.x);
        const double y = mapY(el.bounds.max.y);
        const double w = el.bounds.SizeX() * scale;
        const double h = el.bounds.SizeY() * scale;
        const double area = el.bounds.SizeX() * el.bounds.SizeY();
        out << "<rect x=\"" << x << "\" y=\"" << y << "\" width=\"" << w << "\" height=\"" << h
            << "\" fill=\"#f1f5f9\" fill-opacity=\"0.65\" stroke=\"#cbd5e1\" stroke-width=\"1\"/>\n";
        labels.push_back({EscapeXml(el.name) + " (" + FormatArea(area, opt.units) + ")", LettersOf(el.name) + 11, x + w * 0.5, y + h * 0.5, "#334155"});
    }
    const std::size_t rooms = labels.size();
    // One name for all parts of a duct that was led around something, at its longest part
    std::map<std::string, const IfcElement*> runs;
    for (const auto& el : doc.Elements()) {
        if (el.levelGlobalId == levelGlobalId && (el.type == IfcElementType::Duct || el.type == IfcElementType::Pipe)) {
            const auto [at, isNew] = runs.try_emplace(RunName(el.name), &el);
            const auto reach = [](const IfcElement& part) { return std::max(part.bounds.SizeX(), part.bounds.SizeY()); };
            if (!isNew && reach(el) > reach(*at->second)) {
                at->second = &el;
            }
        }
    }
    for (const auto& [name, el] : runs) {
        const auto airflow = el->properties.find("AirflowCFM");
        const std::string text = name + " (" + (airflow != el->properties.end() ? airflow->second + " CFM" : el->materialName) + ")";
        const auto middle = el->bounds.Center();
        labels.push_back({EscapeXml(text), LettersOf(text), mapX(middle.x), mapY(middle.y), "#0c4a6e"});
    }

    std::set<std::string> revisionIds;
    if (opt.revisionDiff != nullptr) {
        for (const auto& entry : opt.revisionDiff->entries) {
            if (entry.kind == DiffKind::Added || entry.kind == DiffKind::Modified) {
                revisionIds.insert(entry.globalId);
            }
        }
    }

    // Solid architectural / structural / MEP elements
    struct PendingTag {
        TagBox box;
        bool isDoor = true;
    };
    std::vector<PendingTag> pendingTags;
    std::vector<std::tuple<double, double, double, double>> revCloudBoxes;
    int doorTag = 0;
    int winTag = 0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const bool isColumnSpanning = (el.type == IfcElementType::Column &&
                                       el.bounds.min.z <= lvl->elevationMeters + 0.1 &&
                                       el.bounds.max.z >= lvl->elevationMeters + 0.1);
        if (el.levelGlobalId != levelGlobalId && !isColumnSpanning) continue;

        const double x = mapX(el.bounds.min.x);
        const double y = mapY(el.bounds.max.y);
        const double w = std::max(2.0, el.bounds.SizeX() * scale);
        const double h = std::max(2.0, el.bounds.SizeY() * scale);
        const bool isClash = opt.showClashes && clashIds.contains(el.globalId);

        std::string fill = "#cbd5e1";
        std::string stroke = "#0f172a";
        std::string dash;
        if (isClash) {
            fill = "#fca5a5";
            stroke = "#b91c1c";
        } else if (el.type == IfcElementType::Wall) {
            fill = "#334155";
        } else if (el.type == IfcElementType::Column) {
            fill = "#475569";
        } else if (el.type == IfcElementType::Door) {
            fill = "#fef3c7";
            stroke = "#b45309";
        } else if (el.type == IfcElementType::Window) {
            fill = "#bae6fd";
            stroke = "#0369a1";
        } else if (el.type == IfcElementType::Beam) {
            fill = "none";
            stroke = "#64748b";
            dash = " stroke-dasharray=\"8,4\"";
        } else if (el.discipline == IfcDiscipline::MEP) {
            fill = "#7dd3fc";
            stroke = "#0284c7";
        } else if (el.type == IfcElementType::Slab || el.type == IfcElementType::Roof) {
            continue;
        }

        out << "<rect id=\"" << EscapeXml(el.globalId) << "\" x=\"" << x << "\" y=\"" << y
            << "\" width=\"" << w << "\" height=\"" << h
            << "\" fill=\"" << fill << "\" stroke=\"" << stroke << "\" stroke-width=\"1.4\"" << dash << "/>\n";

        if (el.discipline == IfcDiscipline::MEP && el.properties.contains("FixtureKind")) {
            out << "<circle cx=\"" << (x + w * 0.5) << "\" cy=\"" << (y + h * 0.5)
                << "\" r=\"5\" fill=\"#0284c7\" stroke=\"#ffffff\" stroke-width=\"1\"/>\n";
        }

        // Revit-style Door (D#) & Window (W#) annotation tag bubbles (deferred for collision avoidance)
        if (el.type == IfcElementType::Door || el.type == IfcElementType::Window) {
            if (el.type == IfcElementType::Door) {
                ++doorTag;
                const std::string tag = "D" + std::to_string(doorTag);
                // Architectural 90-degree door swing leaf + dashed arc
                const double rSwing = std::max(8.0, std::min(w, 28.0));
                out << "<line x1=\"" << x << "\" y1=\"" << y << "\" x2=\"" << x << "\" y2=\"" << (y - rSwing)
                    << "\" stroke=\"#b45309\" stroke-width=\"1.2\"/>\n";
                out << "<path d=\"M " << x << " " << (y - rSwing) << " A " << rSwing << " " << rSwing
                    << " 0 0 1 " << (x + rSwing) << " " << y
                    << "\" fill=\"none\" stroke=\"#b45309\" stroke-width=\"0.9\" stroke-dasharray=\"3,2\"/>\n";
                TagBox tb;
                tb.id = tag;
                tb.anchorX = x + w * 0.5;
                tb.anchorY = y + h * 0.5;
                tb.x = tb.anchorX;
                tb.y = tb.anchorY - 16.0;
                tb.width = 20.0;
                tb.height = 20.0;
                pendingTags.push_back({tb, true});
            } else {
                ++winTag;
                const std::string tag = "W" + std::to_string(winTag);
                TagBox tb;
                tb.id = tag;
                tb.anchorX = x + w * 0.5;
                tb.anchorY = y;
                tb.x = tb.anchorX;
                tb.y = tb.anchorY - 14.0;
                tb.width = 24.0;
                tb.height = 22.0;
                pendingTags.push_back({tb, false});
            }
        }

        if (revisionIds.contains(el.globalId)) {
            revCloudBoxes.emplace_back(x, y, w, h);
        }
    }

    // Run deterministic AABB collision-avoidance pass over Door/Window tags and names
    if (!pendingTags.empty() || !labels.empty()) {
        constexpr double kLabelFont = 11.0;
        // Names of rooms go above the line of the section, and those of ducts below it.
        const double cutLine = mapY((minY + maxY) * 0.5);
        for (std::size_t i = 0; i < labels.size() && opt.showGridLines; ++i) {
            if (std::abs(labels[i].y - cutLine) < kLabelFont) {
                labels[i].y = cutLine + (i < rooms ? -kLabelFont : kLabelFont);
            }
        }
        std::vector<TagBox> boxes;
        boxes.reserve(pendingTags.size() + labels.size());
        for (const auto& pt : pendingTags) boxes.push_back(pt.box);
        for (const auto& label : labels) {
            boxes.push_back({label.text, label.x, label.y, 0.6 * kLabelFont * static_cast<double>(label.letters), kLabelFont + 3.0, label.x, label.y});
        }
        ResolveTagCollisions(boxes, 60, 4.0);
        for (std::size_t i = 0; i < labels.size(); ++i) {
            const auto& b = boxes[pendingTags.size() + i];
            if (std::hypot(b.x - b.anchorX, b.y - b.anchorY) > b.height) {
                out << "<line x1=\"" << b.anchorX << "\" y1=\"" << b.anchorY << "\" x2=\"" << b.x << "\" y2=\"" << b.y
                    << "\" stroke=\"#64748b\" stroke-width=\"0.8\" stroke-dasharray=\"2,2\"/>\n";
            }
        }
        for (std::size_t i = 0; i < labels.size(); ++i) {
            const auto& b = boxes[pendingTags.size() + i];
            out << "<rect x=\"" << (b.x - b.width * 0.5) << "\" y=\"" << (b.y - b.height * 0.5) << "\" width=\"" << b.width << "\" height=\"" << b.height
                << "\" fill=\"#ffffff\" fill-opacity=\"0.85\"/>\n";
            out << "<text x=\"" << b.x << "\" y=\"" << (b.y + 4.0) << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"" << kLabelFont
                << "\" font-weight=\"bold\" fill=\"" << labels[i].color << "\">" << labels[i].text << "</text>\n";
        }
        out << "<g id=\"annotation-tags\">\n";
        for (std::size_t i = 0; i < pendingTags.size(); ++i) {
            const auto& b = boxes[i];
            const double dist = std::hypot(b.x - b.anchorX, b.y - b.anchorY);
            if (dist > 22.0) {
                out << "<line x1=\"" << b.anchorX << "\" y1=\"" << b.anchorY
                    << "\" x2=\"" << b.x << "\" y2=\"" << b.y
                    << "\" stroke=\"#64748b\" stroke-width=\"0.8\" stroke-dasharray=\"2,2\"/>\n";
            }
            if (pendingTags[i].isDoor) {
                out << "<circle cx=\"" << b.x << "\" cy=\"" << b.y
                    << "\" r=\"9\" fill=\"#fef3c7\" stroke=\"#b45309\" stroke-width=\"1.2\"/>\n";
                out << "<text x=\"" << b.x << "\" y=\"" << (b.y + 3.5)
                    << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9\" font-weight=\"bold\" fill=\"#78350f\">"
                    << EscapeXml(b.id) << "</text>\n";
            } else {
                out << "<polygon points=\"" << b.x << "," << (b.y - 10.0) << " "
                    << (b.x + 11.0) << "," << b.y << " "
                    << b.x << "," << (b.y + 10.0) << " "
                    << (b.x - 11.0) << "," << b.y
                    << "\" fill=\"#e0f2fe\" stroke=\"#0369a1\" stroke-width=\"1.2\"/>\n";
                out << "<text x=\"" << b.x << "\" y=\"" << (b.y + 3.0)
                    << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"8\" font-weight=\"bold\" fill=\"#0c4a6e\">"
                    << EscapeXml(b.id) << "</text>\n";
            }
        }
        out << "</g>\n";
    }

    // Automated Revision Clouds from BimModelDiff
    if (!revCloudBoxes.empty()) {
        out << "<g id=\"revision-clouds\">\n";
        for (const auto& [rx, ry, rw, rh] : revCloudBoxes) {
            const std::string pathD = BuildRevisionCloudPath(rx, ry, rw, rh, 9.0);
            out << "<path d=\"" << pathD
                << "\" fill=\"none\" stroke=\"#dc2626\" stroke-width=\"1.6\"/>\n";
            const double tx = rx + rw + 10.0;
            const double ty = ry - 6.0;
            out << "<polygon points=\"" << tx << "," << (ty - 10.0) << " "
                << (tx + 9.0) << "," << (ty + 4.0) << " "
                << (tx - 9.0) << "," << (ty + 4.0)
                << "\" fill=\"#fef2f2\" stroke=\"#dc2626\" stroke-width=\"1.1\"/>\n";
            out << "<text x=\"" << tx << "\" y=\"" << (ty + 2.0)
                << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"6.5\" font-weight=\"bold\" fill=\"#991b1b\">"
                << EscapeXml(opt.revisionLabel) << "</text>\n";
        }
        out << "</g>\n";
    }

    // Exterior bay chain dimension strings + overall dimension lines
    if (opt.showDimensions) {
        out << "<g id=\"dimensions\">\n";
        const double dimYOverall = mapY(minY) + 46.0;
        const double dimYChain = mapY(minY) + 24.0;
        if (opt.showChainDimensions) {
            std::vector<double> gxVals;
            std::vector<double> gyVals;
            for (const auto& g : doc.GridLines()) {
                if (std::abs(g.start.x - g.end.x) < 0.05) gxVals.push_back(g.start.x);
                if (std::abs(g.start.y - g.end.y) < 0.05) gyVals.push_back(g.start.y);
            }
            const auto ux = DedupeSorted(std::move(gxVals));
            if (ux.size() >= 2) {
                for (std::size_t i = 0; i + 1 < ux.size(); ++i) {
                    const double px0 = mapX(ux[i]);
                    const double px1 = mapX(ux[i + 1]);
                    const double bay = ux[i + 1] - ux[i];
                    out << "<line x1=\"" << px0 << "\" y1=\"" << dimYChain << "\" x2=\"" << px1 << "\" y2=\"" << dimYChain
                        << "\" stroke=\"#334155\" stroke-width=\"0.9\"/>\n";
                    out << "<line x1=\"" << (px0 - 3.5) << "\" y1=\"" << (dimYChain + 3.5) << "\" x2=\"" << (px0 + 3.5) << "\" y2=\"" << (dimYChain - 3.5)
                        << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out << "<line x1=\"" << (px1 - 3.5) << "\" y1=\"" << (dimYChain + 3.5) << "\" x2=\"" << (px1 + 3.5) << "\" y2=\"" << (dimYChain - 3.5)
                        << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out << "<text x=\"" << ((px0 + px1) * 0.5) << "\" y=\"" << (dimYChain - 4.0)
                        << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#334155\">"
                        << EscapeXml(FormatLength(bay, opt.units)) << "</text>\n";
                }
            }
            const auto uy = DedupeSorted(std::move(gyVals));
            if (uy.size() >= 2) {
                const double dimXChain = mapX(minX) - 24.0;
                for (std::size_t i = 0; i + 1 < uy.size(); ++i) {
                    const double py0 = mapY(uy[i]);
                    const double py1 = mapY(uy[i + 1]);
                    const double bay = uy[i + 1] - uy[i];
                    out << "<line x1=\"" << dimXChain << "\" y1=\"" << py0 << "\" x2=\"" << dimXChain << "\" y2=\"" << py1
                        << "\" stroke=\"#334155\" stroke-width=\"0.9\"/>\n";
                    out << "<line x1=\"" << (dimXChain - 3.5) << "\" y1=\"" << (py0 + 3.5) << "\" x2=\"" << (dimXChain + 3.5) << "\" y2=\"" << (py0 - 3.5)
                        << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out << "<line x1=\"" << (dimXChain - 3.5) << "\" y1=\"" << (py1 + 3.5) << "\" x2=\"" << (dimXChain + 3.5) << "\" y2=\"" << (py1 - 3.5)
                        << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out << "<text x=\"" << (dimXChain - 6.0) << "\" y=\"" << ((py0 + py1) * 0.5 + 3.0)
                        << "\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"9\" fill=\"#334155\">"
                        << EscapeXml(FormatLength(bay, opt.units)) << "</text>\n";
                }
            }
        }
        out << "<line x1=\"" << mapX(minX) << "\" y1=\"" << dimYOverall << "\" x2=\"" << mapX(maxX) << "\" y2=\"" << dimYOverall
            << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
        out << "<text x=\"" << ((mapX(minX) + mapX(maxX)) * 0.5) << "\" y=\"" << (dimYOverall - 5.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"12\" font-weight=\"bold\" fill=\"#0f172a\">"
            << EscapeXml(FormatLength(spanX, opt.units)) << "</text>\n";
        out << "</g>\n";
    }

    // Linked Revit-style Section Cut Line & Callout Bubble (A-A -> A101)
    if (opt.showGridLines) {
        const double sy = mapY((minY + maxY) * 0.5);
        const double sx0 = mapX(minX) - 28.0;
        const double sx1 = mapX(maxX) + 28.0;
        out << "<line x1=\"" << sx0 << "\" y1=\"" << sy << "\" x2=\"" << sx1 << "\" y2=\"" << sy
            << "\" stroke=\"#0f172a\" stroke-width=\"1.5\" stroke-dasharray=\"12,4,3,4\"/>\n";
        // Left callout bubble
        out << "<circle cx=\"" << (sx0 - 14.0) << "\" cy=\"" << sy
            << "\" r=\"14\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.6\"/>\n";
        out << "<line x1=\"" << (sx0 - 28.0) << "\" y1=\"" << sy << "\" x2=\"" << sx0 << "\" y2=\"" << sy
            << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out << "<text x=\"" << (sx0 - 14.0) << "\" y=\"" << (sy - 3.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9\" font-weight=\"bold\" fill=\"#0f172a\">A</text>\n";
        out << "<text x=\"" << (sx0 - 14.0) << "\" y=\"" << (sy + 10.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"7\" fill=\"#334155\">A101</text>\n";
        // Right tail flag
        out << "<circle cx=\"" << (sx1 + 14.0) << "\" cy=\"" << sy
            << "\" r=\"14\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.6\"/>\n";
        out << "<text x=\"" << (sx1 + 14.0) << "\" y=\"" << (sy + 4.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">A</text>\n";
    }

    out << bubbles.str();

    // Room Color-Fill Legend swatch when Spaces exist
    bool hasSpaces = false;
    for (const auto& el : doc.Elements()) {
        if (el.levelGlobalId == levelGlobalId && el.type == IfcElementType::Space) {
            hasSpaces = true; break;
        }
    }
    if (hasSpaces && opt.showTitleBlock) {
        out << "<rect x=\"36\" y=\"" << (opt.canvasHeightPx - 88) << "\" width=\"210\" height=\"46\" fill=\"#f8fafc\" stroke=\"#cbd5e1\" stroke-width=\"1\"/>\n";
        out << "<text x=\"46\" y=\"" << (opt.canvasHeightPx - 70) << "\" font-family=\"sans-serif\" font-size=\"9\" font-weight=\"bold\" fill=\"#0f172a\">ROOM COLOR SCHEME</text>\n";
        out << "<rect x=\"46\" y=\"" << (opt.canvasHeightPx - 62) << "\" width=\"14\" height=\"10\" fill=\"#dbeafe\" stroke=\"#3b82f6\" stroke-width=\"0.8\"/>\n";
        out << "<text x=\"66\" y=\"" << (opt.canvasHeightPx - 53) << "\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#334155\">Occupied / Office Area</text>\n";
    }

    // Graphic Scale Bar (0 .. 2 .. 4 m) + compact North Arrow on standalone Floor Plans
    if (opt.showTitleBlock) {
        const double barLen = 4.0 * scale;
        const double bx = 268.0;
        const double by = opt.canvasHeightPx - 58.0;
        out << "<rect x=\"" << bx << "\" y=\"" << by << "\" width=\"" << (barLen * 0.5) << "\" height=\"8\" fill=\"#0f172a\"/>\n";
        out << "<rect x=\"" << (bx + barLen * 0.5) << "\" y=\"" << by << "\" width=\"" << (barLen * 0.5) << "\" height=\"8\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1\"/>\n";
        out << "<text x=\"" << bx << "\" y=\"" << (by - 4.0) << "\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#0f172a\">0</text>\n";
        out << "<text x=\"" << (bx + barLen * 0.5) << "\" y=\"" << (by - 4.0) << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#0f172a\">"
            << EscapeXml(FormatLength(2.0, opt.units, 0)) << "</text>\n";
        out << "<text x=\"" << (bx + barLen) << "\" y=\"" << (by - 4.0) << "\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#0f172a\">"
            << EscapeXml(FormatLength(4.0, opt.units, 0)) << "</text>\n";
        // Graphic North Arrow badge
        const double nx = bx + barLen + 42.0;
        const double ny = by + 4.0;
        out << "<circle cx=\"" << nx << "\" cy=\"" << ny << "\" r=\"14\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
        out << "<polygon points=\"" << nx << "," << (ny - 11) << " " << (nx - 5) << "," << (ny + 7)
            << " " << nx << "," << (ny + 3) << " " << (nx + 5) << "," << (ny + 7) << "\" fill=\"#0f172a\"/>\n";
    }

    WriteTitleBlock(out, opt, doc.ProjectName(), lvl->name + " Plan", scale);
    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> Drawing2DGenerator::GenerateSectionSvg(
    const IfcDocument& doc,
    char cutAxis,
    double cutPositionMeters,
    const Drawing2DOptions& opt) {
    const char axis = (cutAxis == 'x' || cutAxis == 'X') ? 'X' : 'Y';
    double minH = 0.0, maxH = 12.0, minZ = -0.5, maxZ = 8.0;
    bool any = false;
    for (const auto& el : doc.Elements()) {
        const double h0 = (axis == 'Y') ? el.bounds.min.x : el.bounds.min.y;
        const double h1 = (axis == 'Y') ? el.bounds.max.x : el.bounds.max.y;
        if (!any) {
            minH = h0; maxH = h1; minZ = el.bounds.min.z; maxZ = el.bounds.max.z;
            any = true;
        } else {
            minH = std::min(minH, h0); maxH = std::max(maxH, h1);
            minZ = std::min(minZ, el.bounds.min.z); maxZ = std::max(maxZ, el.bounds.max.z);
        }
    }

    const double leftPad = 150.0;
    const double spanH = std::max(1.0, maxH - minH);
    const double spanZ = std::max(1.0, maxZ - minZ);
    const double availW = static_cast<double>(opt.canvasWidthPx) - opt.marginPx - leftPad - 40.0;
    const double availH = static_cast<double>(opt.canvasHeightPx) - opt.marginPx * 2.0 - 80.0;
    const double scale = std::min(availW / spanH, availH / spanZ);
    const double offsetX = leftPad + (availW - spanH * scale) * 0.5;
    const double offsetY = opt.marginPx + (availH - spanZ * scale) * 0.5;

    auto mapH = [&](double h) { return offsetX + (h - minH) * scale; };
    auto mapZ = [&](double z) { return offsetY + (maxZ - z) * scale; };

    const auto clashIds = ClashElementIds(doc);
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    std::ostringstream secTitle;
    secTitle << std::fixed << std::setprecision(1) << "SECTION " << axis << " = " << cutPositionMeters << " m";
    WriteSvgHeader(out, opt, secTitle.str());
    if (opt.showMaterialHatching) {
        WriteSectionHatchDefs(out);
    }

    // Level datum lines & exterior vertical dimension string
    for (const auto& lvl : doc.Levels()) {
        const double y = mapZ(lvl.elevationMeters);
        out << "<line x1=\"40\" y1=\"" << y << "\" x2=\"" << (opt.canvasWidthPx - 40) << "\" y2=\"" << y
            << "\" stroke=\"#64748b\" stroke-width=\"1\" stroke-dasharray=\"10,4\"/>\n";
        out << "<text x=\"44\" y=\"" << (y - 6.0)
            << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#334155\">"
            << EscapeXml(lvl.name) << " (" << EscapeXml(FormatLength(lvl.elevationMeters, opt.units, 1)) << ")</text>\n";
    }

    // Structural grid bubbles along top of section
    if (opt.showGridLines) {
        for (const auto& g : doc.GridLines()) {
            const bool isVertToAxis = (axis == 'Y')
                ? (std::abs(g.start.x - g.end.x) < 0.05)
                : (std::abs(g.start.y - g.end.y) < 0.05);
            if (!isVertToAxis) continue;
            const double gx = mapH((axis == 'Y') ? g.start.x : g.start.y);
            const double gyTop = opt.marginPx - 28.0;
            out << "<line x1=\"" << gx << "\" y1=\"" << (gyTop + 14.0) << "\" x2=\"" << gx
                << "\" y2=\"" << (opt.canvasHeightPx - opt.marginPx - 36.0)
                << "\" stroke=\"#94a3b8\" stroke-width=\"0.9\" stroke-dasharray=\"6,4\"/>\n";
            out << "<circle cx=\"" << gx << "\" cy=\"" << gyTop
                << "\" r=\"13\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.4\"/>\n";
            out << "<text x=\"" << gx << "\" y=\"" << (gyTop + 4.0)
                << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">"
                << EscapeXml(g.label) << "</text>\n";
        }
    }

    // Bay chain + overall horizontal & vertical dimension strings
    if (opt.showDimensions) {
        const double dimY = opt.canvasHeightPx - opt.marginPx - 18.0;
        const double hx0 = mapH(minH);
        const double hx1 = mapH(maxH);
        if (opt.showChainDimensions) {
            std::vector<double> gridStations;
            for (const auto& g : doc.GridLines()) {
                const bool isVertToAxis = (axis == 'Y')
                    ? (std::abs(g.start.x - g.end.x) < 0.05)
                    : (std::abs(g.start.y - g.end.y) < 0.05);
                if (isVertToAxis) {
                    gridStations.push_back((axis == 'Y') ? g.start.x : g.start.y);
                }
            }
            const auto uq = DedupeSorted(std::move(gridStations));
            if (uq.size() >= 2) {
                const double cy = dimY - 22.0;
                for (std::size_t i = 0; i + 1 < uq.size(); ++i) {
                    const double px0 = mapH(uq[i]);
                    const double px1 = mapH(uq[i + 1]);
                    out << "<line x1=\"" << px0 << "\" y1=\"" << cy << "\" x2=\"" << px1 << "\" y2=\"" << cy
                        << "\" stroke=\"#334155\" stroke-width=\"0.9\"/>\n";
                    out << "<text x=\"" << ((px0 + px1) * 0.5) << "\" y=\"" << (cy - 3.5)
                        << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#334155\">"
                        << EscapeXml(FormatLength(uq[i + 1] - uq[i], opt.units, 1)) << "</text>\n";
                }
            }
        }
        out << "<line x1=\"" << hx0 << "\" y1=\"" << dimY << "\" x2=\"" << hx1 << "\" y2=\"" << dimY
            << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out << "<text x=\"" << ((hx0 + hx1) * 0.5) << "\" y=\"" << (dimY - 4.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#0f172a\">"
            << EscapeXml(FormatLength(spanH, opt.units, 1)) << "</text>\n";
        const double dimX = opt.canvasWidthPx - 58.0;
        const double zy0 = mapZ(minZ);
        const double zy1 = mapZ(maxZ);
        out << "<line x1=\"" << dimX << "\" y1=\"" << zy0 << "\" x2=\"" << dimX << "\" y2=\"" << zy1
            << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out << "<text x=\"" << (dimX - 6.0) << "\" y=\"" << ((zy0 + zy1) * 0.5)
            << "\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">"
            << EscapeXml(FormatLength(spanZ, opt.units, 1)) << "</text>\n";
    }

    // Elements intersected by cut plane (within generous band so structural frame reads clearly)
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const double c0 = (axis == 'Y') ? el.bounds.min.y : el.bounds.min.x;
        const double c1 = (axis == 'Y') ? el.bounds.max.y : el.bounds.max.x;
        if (cutPositionMeters < c0 - 0.5 || cutPositionMeters > c1 + 0.5) continue;

        const double h0 = (axis == 'Y') ? el.bounds.min.x : el.bounds.min.y;
        const double h1 = (axis == 'Y') ? el.bounds.max.x : el.bounds.max.y;
        const double x = mapH(h0);
        const double y = mapZ(el.bounds.max.z);
        const double w = std::max(2.0, (h1 - h0) * scale);
        const double h = std::max(2.0, el.bounds.SizeZ() * scale);
        const bool isClash = opt.showClashes && clashIds.contains(el.globalId);
        std::string fill = isClash ? "#fca5a5"
            : (el.discipline == IfcDiscipline::MEP ? "#7dd3fc"
               : (opt.showMaterialHatching ? (std::string("url(#") + MaterialHatchPatternId(el.materialName) + ")") : "#475569"));
        const char* stroke = isClash ? "#b91c1c" : "#0f172a";

        out << "<rect id=\"" << EscapeXml(el.globalId) << "\" x=\"" << x << "\" y=\"" << y
            << "\" width=\"" << w << "\" height=\"" << h
            << "\" fill=\"" << fill << "\" stroke=\"" << stroke << "\" stroke-width=\"1.4\"/>\n";
    }

    WriteTitleBlock(out, opt, doc.ProjectName(), std::string("Section ") + axis, scale);
    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> Drawing2DGenerator::GenerateElevationSvg(
    const IfcDocument& doc,
    ElevationDirection direction,
    const Drawing2DOptions& opt) {
    if (doc.Elements().empty()) {
        return Result<std::string>::Failure("Cannot generate elevation: document has no elements.");
    }

    const char* dirName = "South";
    switch (direction) {
    case ElevationDirection::North: dirName = "North"; break;
    case ElevationDirection::South: dirName = "South"; break;
    case ElevationDirection::East:  dirName = "East";  break;
    case ElevationDirection::West:  dirName = "West";  break;
    }

    double minH = std::numeric_limits<double>::max();
    double maxH = std::numeric_limits<double>::lowest();
    double minZ = 0.0;
    double maxZ = 4.0;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const bool alongX = (direction == ElevationDirection::South || direction == ElevationDirection::North);
        minH = std::min(minH, alongX ? el.bounds.min.x : el.bounds.min.y);
        maxH = std::max(maxH, alongX ? el.bounds.max.x : el.bounds.max.y);
        minZ = std::min(minZ, el.bounds.min.z);
        maxZ = std::max(maxZ, el.bounds.max.z);
    }
    for (const auto& lvl : doc.Levels()) {
        minZ = std::min(minZ, lvl.elevationMeters);
        maxZ = std::max(maxZ, lvl.elevationMeters);
    }
    minH -= 1.0; maxH += 1.0;
    maxZ += 1.0;

    const double spanH = std::max(1.0, maxH - minH);
    const double spanZ = std::max(1.0, maxZ - minZ);
    const double drawW = opt.canvasWidthPx - 2.0 * opt.marginPx - 60.0;
    const double drawH = opt.canvasHeightPx - 2.0 * opt.marginPx - 90.0;
    const double scale = std::min(drawW / spanH, drawH / spanZ);

    const bool flipH = (direction == ElevationDirection::North || direction == ElevationDirection::West);
    auto mapH = [&](double v) {
        const double u = flipH ? (maxH - v) : (v - minH);
        return opt.marginPx + 60.0 + u * scale;
    };
    auto mapZ = [&](double z) {
        return opt.marginPx + 30.0 + (maxZ - z) * scale;
    };

    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    WriteSvgHeader(out, opt, doc.ProjectName() + " — " + dirName + " Elevation");

    // Level datum lines & elevation tags
    for (const auto& lvl : doc.Levels()) {
        const double zy = mapZ(lvl.elevationMeters);
        out << "<line x1=\"40\" y1=\"" << zy << "\" x2=\"" << (opt.canvasWidthPx - 40)
            << "\" y2=\"" << zy << "\" stroke=\"#94a3b8\" stroke-dasharray=\"8,5\" stroke-width=\"1\"/>\n";
        out << "<text x=\"44\" y=\"" << (zy - 4)
            << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#334155\">"
            << EscapeXml(lvl.name) << " (" << EscapeXml(FormatLength(lvl.elevationMeters, opt.units, 1)) << ")</text>\n";
    }

    // Ground grade line
    const double gradeY = mapZ(0.0);
    out << "<line x1=\"" << mapH(minH) << "\" y1=\"" << gradeY
        << "\" x2=\"" << mapH(maxH) << "\" y2=\"" << gradeY
        << "\" stroke=\"#0f172a\" stroke-width=\"2.5\"/>\n";

    // Painter's sort back-to-front relative to viewer direction
    std::vector<const IfcElement*> sorted;
    for (const auto& el : doc.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        sorted.push_back(&el);
    }
    auto depthKey = [&](const IfcElement* el) {
        const auto c = el->bounds.Center();
        switch (direction) {
        case ElevationDirection::South: return -c.y; // larger y is further back -> draw first
        case ElevationDirection::North: return c.y;
        case ElevationDirection::East:  return -c.x;
        case ElevationDirection::West:  return c.x;
        default: return -c.y;
        }
    };
    std::sort(sorted.begin(), sorted.end(), [&](const IfcElement* a, const IfcElement* b) {
        return depthKey(a) < depthKey(b);
    });

    for (const auto* el : sorted) {
        const bool alongX = (direction == ElevationDirection::South || direction == ElevationDirection::North);
        const double h0 = alongX ? el->bounds.min.x : el->bounds.min.y;
        const double h1 = alongX ? el->bounds.max.x : el->bounds.max.y;
        const double x0 = mapH(h0);
        const double x1 = mapH(h1);
        const double x = std::min(x0, x1);
        const double w = std::max(1.5, std::abs(x1 - x0));
        const double y = mapZ(el->bounds.max.z);
        const double h = std::max(1.5, el->bounds.SizeZ() * scale);

        const char* fill = "#e2e8f0";
        const char* opacity = "1.0";
        switch (el->type) {
        case IfcElementType::Wall:    fill = "#d6cec2"; break;
        case IfcElementType::Slab:    fill = "#64748b"; break;
        case IfcElementType::Roof:    fill = "#94a3b8"; opacity = "0.75"; break;
        case IfcElementType::Column:  fill = "#475569"; break;
        case IfcElementType::Beam:    fill = "#334155"; break;
        case IfcElementType::Footing: fill = "#475569"; break;
        case IfcElementType::Window:  fill = "#7dd3fc"; opacity = "0.72"; break;
        case IfcElementType::Door:    fill = "#78350f"; break;
        case IfcElementType::Duct:    fill = "#38bdf8"; opacity = "0.85"; break;
        case IfcElementType::Pipe:    fill = "#2dd4bf"; opacity = "0.85"; break;
        case IfcElementType::Stair:   fill = "#cbd5e1"; break;
        default: break;
        }
        out << "<rect id=\"" << EscapeXml(el->globalId) << "\" x=\"" << x << "\" y=\"" << y
            << "\" width=\"" << w << "\" height=\"" << h
            << "\" fill=\"" << fill << "\" fill-opacity=\"" << opacity
            << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
    }

    // Structural grid bubbles & overall dimension strings on Elevation
    if (opt.showGridLines) {
        const bool alongX = (direction == ElevationDirection::South || direction == ElevationDirection::North);
        for (const auto& g : doc.GridLines()) {
            const bool relevant = alongX
                ? (std::abs(g.start.x - g.end.x) < 0.05)
                : (std::abs(g.start.y - g.end.y) < 0.05);
            if (!relevant) continue;
            const double gx = mapH(alongX ? g.start.x : g.start.y);
            const double gyTop = opt.marginPx - 14.0;
            out << "<line x1=\"" << gx << "\" y1=\"" << (gyTop + 13.0) << "\" x2=\"" << gx
                << "\" y2=\"" << gradeY
                << "\" stroke=\"#cbd5e1\" stroke-width=\"0.9\" stroke-dasharray=\"5,4\"/>\n";
            out << "<circle cx=\"" << gx << "\" cy=\"" << gyTop
                << "\" r=\"12\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.4\"/>\n";
            out << "<text x=\"" << gx << "\" y=\"" << (gyTop + 4.0)
                << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">"
                << EscapeXml(g.label) << "</text>\n";
        }
    }
    if (opt.showDimensions) {
        const double dimY = std::max(gradeY, mapZ(minZ)) + 14.0;
        const double xA = std::min(mapH(minH + 1.0), mapH(maxH - 1.0));
        const double xB = std::max(mapH(minH + 1.0), mapH(maxH - 1.0));
        out << "<line x1=\"" << xA << "\" y1=\"" << dimY << "\" x2=\"" << xB << "\" y2=\"" << dimY
            << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out << "<text x=\"" << ((xA + xB) * 0.5) << "\" y=\"" << (dimY + 14.0)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#0f172a\">"
            << EscapeXml(FormatLength(std::max(0.0, spanH - 2.0), opt.units, 1)) << "</text>\n";
    }

    WriteTitleBlock(out, opt, doc.ProjectName(), std::string(dirName) + " Elevation", scale);
    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<std::string> Drawing2DGenerator::GenerateRcpSvg(
    const IfcDocument& doc,
    const std::string& levelGlobalId,
    const Drawing2DOptions& opt) {
    const auto lvl = doc.FindLevel(levelGlobalId);
    if (!lvl) {
        return Result<std::string>::Failure("Level not found for RCP: " + levelGlobalId);
    }

    double minX = 0.0, maxX = 16.0, minY = 0.0, maxY = 12.0;
    bool any = false;
    for (const auto& el : doc.Elements()) {
        if (el.levelGlobalId != levelGlobalId) continue;
        if (!any) {
            minX = el.bounds.min.x; maxX = el.bounds.max.x;
            minY = el.bounds.min.y; maxY = el.bounds.max.y;
            any = true;
        } else {
            minX = std::min(minX, el.bounds.min.x); maxX = std::max(maxX, el.bounds.max.x);
            minY = std::min(minY, el.bounds.min.y); maxY = std::max(maxY, el.bounds.max.y);
        }
    }

    const double spanX = std::max(1.0, maxX - minX);
    const double spanY = std::max(1.0, maxY - minY);
    const double availW = static_cast<double>(opt.canvasWidthPx) - opt.marginPx * 2.0;
    const double availH = static_cast<double>(opt.canvasHeightPx) - opt.marginPx * 2.0 - 80.0;
    const double scale = std::min(availW / spanX, availH / spanY);
    const double offsetX = opt.marginPx + (availW - spanX * scale) * 0.5;
    const double offsetY = opt.marginPx + (availH - spanY * scale) * 0.5;

    auto mapX = [&](double x) { return offsetX + (x - minX) * scale; };
    auto mapY = [&](double y) { return offsetY + (maxY - y) * scale; };

    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    WriteSvgHeader(out, opt, doc.ProjectName() + " — " + lvl->name + " RCP");

    // 0.6m x 1.2m acoustical ceiling tile (ACT) grid + troffer lights & HVAC diffusers
    for (const auto& el : doc.Elements()) {
        if (el.levelGlobalId != levelGlobalId || el.type != IfcElementType::Space) continue;
        const double sx0 = mapX(el.bounds.min.x);
        const double sx1 = mapX(el.bounds.max.x);
        const double sy0 = mapY(el.bounds.max.y);
        const double sy1 = mapY(el.bounds.min.y);
        out << "<rect x=\"" << sx0 << "\" y=\"" << sy0 << "\" width=\"" << (sx1 - sx0)
            << "\" height=\"" << (sy1 - sy0) << "\" fill=\"#f8fafc\" stroke=\"#94a3b8\" stroke-width=\"1.0\"/>\n";

        for (double gx = el.bounds.min.x + 1.2; gx < el.bounds.max.x - 0.1; gx += 1.2) {
            const double px = mapX(gx);
            out << "<line x1=\"" << px << "\" y1=\"" << sy0 << "\" x2=\"" << px << "\" y2=\"" << sy1
                << "\" stroke=\"#cbd5e1\" stroke-width=\"0.6\"/>\n";
        }
        for (double gy = el.bounds.min.y + 0.6; gy < el.bounds.max.y - 0.1; gy += 0.6) {
            const double py = mapY(gy);
            out << "<line x1=\"" << sx0 << "\" y1=\"" << py << "\" x2=\"" << sx1 << "\" y2=\"" << py
                << "\" stroke=\"#cbd5e1\" stroke-width=\"0.6\"/>\n";
        }

        // Auto-placed LED 2x4 troffer lights and square ceiling diffusers
        int cell = 0;
        for (double lx = el.bounds.min.x + 1.8; lx < el.bounds.max.x - 0.9; lx += 3.0) {
            for (double ly = el.bounds.min.y + 1.5; ly < el.bounds.max.y - 0.9; ly += 2.4) {
                const double cx = mapX(lx);
                const double cy = mapY(ly);
                if (cell % 2 == 0) {
                    const double rw = 1.2 * scale;
                    const double rh = 0.6 * scale;
                    out << "<rect x=\"" << (cx - rw * 0.5) << "\" y=\"" << (cy - rh * 0.5)
                        << "\" width=\"" << rw << "\" height=\"" << rh
                        << "\" fill=\"#fef9c3\" stroke=\"#ca8a04\" stroke-width=\"1.2\"/>\n";
                } else {
                    const double d = 0.55 * scale;
                    out << "<rect x=\"" << (cx - d * 0.5) << "\" y=\"" << (cy - d * 0.5)
                        << "\" width=\"" << d << "\" height=\"" << d
                        << "\" fill=\"#e0f2fe\" stroke=\"#0284c7\" stroke-width=\"1.2\"/>\n";
                    out << "<line x1=\"" << (cx - d * 0.5) << "\" y1=\"" << (cy - d * 0.5)
                        << "\" x2=\"" << (cx + d * 0.5) << "\" y2=\"" << (cy + d * 0.5)
                        << "\" stroke=\"#0284c7\" stroke-width=\"0.9\"/>\n";
                    out << "<line x1=\"" << (cx + d * 0.5) << "\" y1=\"" << (cy - d * 0.5)
                        << "\" x2=\"" << (cx - d * 0.5) << "\" y2=\"" << (cy + d * 0.5)
                        << "\" stroke=\"#0284c7\" stroke-width=\"0.9\"/>\n";
                }
                ++cell;
            }
        }
    }

    const bool hasRoom = std::any_of(doc.Elements().begin(), doc.Elements().end(), [&](const IfcElement& each) {
        return each.type == IfcElementType::Space && each.levelGlobalId == levelGlobalId;
    });
    if (!hasRoom) {
        out << "<text x=\"" << (opt.canvasWidthPx * 0.5) << "\" y=\"" << (opt.canvasHeightPx * 0.5)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"14\" fill=\"#334155\">No rooms on this level, so there are no lamps</text>\n";
    }

    // Walls & Columns cut outline
    for (const auto& el : doc.Elements()) {
        if (el.levelGlobalId != levelGlobalId) continue;
        if (el.type != IfcElementType::Wall && el.type != IfcElementType::Column) continue;
        const double x = mapX(el.bounds.min.x);
        const double y = mapY(el.bounds.max.y);
        const double w = std::max(2.0, el.bounds.SizeX() * scale);
        const double h = std::max(2.0, el.bounds.SizeY() * scale);
        out << "<rect x=\"" << x << "\" y=\"" << y << "\" width=\"" << w << "\" height=\"" << h
            << "\" fill=\"#334155\" stroke=\"#0f172a\" stroke-width=\"1.1\"/>\n";
    }

    WriteTitleBlock(out, opt, doc.ProjectName(), lvl->name + " Reflected Ceiling Plan", scale);
    out << "</svg>\n";
    return Result<std::string>::Success(out.str());
}

Result<bool> Drawing2DGenerator::WriteSvgFile(
    const std::string& svgContent,
    const std::filesystem::path& outputPath) {
    std::ofstream ofs(outputPath);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open SVG output file: " + PathText(outputPath));
    }
    ofs << svgContent;
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
