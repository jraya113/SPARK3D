#pragma once

#include "outline.hpp"
#include "spark3d/bim/drawing_2d.hpp"

#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

/// What the plans, sections and elevations of drawing_2d.cpp and drawing_views.cpp have in common
namespace spark3d::bim {

[[nodiscard]] std::string EscapeXml(std::string_view s);

[[nodiscard]] std::set<std::string> ClashElementIds(const IfcDocument& doc);

void WriteSvgHeader(std::ostringstream& out, const Drawing2DOptions& opt, const std::string& title);

/// The outline as an SVG path. `place` gives the point on the sheet.
template <typename Place>
[[nodiscard]] std::string PathData(const std::vector<Loop>& loops, const Place& place) {
    std::ostringstream d;
    d << std::fixed << std::setprecision(2);
    for (const auto& loop : loops) {
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Point2 p = place(loop[i]);
            d << (i == 0 ? "M " : " L ") << p.x << ' ' << p.y;
        }
        d << " Z ";
    }
    return d.str();
}

/// The part as it is drawn on a plan that is cut at this height: the cut, or what is seen from above
[[nodiscard]] std::vector<Loop> PlanOutline(const IfcElement& element, double cutHeight);

/// Where a section across the building goes: through its middle, or beside a wall that stands there
[[nodiscard]] double MiddleCut(const IfcDocument& doc, char axis);

/// Sorted, without values that are nearly the same
[[nodiscard]] std::vector<double> DedupeSorted(std::vector<double> values, double eps = 0.05);

void WriteTitleBlock(
    std::ostringstream& out,
    const Drawing2DOptions& opt,
    const std::string& projectName,
    const std::string& sheetName,
    double scalePxPerMeter);

} // namespace spark3d::bim
