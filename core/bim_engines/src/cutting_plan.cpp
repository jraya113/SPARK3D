#include "spark3d/bim_engines/cutting_plan.hpp"

#include "spark3d/bim/plain_text.hpp"
#include "spark3d/generators/bar_nesting.hpp"

#include <set>
#include <utility>

namespace spark3d::bim_engines {

namespace {

constexpr double kMm = 1000.0; // In a meter

} // namespace

CuttingPlan CuttingPlanOf(const bim::IfcDocument& building, double stockLengthM, double bladeMm) {
    const auto pieces = bim::PiecesToCut(building);
    std::vector<generators::BarPiece> wanted;
    for (const auto& piece : pieces) {
        wanted.push_back({piece.section + ", " + piece.material, piece.lengthM * kMm, static_cast<int>(piece.ids.size()), 0});
    }
    generators::BarStock stock;
    stock.length = stockLengthM * kMm;
    stock.blade = bladeMm;
    const auto plan = generators::NestBars(wanted, stock);
    CuttingPlan out{{{{"Section", ""}, {"Length", "m"}, {"Number", ""}, {"Pieces in each", ""}, {"Left over", "m"}}, {}}, {}};
    for (const auto& bar : plan.bars) {
        std::string cuts;
        std::set<double> lengths;
        for (const auto& piece : bar.pieces) {
            cuts += (cuts.empty() ? "" : ", ") + std::to_string(piece.quantity) + " x " + bim::NumberText(piece.length / kMm) + " m";
            lengths.insert(piece.length);
        }
        bim::ScheduleLine line;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (wanted[i].section == bar.section && lengths.contains(wanted[i].length)) {
                line.ids.insert(line.ids.end(), pieces[i].ids.begin(), pieces[i].ids.end());
            }
        }
        line.cells = {{bar.section, {}}, {{}, bar.length / kMm}, {{}, static_cast<double>(bar.count)}, {cuts, {}}, {{}, bar.left / kMm}};
        out.bars.lines.push_back(std::move(line));
    }
    for (const auto& piece : plan.tooLong) {
        out.tooLong.push_back(piece.section + ", " + bim::NumberText(piece.length / kMm) + " m");
    }
    return out;
}

} // namespace spark3d::bim_engines
