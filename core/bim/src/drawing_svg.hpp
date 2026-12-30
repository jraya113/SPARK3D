#pragma once

#include "spark3d/bim/drawing_2d.hpp"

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

/// Sorted, without values that are nearly the same
[[nodiscard]] std::vector<double> DedupeSorted(std::vector<double> values, double eps = 0.05);

void WriteTitleBlock(
    std::ostringstream& out,
    const Drawing2DOptions& opt,
    const std::string& projectName,
    const std::string& sheetName,
    double scalePxPerMeter);

} // namespace spark3d::bim
