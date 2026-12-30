// Construction lumber in the dressed sizes of PS 20, and panels. What is called a 2 x 4 measures 1-1/2 x 3-1/2 in.
#include "library_rows.hpp"
#include "shape_tools.hpp"

#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using parts::Made;

LibraryFamily Wood(std::string id, std::string name, std::string standard, std::vector<LibrarySize> sizes, RowMaker make) {
    return NewFamily(std::move(id), std::move(name), std::move(standard), LibraryGroup::Lumber, true, std::move(sizes), std::move(make), true);
}

/// Thickness, width, and the edges that are turned off. Goes up from Z = 0 like steel.
Made Board(const RowValues& v, double length) {
    const double x = 0.5 * v[0];
    const double y = 0.5 * v[1];
    const double c = v[2];
    if (c <= 0.0) {
        return parts::Block({-x, -y, 0.0}, {x, y, length});
    }
    return parts::Raised({{-x + c, -y}, {x - c, -y}, {x, -y + c}, {x, y - c}, {x - c, y}, {-x + c, y}, {-x, y - c}, {-x, -y + c}}, 0.0, length);
}

/// Thickness and width of a sheet that lies on Z = 0
Made Sheet(const RowValues& v, double length) {
    return parts::Block({-0.5 * v[1], -0.5 * length, 0.0}, {0.5 * v[1], 0.5 * length, v[0]});
}

struct Nominal {
    const char* name;
    double thickness, width;
};

std::vector<LibrarySize> Boards(const std::vector<Nominal>& rows, double edge, const std::vector<double>& lengths) {
    std::vector<LibrarySize> out;
    for (const auto& row : rows) {
        out.push_back({row.name, InMm({row.thickness, row.width, edge}), lengths, InchNote({row.thickness, row.width})});
    }
    return out;
}

std::vector<LibrarySize> Sheets(const std::vector<Nominal>& rows, const std::vector<double>& lengths) {
    std::vector<LibrarySize> out;
    for (const auto& row : rows) {
        out.push_back({row.name, InMm({row.thickness, row.width}), lengths, InchNote({row.thickness}) + " thick"});
    }
    return out;
}

} // namespace

Families Lumber() {
    const std::vector<double> feet{72, 96, 120, 144, 168, 192, 216, 240};
    // Studs are cut so that a wall with its plates gets 8, 9 or 10 ft high.
    const std::vector<double> studs{72, 92.625, 96, 104.625, 116.625, 120, 144, 168, 192, 216, 240};
    Families all;
    all.push_back(Wood("lumber-board", "Board", "PS 20",
                       Boards({{"1 x 2", 0.75, 1.5}, {"1 x 3", 0.75, 2.5}, {"1 x 4", 0.75, 3.5}, {"1 x 6", 0.75, 5.5}, {"1 x 8", 0.75, 7.25}, {"1 x 10", 0.75, 9.25},
                               {"1 x 12", 0.75, 11.25}},
                              0.0, feet),
                       Board));
    all.push_back(Wood("lumber-dimension", "Framing lumber", "PS 20",
                       Boards({{"2 x 2", 1.5, 1.5}, {"2 x 3", 1.5, 2.5}, {"2 x 4", 1.5, 3.5}, {"2 x 6", 1.5, 5.5}, {"2 x 8", 1.5, 7.25}, {"2 x 10", 1.5, 9.25},
                               {"2 x 12", 1.5, 11.25}, {"2 x 14", 1.5, 13.25}, {"3 x 4", 2.5, 3.5}, {"3 x 6", 2.5, 5.5}, {"3 x 8", 2.5, 7.25}, {"3 x 10", 2.5, 9.25},
                               {"3 x 12", 2.5, 11.25}, {"4 x 4", 3.5, 3.5}, {"4 x 6", 3.5, 5.5}, {"4 x 8", 3.5, 7.25}, {"4 x 10", 3.5, 9.25}, {"4 x 12", 3.5, 11.25}},
                              0.0625, studs),
                       Board));
    all.push_back(Wood("lumber-timber", "Post and timber", "PS 20",
                       Boards({{"6 x 6", 5.5, 5.5}, {"6 x 8", 5.5, 7.5}, {"6 x 10", 5.5, 9.5}, {"6 x 12", 5.5, 11.5}, {"8 x 8", 7.5, 7.5}, {"8 x 10", 7.5, 9.5},
                               {"8 x 12", 7.5, 11.5}, {"10 x 10", 9.5, 9.5}, {"10 x 12", 9.5, 11.5}, {"12 x 12", 11.5, 11.5}},
                              0.0625, feet),
                       Board));
    all.push_back(Wood("lumber-decking", "Deck board", "PS 20", Boards({{"5/4 x 4", 1, 3.5}, {"5/4 x 6", 1, 5.5}}, 0.125, feet), Board));
    const std::vector<double> sheets{96, 120};
    all.push_back(Wood("lumber-plywood", "Plywood sheet, 4 ft wide", "PS 1",
                       Sheets({{"1/4", 0.21875, 48}, {"3/8", 0.34375, 48}, {"1/2", 0.46875, 48}, {"5/8", 0.59375, 48}, {"3/4", 0.71875, 48}, {"1-1/8", 1.125, 48}}, sheets), Sheet));
    all.push_back(Wood("lumber-osb", "OSB sheet, 4 ft wide", "PS 2",
                       Sheets({{"3/8", 0.375, 48}, {"7/16", 0.4375, 48}, {"1/2", 0.46875, 48}, {"5/8", 0.59375, 48}, {"3/4", 0.71875, 48}}, sheets), Sheet));
    all.push_back(Wood("lumber-mdf", "MDF sheet, 4 ft wide", "ANSI A208.2",
                       Sheets({{"1/4", 0.25, 48}, {"3/8", 0.375, 48}, {"1/2", 0.5, 48}, {"5/8", 0.625, 48}, {"3/4", 0.75, 48}, {"1", 1, 48}}, sheets), Sheet));
    return all;
}

} // namespace spark3d::generators::tables
