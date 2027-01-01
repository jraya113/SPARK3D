#include "drawing_svg.hpp"

#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <vector>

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

struct Look {
    std::string fill;
    std::string opacity;
    std::string line;
    std::string lineWidth;
};

template <typename Place>
void WritePart(std::ostringstream& out, const IfcElement& element, const std::vector<Loop>& loops, const Place& place, const Look& look) {
    if (loops.empty()) {
        return;
    }
    out << "<path id=\"" << EscapeXml(element.globalId) << "\" d=\"" << PathData(loops, place) << "\" fill=\"" << look.fill
        << "\" fill-opacity=\"" << look.opacity << "\" stroke=\"" << look.line << "\" stroke-width=\"" << look.lineWidth << "\"/>\n";
}

/// All parts but rooms, so that nearer ones cover those behind them. Doors and windows come after the wall they are in.
std::vector<const IfcElement*> BackToFront(const IfcDocument& doc, int axis, bool seenFromAbove) {
    std::vector<const IfcElement*> parts;
    for (const auto& el : doc.Elements()) {
        if (el.type != IfcElementType::Space) {
            parts.push_back(&el);
        }
    }
    const auto front = [&](const IfcElement* el) {
        const auto& box = el->bounds;
        return seenFromAbove ? (axis == 0 ? box.max.x : box.max.y) : -(axis == 0 ? box.min.x : box.min.y);
    };
    std::stable_sort(parts.begin(), parts.end(), [&](const IfcElement* a, const IfcElement* b) {
        const double fa = front(a);
        const double fb = front(b);
        return fa != fb ? fa < fb : a->hostGlobalId.empty() && !b->hostGlobalId.empty();
    });
    return parts;
}

} // namespace

namespace {

/// Draws a section through a building as SVG
class SectionDrawing {
public:
    SectionDrawing(const IfcDocument& doc, char cutAxis, double cutPositionMeters, const Drawing2DOptions& opt)
        : doc_(doc), cutAxis_(cutAxis), cutPositionMeters_(cutPositionMeters), opt_(opt) {}

    Result<std::string> Run();

private:
    void FindScale();
    double MapH(double h);
    double MapZ(double z);
    void DrawLevels();
    void DrawDimensions();
    void DrawElements();

