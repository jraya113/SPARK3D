#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim_engines {

/// Writes each picture on a page of its own, as lines and text. It knows the parts of SVG that the sheets of
/// core/bim use. Hatches become a light gray. Returns what went wrong, or nothing.
[[nodiscard]] std::string WriteSvgPagesAsPdf(const std::vector<std::string>& svgPages, const std::string& title,
                                             const std::filesystem::path& file);

} // namespace spark3d::bim_engines
