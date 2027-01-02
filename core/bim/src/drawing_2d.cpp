#include "drawing_svg.hpp"

#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <vector>

namespace spark3d::bim {

namespace {

constexpr double kPlanCutM = 1.2; // Above the floor, as usual for plans of buildings

std::size_t LettersOf(std::string_view text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
}

/// The name without the number of the part, as BimAuthoring::AddMepRun gives it
std::string RunName(const std::string& name) {
    return name.substr(0, name.find(", part "));
}

int GcdInt(int a, int b) {
    while (b != 0) {
        const int t = a % b;
        a = b;
        b = t;
    }
    return a == 0 ? 1 : a;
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

namespace {

/// Draws the floor plan of one level as SVG
class FloorPlan {
public:
    FloorPlan(const IfcDocument& doc, const std::string& levelGlobalId, const Drawing2DOptions& opt)
        : doc_(doc), levelGlobalId_(levelGlobalId), opt_(opt) {}

    Result<std::string> Run();

private:
    struct Label {
        std::string text; // Ready for the file
        std::size_t letters = 0;
        double x = 0.0;
        double y = 0.0;
        const char* color = "";
    };

    // Solid architectural / structural / MEP elements
    struct PendingTag {
        TagBox box;
        bool isDoor = true;
    };

    void FindExtent();
    double MapX(double x);
    double MapY(double y);
    void DrawGridLines();
    void NameRooms();
    Point2 OnSheet(const Point2& p);
    void DrawElements();
    static bool ChooseLook(bool isClash, std::string& fill, std::string& stroke, const IfcElement& el, std::string& dash);
    void DrawOpening(const IfcElement& el, double w, double x, double y, double h);
    void DrawTags();
    void DrawRevisionClouds();
    void DrawDimensions();
    void DrawLevelMarks();
    void DrawLegends();

    const IfcDocument& doc_;
    const std::string& levelGlobalId_;
    const Drawing2DOptions& opt_;
    std::optional<IfcLevel> lvl_;
    double minX_ = 0.0;
    double minY_ = 0.0;
    double maxX_ = 12.0;
    double maxY_ = 12.0;
    bool any_ = false;
    double spanX_ = 0.0;
    double scale_ = 0.0;
    double offsetX_ = 0.0;
    double offsetY_ = 0.0;
    std::set<std::string> clashIds_;
    std::ostringstream out_;
    std::ostringstream bubbles_;
    std::vector<Label> labels_;
    std::size_t rooms_ = 0;
    std::set<std::string> revisionIds_;
    double cutHeight_ = 0.0;
    std::vector<PendingTag> pendingTags_;
    std::vector<std::tuple<double, double, double, double>> revCloudBoxes_;
    int doorTag_ = 0;
    int winTag_ = 0;
};

Result<std::string> FloorPlan::Run() {
    lvl_ = doc_.FindLevel(levelGlobalId_);
    if (!lvl_) {
        return Result<std::string>::Failure("Level not found: " + levelGlobalId_);
    }

    FindExtent();

    spanX_ = std::max(1.0, maxX_ - minX_);
    const double spanY = std::max(1.0, maxY_ - minY_);
    const double availW = static_cast<double>(opt_.canvasWidthPx) - opt_.marginPx * 2.0;
    const double availH = static_cast<double>(opt_.canvasHeightPx) - opt_.marginPx * 2.0 - 80.0;
    scale_ = std::min(availW / spanX_, availH / spanY);
    offsetX_ = (static_cast<double>(opt_.canvasWidthPx) - spanX_ * scale_) * 0.5;
    offsetY_ = opt_.marginPx + (availH - spanY * scale_) * 0.5;

    clashIds_ = ClashElementIds(doc_);
    out_ << std::fixed << std::setprecision(2);
    WriteSvgHeader(out_, opt_, "FLOOR PLAN — " + lvl_->name);

    // Gridlines with circular bubbles, which go on top of everything else
    bubbles_ << std::fixed << std::setprecision(2);
    DrawGridLines();

    NameRooms();

    cutHeight_ = lvl_->elevationMeters + kPlanCutM;

    DrawElements();

    DrawTags();

    DrawRevisionClouds();

    DrawDimensions();

    DrawLevelMarks();

    out_ << bubbles_.str();

    DrawLegends();

    WriteTitleBlock(out_, opt_, doc_.ProjectName(), lvl_->name + " Plan", scale_);
    out_ << "</svg>\n";
    return Result<std::string>::Success(out_.str());
}

void FloorPlan::FindExtent() {
    for (const auto& el : doc_.Elements()) {
        if (!any_) {
            minX_ = el.bounds.min.x;
            minY_ = el.bounds.min.y;
            maxX_ = el.bounds.max.x;
            maxY_ = el.bounds.max.y;
            any_ = true;
        } else {
            minX_ = std::min(minX_, el.bounds.min.x);
            minY_ = std::min(minY_, el.bounds.min.y);
            maxX_ = std::max(maxX_, el.bounds.max.x);
            maxY_ = std::max(maxY_, el.bounds.max.y);
        }
    }
}

double FloorPlan::MapX(double x) {
    return offsetX_ + (x - minX_) * scale_;
}

double FloorPlan::MapY(double y) {
    return offsetY_ + (maxY_ - y) * scale_;
}

void FloorPlan::DrawGridLines() {
    if (opt_.showGridLines) {
        out_ << "<g id=\"grid-lines\">\n";
        for (const auto& g : doc_.GridLines()) {
            double x1 = MapX(g.start.x);
            double y1 = MapY(g.start.y);
            double x2 = MapX(g.end.x);
            double y2 = MapY(g.end.y);
            // The letter goes above or to the right of the building, whose parts would cover it.
            constexpr double kOut = 15.0;
            if (std::abs(x1 - x2) < 1.0) {
                y2 = std::max(y1, y2);
                y1 = std::min({y1, MapY(g.end.y), MapY(maxY_)}) - kOut;
            } else if (std::abs(y1 - y2) < 1.0) {
                x2 = std::min(x1, x2);
                x1 = std::max({x1, MapX(g.end.x), MapX(maxX_)}) + kOut;
            }
            out_ << "<line x1=\"" << x1 << "\" y1=\"" << y1 << "\" x2=\"" << x2 << "\" y2=\"" << y2
                 << "\" stroke=\"#94a3b8\" stroke-width=\"1\" stroke-dasharray=\"6,4\"/>\n";
            bubbles_ << "<circle cx=\"" << x1 << "\" cy=\"" << y1
                     << "\" r=\"13\" fill=\"#ffffff\" stroke=\"#334155\" stroke-width=\"1.2\"/>\n";
            bubbles_ << "<text x=\"" << x1 << "\" y=\"" << (y1 + 4.0)
                     << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"11\" font-weight=\"bold\" fill=\"#0f172a\">"
                     << EscapeXml(g.label) << "</text>\n";
        }
        out_ << "</g>\n";
    }
}

void FloorPlan::NameRooms() {
    // Room spaces first (subtle background fill)
    for (const auto& el : doc_.Elements()) {
        if (el.levelGlobalId != levelGlobalId_ || el.type != IfcElementType::Space) continue;
        const double x = MapX(el.bounds.min.x);
        const double y = MapY(el.bounds.max.y);
        const double w = el.bounds.SizeX() * scale_;
        const double h = el.bounds.SizeY() * scale_;
        const double area = FootprintArea(el);
        out_ << "<path d=\"" << PathData(PlanOutline(el, lvl_->elevationMeters + kPlanCutM), [&](const Point2& p) {
            return Point2{MapX(p.x), MapY(p.y)};
        }) << "\" fill=\"#f1f5f9\" fill-opacity=\"0.65\" stroke=\"#cbd5e1\" stroke-width=\"1\"/>\n";
        labels_.push_back({EscapeXml(el.name) + " (" + Drawing2DGenerator::FormatArea(area, opt_.units) + ")",
                           LettersOf(el.name) + 11, x + w * 0.5, y + h * 0.5, "#334155"});
    }
    rooms_ = labels_.size();
    // One name for all parts of a duct that was led around something, at its longest part
    std::map<std::string, const IfcElement*> runs;
    for (const auto& el : doc_.Elements()) {
        if (el.levelGlobalId == levelGlobalId_ && (el.type == IfcElementType::Duct || el.type == IfcElementType::Pipe)) {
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
        labels_.push_back({EscapeXml(text), LettersOf(text), MapX(middle.x), MapY(middle.y), "#0c4a6e"});
    }

    if (opt_.revisionDiff != nullptr) {
        for (const auto& entry : opt_.revisionDiff->entries) {
            if (entry.kind == DiffKind::Added || entry.kind == DiffKind::Modified) {
                revisionIds_.insert(entry.globalId);
            }
        }
    }
}

Point2 FloorPlan::OnSheet(const Point2& p) {
    return Point2{MapX(p.x), MapY(p.y)};
}

void FloorPlan::DrawElements() {
    for (const auto& el : doc_.Elements()) {
        if (el.type == IfcElementType::Space) continue;
        const bool isColumnSpanning = (el.type == IfcElementType::Column &&
                                       el.bounds.min.z <= lvl_->elevationMeters + 0.1 &&
                                       el.bounds.max.z >= lvl_->elevationMeters + 0.1);
        if (el.levelGlobalId != levelGlobalId_ && !isColumnSpanning) continue;

        const double x = MapX(el.bounds.min.x);
        const double y = MapY(el.bounds.max.y);
        const double w = std::max(2.0, el.bounds.SizeX() * scale_);
        const double h = std::max(2.0, el.bounds.SizeY() * scale_);
        const bool isClash = opt_.showClashes && clashIds_.contains(el.globalId);

        std::string fill = "#cbd5e1";
        std::string stroke = "#0f172a";
        std::string dash;
        if (!ChooseLook(isClash, fill, stroke, el, dash)) {
            continue;
        }

        if (IsPlainBox(el)) {
            out_ << "<rect id=\"" << EscapeXml(el.globalId) << "\" x=\"" << x << "\" y=\"" << y << "\" width=\"" << w << "\" height=\"" << h;
        } else {
            out_ << "<path id=\"" << EscapeXml(el.globalId) << "\" d=\""
                 << PathData(PlanOutline(el, cutHeight_), [this](const Point2& p) { return OnSheet(p); });
        }
        out_ << "\" fill=\"" << fill << "\" stroke=\"" << stroke << "\" stroke-width=\"1.4\"" << dash << "/>\n";

        if (el.discipline == IfcDiscipline::MEP && el.properties.contains("FixtureKind")) {
            out_ << "<circle cx=\"" << (x + w * 0.5) << "\" cy=\"" << (y + h * 0.5)
                 << "\" r=\"5\" fill=\"#0284c7\" stroke=\"#ffffff\" stroke-width=\"1\"/>\n";
        }

        DrawOpening(el, w, x, y, h);

        if (revisionIds_.contains(el.globalId)) {
            revCloudBoxes_.emplace_back(x, y, w, h);
        }
    }
}

bool FloorPlan::ChooseLook(bool isClash, std::string& fill, std::string& stroke, const IfcElement& el, std::string& dash) {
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
        return false;
    }
    return true;
}

void FloorPlan::DrawOpening(const IfcElement& el, double w, double x, double y, double h) {
    // Revit-style Door (D#) & Window (W#) annotation tag bubbles (deferred for collision avoidance)
    if (el.type == IfcElementType::Door || el.type == IfcElementType::Window) {
        if (el.type == IfcElementType::Door) {
            ++doorTag_;
            const std::string tag = "D" + std::to_string(doorTag_);
            // Architectural 90-degree door swing leaf + dashed arc
            const double rSwing = std::max(8.0, std::min(w, 28.0));
            out_ << "<line x1=\"" << x << "\" y1=\"" << y << "\" x2=\"" << x << "\" y2=\"" << (y - rSwing)
                 << "\" stroke=\"#b45309\" stroke-width=\"1.2\"/>\n";
            out_ << "<path d=\"M " << x << " " << (y - rSwing) << " A " << rSwing << " " << rSwing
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
            pendingTags_.push_back({tb, true});
        } else {
            ++winTag_;
            const std::string tag = "W" + std::to_string(winTag_);
            TagBox tb;
            tb.id = tag;
            tb.anchorX = x + w * 0.5;
            tb.anchorY = y;
            tb.x = tb.anchorX;
            tb.y = tb.anchorY - 14.0;
            tb.width = 24.0;
            tb.height = 22.0;
            pendingTags_.push_back({tb, false});
        }
    }
}

void FloorPlan::DrawTags() {
    // Run deterministic AABB collision-avoidance pass over Door/Window tags and names
    if (!pendingTags_.empty() || !labels_.empty()) {
        constexpr double kLabelFont = 11.0;
        // Names of rooms go above the line of the section, and those of ducts below it.
        const double cutLine = MapY(MiddleCut(doc_, 'Y'));
        for (std::size_t i = 0; i < labels_.size() && opt_.showGridLines; ++i) {
            if (std::abs(labels_[i].y - cutLine) < kLabelFont) {
                labels_[i].y = cutLine + (i < rooms_ ? -kLabelFont : kLabelFont);
            }
        }
        std::vector<TagBox> boxes;
        boxes.reserve(pendingTags_.size() + labels_.size());
        for (const auto& pt : pendingTags_) boxes.push_back(pt.box);
        for (const auto& label : labels_) {
            boxes.push_back({label.text, label.x, label.y, 0.6 * kLabelFont * static_cast<double>(label.letters), kLabelFont + 3.0, label.x, label.y});
        }
        Drawing2DGenerator::ResolveTagCollisions(boxes, 60, 4.0);
        for (std::size_t i = 0; i < labels_.size(); ++i) {
            const auto& b = boxes[pendingTags_.size() + i];
            if (std::hypot(b.x - b.anchorX, b.y - b.anchorY) > b.height) {
                out_ << "<line x1=\"" << b.anchorX << "\" y1=\"" << b.anchorY << "\" x2=\"" << b.x << "\" y2=\"" << b.y
                     << "\" stroke=\"#64748b\" stroke-width=\"0.8\" stroke-dasharray=\"2,2\"/>\n";
            }
        }
        for (std::size_t i = 0; i < labels_.size(); ++i) {
            const auto& b = boxes[pendingTags_.size() + i];
            out_ << "<rect x=\"" << (b.x - b.width * 0.5) << "\" y=\"" << (b.y - b.height * 0.5) << "\" width=\"" << b.width
                 << "\" height=\"" << b.height << "\" fill=\"#ffffff\" fill-opacity=\"0.85\"/>\n";
            out_ << "<text x=\"" << b.x << "\" y=\"" << (b.y + 4.0)
                 << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"" << kLabelFont
                 << "\" font-weight=\"bold\" fill=\"" << labels_[i].color << "\">" << labels_[i].text << "</text>\n";
        }
        out_ << "<g id=\"annotation-tags\">\n";
        for (std::size_t i = 0; i < pendingTags_.size(); ++i) {
            const auto& b = boxes[i];
            const double dist = std::hypot(b.x - b.anchorX, b.y - b.anchorY);
            if (dist > 22.0) {
                out_ << "<line x1=\"" << b.anchorX << "\" y1=\"" << b.anchorY
                     << "\" x2=\"" << b.x << "\" y2=\"" << b.y
                     << "\" stroke=\"#64748b\" stroke-width=\"0.8\" stroke-dasharray=\"2,2\"/>\n";
            }
            if (pendingTags_[i].isDoor) {
                out_ << "<circle cx=\"" << b.x << "\" cy=\"" << b.y
                     << "\" r=\"9\" fill=\"#fef3c7\" stroke=\"#b45309\" stroke-width=\"1.2\"/>\n";
                out_ << "<text x=\"" << b.x << "\" y=\"" << (b.y + 3.5)
                     << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9\" font-weight=\"bold\" fill=\"#78350f\">"
                     << EscapeXml(b.id) << "</text>\n";
            } else {
                out_ << "<polygon points=\"" << b.x << "," << (b.y - 10.0) << " "
                     << (b.x + 11.0) << "," << b.y << " "
                     << b.x << "," << (b.y + 10.0) << " "
                     << (b.x - 11.0) << "," << b.y
                     << "\" fill=\"#e0f2fe\" stroke=\"#0369a1\" stroke-width=\"1.2\"/>\n";
                out_ << "<text x=\"" << b.x << "\" y=\"" << (b.y + 3.0)
                     << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"8\" font-weight=\"bold\" fill=\"#0c4a6e\">"
                     << EscapeXml(b.id) << "</text>\n";
            }
        }
        out_ << "</g>\n";
    }
}

void FloorPlan::DrawRevisionClouds() {
    // Automated Revision Clouds from BimModelDiff
    if (!revCloudBoxes_.empty()) {
        out_ << "<g id=\"revision-clouds\">\n";
        for (const auto& [rx, ry, rw, rh] : revCloudBoxes_) {
            const std::string pathD = Drawing2DGenerator::BuildRevisionCloudPath(rx, ry, rw, rh, 9.0);
            out_ << "<path d=\"" << pathD
                 << "\" fill=\"none\" stroke=\"#dc2626\" stroke-width=\"1.6\"/>\n";
            const double tx = rx + rw + 10.0;
            const double ty = ry - 6.0;
            out_ << "<polygon points=\"" << tx << "," << (ty - 10.0) << " "
                 << (tx + 9.0) << "," << (ty + 4.0) << " "
                 << (tx - 9.0) << "," << (ty + 4.0)
                 << "\" fill=\"#fef2f2\" stroke=\"#dc2626\" stroke-width=\"1.1\"/>\n";
            out_ << "<text x=\"" << tx << "\" y=\"" << (ty + 2.0)
                 << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"6.5\" font-weight=\"bold\" fill=\"#991b1b\">"
                 << EscapeXml(opt_.revisionLabel) << "</text>\n";
        }
        out_ << "</g>\n";
    }
}

void FloorPlan::DrawDimensions() {
    // Exterior bay chain dimension strings + overall dimension lines
    if (opt_.showDimensions) {
        out_ << "<g id=\"dimensions\">\n";
        const double dimYOverall = MapY(minY_) + 46.0;
        const double dimYChain = MapY(minY_) + 24.0;
        if (opt_.showChainDimensions) {
            std::vector<double> gxVals;
            std::vector<double> gyVals;
            for (const auto& g : doc_.GridLines()) {
                if (std::abs(g.start.x - g.end.x) < 0.05) gxVals.push_back(g.start.x);
                if (std::abs(g.start.y - g.end.y) < 0.05) gyVals.push_back(g.start.y);
            }
            const auto ux = DedupeSorted(std::move(gxVals));
            if (ux.size() >= 2) {
                for (std::size_t i = 0; i + 1 < ux.size(); ++i) {
                    const double px0 = MapX(ux[i]);
                    const double px1 = MapX(ux[i + 1]);
                    const double bay = ux[i + 1] - ux[i];
                    out_ << "<line x1=\"" << px0 << "\" y1=\"" << dimYChain << "\" x2=\"" << px1 << "\" y2=\"" << dimYChain
                         << "\" stroke=\"#334155\" stroke-width=\"0.9\"/>\n";
                    out_ << "<line x1=\"" << (px0 - 3.5) << "\" y1=\"" << (dimYChain + 3.5) << "\" x2=\"" << (px0 + 3.5)
                         << "\" y2=\"" << (dimYChain - 3.5) << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out_ << "<line x1=\"" << (px1 - 3.5) << "\" y1=\"" << (dimYChain + 3.5) << "\" x2=\"" << (px1 + 3.5)
                         << "\" y2=\"" << (dimYChain - 3.5) << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out_ << "<text x=\"" << ((px0 + px1) * 0.5) << "\" y=\"" << (dimYChain - 4.0)
                         << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9.5\" fill=\"#334155\">"
                         << EscapeXml(Drawing2DGenerator::FormatLength(bay, opt_.units)) << "</text>\n";
                }
            }
            const auto uy = DedupeSorted(std::move(gyVals));
            if (uy.size() >= 2) {
                const double dimXChain = MapX(minX_) - 24.0;
                for (std::size_t i = 0; i + 1 < uy.size(); ++i) {
                    const double py0 = MapY(uy[i]);
                    const double py1 = MapY(uy[i + 1]);
                    const double bay = uy[i + 1] - uy[i];
                    out_ << "<line x1=\"" << dimXChain << "\" y1=\"" << py0 << "\" x2=\"" << dimXChain << "\" y2=\"" << py1
                         << "\" stroke=\"#334155\" stroke-width=\"0.9\"/>\n";
                    out_ << "<line x1=\"" << (dimXChain - 3.5) << "\" y1=\"" << (py0 + 3.5) << "\" x2=\"" << (dimXChain + 3.5)
                         << "\" y2=\"" << (py0 - 3.5) << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out_ << "<line x1=\"" << (dimXChain - 3.5) << "\" y1=\"" << (py1 + 3.5) << "\" x2=\"" << (dimXChain + 3.5)
                         << "\" y2=\"" << (py1 - 3.5) << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
                    out_ << "<text x=\"" << (dimXChain - 6.0) << "\" y=\"" << ((py0 + py1) * 0.5 + 3.0)
                         << "\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"9\" fill=\"#334155\">"
                         << EscapeXml(Drawing2DGenerator::FormatLength(bay, opt_.units)) << "</text>\n";
                }
            }
        }
        out_ << "<line x1=\"" << MapX(minX_) << "\" y1=\"" << dimYOverall << "\" x2=\"" << MapX(maxX_) << "\" y2=\"" << dimYOverall
             << "\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
        out_ << "<text x=\"" << ((MapX(minX_) + MapX(maxX_)) * 0.5) << "\" y=\"" << (dimYOverall - 5.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"12\" font-weight=\"bold\" fill=\"#0f172a\">"
             << EscapeXml(Drawing2DGenerator::FormatLength(spanX_, opt_.units)) << "</text>\n";
        out_ << "</g>\n";
    }
}

void FloorPlan::DrawLevelMarks() {
    // Linked Revit-style Section Cut Line & Callout Bubble (A-A -> A101)
    if (opt_.showGridLines) {
        const double sy = MapY(MiddleCut(doc_, 'Y'));
        const double sx0 = MapX(minX_) - 28.0;
        const double sx1 = MapX(maxX_) + 28.0;
        out_ << "<line x1=\"" << sx0 << "\" y1=\"" << sy << "\" x2=\"" << sx1 << "\" y2=\"" << sy
             << "\" stroke=\"#0f172a\" stroke-width=\"1.5\" stroke-dasharray=\"12,4,3,4\"/>\n";
        // Left callout bubble
        out_ << "<circle cx=\"" << (sx0 - 14.0) << "\" cy=\"" << sy
             << "\" r=\"14\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.6\"/>\n";
        out_ << "<line x1=\"" << (sx0 - 28.0) << "\" y1=\"" << sy << "\" x2=\"" << sx0 << "\" y2=\"" << sy
             << "\" stroke=\"#0f172a\" stroke-width=\"1.0\"/>\n";
        out_ << "<text x=\"" << (sx0 - 14.0) << "\" y=\"" << (sy - 3.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"9\" font-weight=\"bold\" fill=\"#0f172a\">A</text>\n";
        out_ << "<text x=\"" << (sx0 - 14.0) << "\" y=\"" << (sy + 10.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"7\" fill=\"#334155\">A101</text>\n";
        // Right tail flag
        out_ << "<circle cx=\"" << (sx1 + 14.0) << "\" cy=\"" << sy
             << "\" r=\"14\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.6\"/>\n";
        out_ << "<text x=\"" << (sx1 + 14.0) << "\" y=\"" << (sy + 4.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"10\" font-weight=\"bold\" fill=\"#0f172a\">A</text>\n";
    }
}

void FloorPlan::DrawLegends() {
    // Room Color-Fill Legend swatch when Spaces exist
    bool hasSpaces = false;
    for (const auto& el : doc_.Elements()) {
        if (el.levelGlobalId == levelGlobalId_ && el.type == IfcElementType::Space) {
            hasSpaces = true; break;
        }
    }
    if (hasSpaces && opt_.showTitleBlock) {
        out_ << "<rect x=\"36\" y=\"" << (opt_.canvasHeightPx - 88)
             << "\" width=\"210\" height=\"46\" fill=\"#f8fafc\" stroke=\"#cbd5e1\" stroke-width=\"1\"/>\n";
        out_ << "<text x=\"46\" y=\"" << (opt_.canvasHeightPx - 70)
             << "\" font-family=\"sans-serif\" font-size=\"9\" font-weight=\"bold\" fill=\"#0f172a\">ROOM COLOR SCHEME</text>\n";
        out_ << "<rect x=\"46\" y=\"" << (opt_.canvasHeightPx - 62)
             << "\" width=\"14\" height=\"10\" fill=\"#dbeafe\" stroke=\"#3b82f6\" stroke-width=\"0.8\"/>\n";
        out_ << "<text x=\"66\" y=\"" << (opt_.canvasHeightPx - 53)
             << "\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#334155\">Occupied / Office Area</text>\n";
    }

    // Graphic Scale Bar (0 .. 2 .. 4 m) + compact North Arrow on standalone Floor Plans
    if (opt_.showTitleBlock) {
        const double barLen = 4.0 * scale_;
        const double bx = 268.0;
        const double by = opt_.canvasHeightPx - 58.0;
        out_ << "<rect x=\"" << bx << "\" y=\"" << by << "\" width=\"" << (barLen * 0.5) << "\" height=\"8\" fill=\"#0f172a\"/>\n";
        out_ << "<rect x=\"" << (bx + barLen * 0.5) << "\" y=\"" << by << "\" width=\"" << (barLen * 0.5)
             << "\" height=\"8\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1\"/>\n";
        out_ << "<text x=\"" << bx << "\" y=\"" << (by - 4.0) << "\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#0f172a\">0</text>\n";
        out_ << "<text x=\"" << (bx + barLen * 0.5) << "\" y=\"" << (by - 4.0)
             << "\" text-anchor=\"middle\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#0f172a\">"
             << EscapeXml(Drawing2DGenerator::FormatLength(2.0, opt_.units, 0)) << "</text>\n";
        out_ << "<text x=\"" << (bx + barLen) << "\" y=\"" << (by - 4.0)
             << "\" text-anchor=\"end\" font-family=\"sans-serif\" font-size=\"8.5\" fill=\"#0f172a\">"
             << EscapeXml(Drawing2DGenerator::FormatLength(4.0, opt_.units, 0)) << "</text>\n";
        // Graphic North Arrow badge
        const double nx = bx + barLen + 42.0;
        const double ny = by + 4.0;
        out_ << "<circle cx=\"" << nx << "\" cy=\"" << ny << "\" r=\"14\" fill=\"#ffffff\" stroke=\"#0f172a\" stroke-width=\"1.2\"/>\n";
        out_ << "<polygon points=\"" << nx << "," << (ny - 11) << " " << (nx - 5) << "," << (ny + 7)
             << " " << nx << "," << (ny + 3) << " " << (nx + 5) << "," << (ny + 7) << "\" fill=\"#0f172a\"/>\n";
    }
}

} // namespace

Result<std::string> Drawing2DGenerator::GenerateFloorPlanSvg(
    const IfcDocument& doc,
    const std::string& levelGlobalId,
    const Drawing2DOptions& opt) {
    return FloorPlan(doc, levelGlobalId, opt).Run();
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