    const IfcDocument& doc_;
    char cutAxis_;
    double cutPositionMeters_;
    const Drawing2DOptions& opt_;
    char axis_ = 0;
    double minH_ = 0.0;
    double maxH_ = 12.0;
    double minZ_ = -0.5;
    double maxZ_ = 8.0;
    double spanH_ = 0.0;
    double spanZ_ = 0.0;
    double scale_ = 0.0;
    double offsetX_ = 0.0;
    double offsetY_ = 0.0;
    std::set<std::string> clashIds_;
    std::ostringstream out_;
};

Result<std::string> SectionDrawing::Run() {
    FindScale();

    clashIds_ = ClashElementIds(doc_);
    out_ << std::fixed << std::setprecision(1);
    std::ostringstream secTitle;
    secTitle << std::fixed << std::setprecision(1) << "SECTION " << axis_ << " = " << cutPositionMeters_ << " m";
    WriteSvgHeader(out_, opt_, secTitle.str());
    if (opt_.showMaterialHatching) {
        WriteSectionHatchDefs(out_);
    }

    DrawLevels();

    DrawDimensions();

    DrawElements();

    WriteTitleBlock(out_, opt_, doc_.ProjectName(), std::string("Section ") + axis_, scale_);
    out_ << "</svg>\n";
    return Result<std::string>::Success(out_.str());
}

void SectionDrawing::FindScale() {
    axis_ = (cutAxis_ == 'x' || cutAxis_ == 'X') ? 'X' : 'Y';

    bool any = false;
    for (const auto& el : doc_.Elements()) {
        const double h0 = (axis_ == 'Y') ? el.bounds.min.x : el.bounds.min.y;
        const double h1 = (axis_ == 'Y') ? el.bounds.max.x : el.bounds.max.y;
        if (!any) {
            minH_ = h0;
            maxH_ = h1;
            minZ_ = el.bounds.min.z;
            maxZ_ = el.bounds.max.z;
            any = true;
        } else {
            minH_ = std::min(minH_, h0);
            maxH_ = std::max(maxH_, h1);
            minZ_ = std::min(minZ_, el.bounds.min.z);
            maxZ_ = std::max(maxZ_, el.bounds.max.z);
        }
    }

    const double leftPad = 150.0;
    spanH_ = std::max(1.0, maxH_ - minH_);
    spanZ_ = std::max(1.0, maxZ_ - minZ_);
    const double availW = static_cast<double>(opt_.canvasWidthPx) - opt_.marginPx - leftPad - 40.0;
    const double availH = static_cast<double>(opt_.canvasHeightPx) - opt_.marginPx * 2.0 - 80.0;
    scale_ = std::min(availW / spanH_, availH / spanZ_);
    offsetX_ = leftPad + (availW - spanH_ * scale_) * 0.5;
    offsetY_ = opt_.marginPx + (availH - spanZ_ * scale_) * 0.5;
}

double SectionDrawing::MapH(double h) {
    return offsetX_ + (h - minH_) * scale_;
}

double SectionDrawing::MapZ(double z) {
    return offsetY_ + (maxZ_ - z) * scale_;
}

void SectionDrawing::DrawLevels() {
    // Level datum lines & exterior vertical dimension string
    for (const auto& lvl : doc_.Levels()) {
        const double y = MapZ(lvl.elevationMeters);
        out_ << "<line x1=\"40\" y1=\"" << y << "\" x2=\"" << (opt_.canvasWidthPx - 40) << "\" y2=\"" << y
             << "\" stroke=\"#64748b\" stroke-width=\"1\" stroke-dasharray=\"10,4\"/>\n";
        out_ << "<text x=\"44\" y=\"" << (y - 6.0)
             << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#334155\">"
             << EscapeXml(lvl.name) << " (" << EscapeXml(Drawing2DGenerator::FormatLength(lvl.elevationMeters, opt_.units, 1)) << ")</text>\n";
    }

    // Structural grid bubbles along top of section
    if (opt_.showGridLines) {
        for (const auto& g : doc_.GridLines()) {
            const bool isVertToAxis = (axis_ == 'Y')
                                          ? (std::abs(g.start.x - g.end.x) < 0.05)
                                          : (std::abs(g.start.y - g.end.y) < 0.05);
            if (!isVertToAxis) continue;
            const double gx = MapH((axis_ == 'Y') ? g.start.x : g.start.y);
            const double gyTop = opt_.marginPx - 28.0;
            out_ << "<line x1=\"" << gx << "\" y1=\"" << (gyTop + 14.0) << "\" x2=\"" << gx
                 << "\" y2=\"" << (opt_.canvasHeightPx - opt_.marginPx - 36.0)
                 << "\" stroke=\"#94a3b8\" stroke-width=\"0.9\" stroke-dasharray=\"6,4\"/>\n";
            out_ << "<circle cx=\"" << gx << "\" cy=\"" << gyTop
                 << "\" r=\"13\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.4\"/>\n";
            out_ << "<text x=\"" << gx << "\" y=\"" << (gyTop + 4.0)
                 << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">"
                 << EscapeXml(g.label) << "</text>\n";
        }
    }
}

void SectionDrawing::DrawDimensions() {
    // Bay chain + overall horizontal & vertical dimension strings
    if (opt_.showDimensions) {
        const double dimY = opt_.canvasHeightPx - opt_.marginPx - 18.0;
        const double hx0 = MapH(minH_);
        const double hx1 = MapH(maxH_);
        if (opt_.showChainDimensions) {
            std::vector<double> gridStations;
            for (const auto& g : doc_.GridLines()) {
                const bool isVertToAxis = (axis_ == 'Y')
                                              ? (std::abs(g.start.x - g.end.x) < 0.05)
                                              : (std::abs(g.start.y - g.end.y) < 0.05);
                if (isVertToAxis) {
                    gridStations.push_back((axis_ == 'Y') ? g.start.x : g.start.y);
                }
            }
            const auto uq = DedupeSorted(std::move(gridStations));
            if (uq.size() >= 2) {
                const double cy = dimY - 22.0;
                for (std::size_t i = 0; i + 1 < uq.size(); ++i) {
                    const double px0 = MapH(uq[i]);
                    const double px1 = MapH(uq[i + 1]);
                    out_ << "<line x1=\"" << px0 << "\" y1=\"" << cy << "\" x2=\"" << px1 << "\" y2=\"" << cy
                         << "\" stroke=\"#334155\" stroke-width=\"0.9\"/>\n";
                    out_ << "<text x=\"" << ((px0 + px1) * 0.5) << "\" y=\"" << (cy - 3.5)
                         << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#334155\">"
                         << EscapeXml(Drawing2DGenerator::FormatLength(uq[i + 1] - uq[i], opt_.units, 1)) << "</text>\n";
                }
            }
        }
        out_ << "<line x1=\"" << hx0 << "\" y1=\"" << dimY << "\" x2=\"" << hx1 << "\" y2=\"" << dimY
             << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out_ << "<text x=\"" << ((hx0 + hx1) * 0.5) << "\" y=\"" << (dimY - 4.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#0f172a\">"
             << EscapeXml(Drawing2DGenerator::FormatLength(spanH_, opt_.units, 1)) << "</text>\n";
        const double dimX = opt_.canvasWidthPx - 58.0;
        const double zy0 = MapZ(minZ_);
        const double zy1 = MapZ(maxZ_);
        out_ << "<line x1=\"" << dimX << "\" y1=\"" << zy0 << "\" x2=\"" << dimX << "\" y2=\"" << zy1
             << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out_ << "<text x=\"" << (dimX - 6.0) << "\" y=\"" << ((zy0 + zy1) * 0.5)
             << "\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"10\" fill=\"#0f172a\">"
             << EscapeXml(Drawing2DGenerator::FormatLength(spanZ_, opt_.units, 1)) << "</text>\n";
    }
}

void SectionDrawing::DrawElements() {
    // What lies behind the cut, from the back to the front, then what is cut
    const int across = axis_ == 'Y' ? 1 : 0;
    const auto onSheet = [&](const Point2& p) { return Point2{MapH(p.x), MapZ(p.y)}; };
    for (const auto* el : BackToFront(doc_, across, axis_ == 'X')) {
        const double low = axis_ == 'Y' ? el->bounds.min.y : el->bounds.min.x;
        const double high = axis_ == 'Y' ? el->bounds.max.y : el->bounds.max.x;
        if (axis_ == 'Y' ? low >= cutPositionMeters_ : high <= cutPositionMeters_) {
            WritePart(out_, *el, SeenFrom(ShapeOf(*el), across, axis_ == 'X'), onSheet, {"#f1f5f9", "1.0", "#94a3b8", "0.7"});
        }
    }
    for (const bool hosted : {false, true}) {
        for (const auto& el : doc_.Elements()) {
            const auto loops = el.type == IfcElementType::Space || el.hostGlobalId.empty() == hosted
                                   ? std::vector<Loop>{}
                                   : SectionOf(ShapeOf(el), across, cutPositionMeters_);
            if (loops.empty()) {
                continue;
            }
            const bool isClash = opt_.showClashes && clashIds_.contains(el.globalId);
            const std::string fill = isClash                               ? "#fca5a5"
                                     : el.discipline == IfcDiscipline::MEP ? "#7dd3fc"
                                     : opt_.showMaterialHatching           ? std::string("url(#") + MaterialHatchPatternId(el.materialName) + ")"
                                                                           : "#475569";
            WritePart(out_, el, loops, onSheet, {fill, "1.0", isClash ? "#b91c1c" : "#0f172a", "1.4"});
        }
    }
}

} // namespace

Result<std::string> Drawing2DGenerator::GenerateSectionSvg(
    const IfcDocument& doc,
    char cutAxis,
    double cutPositionMeters,
    const Drawing2DOptions& opt) {
    return SectionDrawing(doc, cutAxis, cutPositionMeters, opt).Run();
}

namespace {

/// Draws a side of a building as SVG
class ElevationDrawing {
public:
    ElevationDrawing(const IfcDocument& doc, ElevationDirection direction, const Drawing2DOptions& opt)
        : doc_(doc), direction_(direction), opt_(opt) {}

