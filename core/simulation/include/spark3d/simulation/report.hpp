#pragma once

#include "spark3d/simulation/results.hpp"

#include <string>
#include <vector>

namespace spark3d::simulation {

struct ReportPicture {
    std::string title;
    std::string pngBase64;
};

/// The study and its results as one HTML file without outside links. It names no person, computer
/// or folder.
[[nodiscard]] std::string WriteReport(const StudyResult& result, const std::vector<ReportPicture>& pictures);

} // namespace spark3d::simulation
