#include "spark3d/document/bar_cuts.hpp"

#include <cstddef>
#include <iomanip>
#include <locale>
#include <sstream>

namespace spark3d::document {

namespace {

std::string Quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        out += c == '"' ? "\"\"" : std::string(1, c);
    }
    return out + '"';
}

} // namespace

std::vector<generators::BarPiece> BarPiecesOf(const std::vector<CutListRow>& rows) {
    std::vector<generators::BarPiece> pieces;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.fromBar && row.length > 0.0) {
            pieces.push_back({row.name + (row.material.empty() ? "" : ", " + row.material), row.length, row.quantity, static_cast<int>(i)});
        }
    }
    return pieces;
}

std::string BarPlanCsv(const generators::BarPlan& plan, const std::vector<CutListRow>& rows) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "Bar,Number of bars,Section,Bar length (mm),Item,Pieces in each bar,Length (mm),End 1 (deg),End 2 (deg),Left over (mm)\n"
        << std::fixed << std::setprecision(1);
    const auto writePiece = [&](const generators::BarPiece& piece) {
        const auto& row = rows.at(static_cast<std::size_t>(piece.item));
        out << piece.item + 1 << ',' << piece.quantity << ',' << piece.length << ',';
        if (row.angles) {
            out << row.startAngle << ',' << row.endAngle;
        } else {
            out << ',';
        }
        out << ',';
    };
    int number = 0;
    for (const auto& bar : plan.bars) {
        ++number;
        for (const auto& piece : bar.pieces) {
            out << number << ',' << bar.count << ',' << Quoted(bar.section) << ',' << bar.length << ',';
            writePiece(piece);
            out << bar.left << '\n';
        }
    }
    for (const auto& piece : plan.tooLong) {
        out << "too long,," << Quoted(piece.section) << ",,";
        writePiece(piece);
        out << '\n';
    }
    return out.str();
}

} // namespace spark3d::document