    Result<std::string> Run();

private:
    void FindExtent();
    double MapH(double v);
    double MapZ(double z);
    void DrawElements();
    void DrawGridAndSizes();

    const IfcDocument& doc_;
    ElevationDirection direction_;
    const Drawing2DOptions& opt_;
    double minH_ = 0.0;
    double maxH_ = 0.0;
    double minZ_ = 0.0;
    double maxZ_ = 4.0;
    double spanH_ = 0.0;
    double scale_ = 0.0;
    bool flipH_ = false;
    std::ostringstream out_;
    double gradeY_ = 0.0;
};

Result<std::string> ElevationDrawing::Run() {
    if (doc_.Elements().empty()) {
        return Result<std::string>::Failure("Cannot generate elevation: document has no elements.");
    }

    const char* dirName = "South";
    switch (direction_) {
    case ElevationDirection::North: dirName = "North"; break;
    case ElevationDirection::South: dirName = "South"; break;
    case ElevationDirection::East:  dirName = "East";  break;
    case ElevationDirection::West:  dirName = "West";  break;
    }

    FindExtent();

    flipH_ = (direction_ == ElevationDirection::North || direction_ == ElevationDirection::West);

    out_ << std::fixed << std::setprecision(1);
    WriteSvgHeader(out_, opt_, doc_.ProjectName() + " — " + dirName + " Elevation");

    DrawElements();

    DrawGridAndSizes();

    WriteTitleBlock(out_, opt_, doc_.ProjectName(), std::string(dirName) + " Elevation", scale_);
    out_ << "</svg>\n";
    return Result<std::string>::Success(out_.str());
}

void ElevationDrawing::FindExtent() {
    minH_ = std::numeric_limits<double>::max();
    maxH_ = std::numeric_limits<double>::lowest();
    for (const auto& el : doc_.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const bool alongX = (direction_ == ElevationDirection::South || direction_ == ElevationDirection::North);
        minH_ = std::min(minH_, alongX ? el.bounds.min.x : el.bounds.min.y);
        maxH_ = std::max(maxH_, alongX ? el.bounds.max.x : el.bounds.max.y);
        minZ_ = std::min(minZ_, el.bounds.min.z);
        maxZ_ = std::max(maxZ_, el.bounds.max.z);
    }
    for (const auto& lvl : doc_.Levels()) {
        minZ_ = std::min(minZ_, lvl.elevationMeters);
        maxZ_ = std::max(maxZ_, lvl.elevationMeters);
    }
    minH_ -= 1.0;
    maxH_ += 1.0;
    maxZ_ += 1.0;

    spanH_ = std::max(1.0, maxH_ - minH_);
    const double spanZ = std::max(1.0, maxZ_ - minZ_);
    const double drawW = opt_.canvasWidthPx - 2.0 * opt_.marginPx - 60.0;
    const double drawH = opt_.canvasHeightPx - 2.0 * opt_.marginPx - 90.0;
    scale_ = std::min(drawW / spanH_, drawH / spanZ);
}

double ElevationDrawing::MapH(double v) {
    const double u = flipH_ ? (maxH_ - v) : (v - minH_);
    return opt_.marginPx + 60.0 + u * scale_;
}

double ElevationDrawing::MapZ(double z) {
    return opt_.marginPx + 30.0 + (maxZ_ - z) * scale_;
}

void ElevationDrawing::DrawElements() {
    // Level datum lines & elevation tags
    for (const auto& lvl : doc_.Levels()) {
        const double zy = MapZ(lvl.elevationMeters);
        out_ << "<line x1=\"40\" y1=\"" << zy << "\" x2=\"" << (opt_.canvasWidthPx - 40)
             << "\" y2=\"" << zy << "\" stroke=\"#94a3b8\" stroke-dasharray=\"8,5\" stroke-width=\"1\"/>\n";
        out_ << "<text x=\"44\" y=\"" << (zy - 4)
             << "\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#334155\">"
             << EscapeXml(lvl.name) << " (" << EscapeXml(Drawing2DGenerator::FormatLength(lvl.elevationMeters, opt_.units, 1)) << ")</text>\n";
    }

    // Ground grade line
    gradeY_ = MapZ(0.0);
    out_ << "<line x1=\"" << MapH(minH_) << "\" y1=\"" << gradeY_
         << "\" x2=\"" << MapH(maxH_) << "\" y2=\"" << gradeY_
         << "\" stroke=\"#0f172a\" stroke-width=\"2.5\"/>\n";

    const int across = direction_ == ElevationDirection::South || direction_ == ElevationDirection::North ? 1 : 0;
    const bool fromAbove = direction_ == ElevationDirection::North || direction_ == ElevationDirection::East;
    const auto onSheet = [&](const Point2& p) { return Point2{MapH(p.x), MapZ(p.y)}; };
    for (const auto* el : BackToFront(doc_, across, fromAbove)) {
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
        case IfcElementType::Stair:
        case IfcElementType::Ramp:    fill = "#cbd5e1"; break;
        case IfcElementType::Railing: fill = "#475569"; break;
        case IfcElementType::Ceiling: fill = "#e2e8f0"; break;
        case IfcElementType::CurtainWall: fill = "#7dd3fc"; opacity = "0.72"; break;
        default: break;
        }
        WritePart(out_, *el, SeenFrom(ShapeOf(*el), across, fromAbove), onSheet, {fill, opacity, "#0f172a", "1.0"});
    }
}

void ElevationDrawing::DrawGridAndSizes() {
    // Structural grid bubbles & overall dimension strings on Elevation
    if (opt_.showGridLines) {
        const bool alongX = (direction_ == ElevationDirection::South || direction_ == ElevationDirection::North);
        for (const auto& g : doc_.GridLines()) {
            const bool relevant = alongX
                ? (std::abs(g.start.x - g.end.x) < 0.05)
                : (std::abs(g.start.y - g.end.y) < 0.05);
            if (!relevant) continue;
            const double gx = MapH(alongX ? g.start.x : g.start.y);
            const double gyTop = opt_.marginPx - 14.0;
            out_ << "<line x1=\"" << gx << "\" y1=\"" << (gyTop + 13.0) << "\" x2=\"" << gx
                 << "\" y2=\"" << gradeY_
                 << "\" stroke=\"#cbd5e1\" stroke-width=\"0.9\" stroke-dasharray=\"5,4\"/>\n";
            out_ << "<circle cx=\"" << gx << "\" cy=\"" << gyTop
                 << "\" r=\"12\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.4\"/>\n";
            out_ << "<text x=\"" << gx << "\" y=\"" << (gyTop + 4.0)
                 << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">"
                 << EscapeXml(g.label) << "</text>\n";
        }
    }
    if (opt_.showDimensions) {
        const double dimY = std::max(gradeY_, MapZ(minZ_)) + 14.0;
        const double xA = std::min(MapH(minH_ + 1.0), MapH(maxH_ - 1.0));
        const double xB = std::max(MapH(minH_ + 1.0), MapH(maxH_ - 1.0));
        out_ << "<line x1=\"" << xA << "\" y1=\"" << dimY << "\" x2=\"" << xB << "\" y2=\"" << dimY
             << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out_ << "<text x=\"" << ((xA + xB) * 0.5) << "\" y=\"" << (dimY + 14.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" fill=\"#0f172a\">"
             << EscapeXml(Drawing2DGenerator::FormatLength(std::max(0.0, spanH_ - 2.0), opt_.units, 1)) << "</text>\n";
    }
}

} // namespace

Result<std::string> Drawing2DGenerator::GenerateElevationSvg(
    const IfcDocument& doc,
    ElevationDirection direction,
    const Drawing2DOptions& opt) {
    return ElevationDrawing(doc, direction, opt).Run();
}

namespace {

/// Draws the ceiling of a level as SVG
class CeilingDrawing {
public:
    CeilingDrawing(const IfcDocument& doc, const std::string& levelGlobalId, const Drawing2DOptions& opt)
        : doc_(doc), levelGlobalId_(levelGlobalId), opt_(opt) {}

    Result<std::string> Run();

private:
    void FindScale();
    double MapX(double x);
    double MapY(double y);
    void DrawRoom(const IfcElement& el);

    const IfcDocument& doc_;
    const std::string& levelGlobalId_;
    const Drawing2DOptions& opt_;
    double minX_ = 0.0;
    double maxY_ = 12.0;
    double scale_ = 0.0;
    double offsetX_ = 0.0;
    double offsetY_ = 0.0;
    std::ostringstream out_;
};

Result<std::string> CeilingDrawing::Run() {
    const auto lvl = doc_.FindLevel(levelGlobalId_);
    if (!lvl) {
        return Result<std::string>::Failure("Level not found for RCP: " + levelGlobalId_);
    }

    FindScale();

    out_ << std::fixed << std::setprecision(1);
    WriteSvgHeader(out_, opt_, doc_.ProjectName() + " — " + lvl->name + " RCP");

    // 0.6m x 1.2m acoustical ceiling tile (ACT) grid + troffer lights & HVAC diffusers
    for (const auto& el : doc_.Elements()) {
        DrawRoom(el);
    }

    const bool hasRoom = std::any_of(doc_.Elements().begin(), doc_.Elements().end(), [&](const IfcElement& each) {
        return each.type == IfcElementType::Space && each.levelGlobalId == levelGlobalId_;
    });
    if (!hasRoom) {
        out_
            << "<text x=\"" << (opt_.canvasWidthPx * 0.5) << "\" y=\"" << (opt_.canvasHeightPx * 0.5)
            << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"14\" fill=\"#334155\">No rooms on this level, so there are no lamps</text>\n";
    }

    // Walls & Columns cut outline
    for (const auto& el : doc_.Elements()) {
        if (el.levelGlobalId != levelGlobalId_) continue;
        if (el.type != IfcElementType::Wall && el.type != IfcElementType::Column) continue;
        out_ << "<path d=\"" << PathData(PlanOutline(el, lvl->elevationMeters + 1.2), [&](const Point2& p) { return Point2{MapX(p.x), MapY(p.y)}; })
             << "\" fill=\"#334155\" stroke=\"#0f172a\" stroke-width=\"1.1\"/>\n";
    }

    WriteTitleBlock(out_, opt_, doc_.ProjectName(), lvl->name + " Reflected Ceiling Plan", scale_);
    out_ << "</svg>\n";
    return Result<std::string>::Success(out_.str());
}

void CeilingDrawing::FindScale() {
    double maxX = 16.0;
    double minY = 0.0;
    bool any = false;
    for (const auto& el : doc_.Elements()) {
        if (el.levelGlobalId != levelGlobalId_) continue;
        if (!any) {
            minX_ = el.bounds.min.x;
            maxX = el.bounds.max.x;
            minY = el.bounds.min.y;
            maxY_ = el.bounds.max.y;
            any = true;
        } else {
            minX_ = std::min(minX_, el.bounds.min.x);
            maxX = std::max(maxX, el.bounds.max.x);
            minY = std::min(minY, el.bounds.min.y);
            maxY_ = std::max(maxY_, el.bounds.max.y);
        }
    }

    const double spanX = std::max(1.0, maxX - minX_);
    const double spanY = std::max(1.0, maxY_ - minY);
    const double availW = static_cast<double>(opt_.canvasWidthPx) - opt_.marginPx * 2.0;
    const double availH = static_cast<double>(opt_.canvasHeightPx) - opt_.marginPx * 2.0 - 80.0;
    scale_ = std::min(availW / spanX, availH / spanY);
    offsetX_ = opt_.marginPx + (availW - spanX * scale_) * 0.5;
    offsetY_ = opt_.marginPx + (availH - spanY * scale_) * 0.5;
}

double CeilingDrawing::MapX(double x) {
    return offsetX_ + (x - minX_) * scale_;
}

double CeilingDrawing::MapY(double y) {
    return offsetY_ + (maxY_ - y) * scale_;
}

void CeilingDrawing::DrawRoom(const IfcElement& el) {
    if (el.levelGlobalId != levelGlobalId_ || el.type != IfcElementType::Space) return;
    const double sx0 = MapX(el.bounds.min.x);
    const double sx1 = MapX(el.bounds.max.x);
    const double sy0 = MapY(el.bounds.max.y);
    const double sy1 = MapY(el.bounds.min.y);
    out_ << "<rect x=\"" << sx0 << "\" y=\"" << sy0 << "\" width=\"" << (sx1 - sx0)
         << "\" height=\"" << (sy1 - sy0) << "\" fill=\"#f8fafc\" stroke=\"#94a3b8\" stroke-width=\"1.0\"/>\n";

    for (double gx = el.bounds.min.x + 1.2; gx < el.bounds.max.x - 0.1; gx += 1.2) {
        const double px = MapX(gx);
        out_ << "<line x1=\"" << px << "\" y1=\"" << sy0 << "\" x2=\"" << px << "\" y2=\"" << sy1
             << "\" stroke=\"#cbd5e1\" stroke-width=\"0.6\"/>\n";
    }
    for (double gy = el.bounds.min.y + 0.6; gy < el.bounds.max.y - 0.1; gy += 0.6) {
        const double py = MapY(gy);
        out_ << "<line x1=\"" << sx0 << "\" y1=\"" << py << "\" x2=\"" << sx1 << "\" y2=\"" << py
             << "\" stroke=\"#cbd5e1\" stroke-width=\"0.6\"/>\n";
    }

    // Auto-placed LED 2x4 troffer lights and square ceiling diffusers
    int cell = 0;
    for (double lx = el.bounds.min.x + 1.8; lx < el.bounds.max.x - 0.9; lx += 3.0) {
        for (double ly = el.bounds.min.y + 1.5; ly < el.bounds.max.y - 0.9; ly += 2.4) {
            const double cx = MapX(lx);
            const double cy = MapY(ly);
            if (cell % 2 == 0) {
                const double rw = 1.2 * scale_;
                const double rh = 0.6 * scale_;
                out_ << "<rect x=\"" << (cx - rw * 0.5) << "\" y=\"" << (cy - rh * 0.5)
                     << "\" width=\"" << rw << "\" height=\"" << rh
                     << "\" fill=\"#fef9c3\" stroke=\"#ca8a04\" stroke-width=\"1.2\"/>\n";
            } else {
                const double d = 0.55 * scale_;
                out_ << "<rect x=\"" << (cx - d * 0.5) << "\" y=\"" << (cy - d * 0.5)
                     << "\" width=\"" << d << "\" height=\"" << d
                     << "\" fill=\"#e0f2fe\" stroke=\"#0284c7\" stroke-width=\"1.2\"/>\n";
                out_ << "<line x1=\"" << (cx - d * 0.5) << "\" y1=\"" << (cy - d * 0.5)
                     << "\" x2=\"" << (cx + d * 0.5) << "\" y2=\"" << (cy + d * 0.5)
                     << "\" stroke=\"#0284c7\" stroke-width=\"0.9\"/>\n";
                out_ << "<line x1=\"" << (cx + d * 0.5) << "\" y1=\"" << (cy - d * 0.5)
                     << "\" x2=\"" << (cx - d * 0.5) << "\" y2=\"" << (cy + d * 0.5)
                     << "\" stroke=\"#0284c7\" stroke-width=\"0.9\"/>\n";
            }
            ++cell;
        }
    }
}

} // namespace

Result<std::string> Drawing2DGenerator::GenerateRcpSvg(
    const IfcDocument& doc,
    const std::string& levelGlobalId,
    const Drawing2DOptions& opt) {
    return CeilingDrawing(doc, levelGlobalId, opt).Run();
}

} // namespace spark3d::bim
